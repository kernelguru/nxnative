/* More of macOS for machorun: what Apple's Metal compiler (air-tt and its libapplegpu*-nt.dylib) and LLVM's libc++,
 * built as a Mach-O library (one with libc++abi and libunwind in it), need besides what darwin.c has.
 *
 * Where macOS and Linux differ, it converts: numbers of signals, flags and limits, the layouts of struct dirent,
 * statfs, statvfs, passwd and the rune table behind <ctype.h>. A long double is a double on arm64 macOS. Locales are
 * always the "C" locale. Sockets, crash handlers and Apple's preferences are not there: those calls report nothing. */
#define _GNU_SOURCE
#include "machorun.h"
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <fenv.h>
#include <langinfo.h>
#include <limits.h>
#include <linux/futex.h>
#include <locale.h>
#include <malloc.h>
#include <math.h>
#include <nl_types.h>
#include <pthread.h>
#include <pwd.h>
#include <semaphore.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <syslog.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>
#include <archive.h>
#include <archive_entry.h>
#include <bzlib.h>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/obj_mac.h>

#define PLAIN(f) ((__typeof__(f))((uint64_t)(f) & 0xffffffffffffull))
int v_snprintf(char *s, size_t n, const char *f, const uint64_t *a);
int v_asprintf(char **s, const char *f, const uint64_t *a);
int v_open(const char *path, int flags, const uint64_t *arg);
extern char **environ;
static int trace(void) { static int t = -1; if (t < 0) t = getenv("MACHORUN_TRACE") != NULL; return t; }
#define TRACE(...) do { if (trace()) { fprintf(stderr, "machorun: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* --- numbers that differ ---------------------------------------------------------------------------------------- */

static int open_flags(int flags) {
    int f = flags & 3;
    if (flags & 0x4) f |= O_NONBLOCK;
    if (flags & 0x8) f |= O_APPEND;
    if (flags & 0x100) f |= O_NOFOLLOW;
    if (flags & 0x200) f |= O_CREAT;
    if (flags & 0x400) f |= O_TRUNC;
    if (flags & 0x800) f |= O_EXCL;
    if (flags & 0x100000) f |= O_DIRECTORY;
    if (flags & 0x1000000) f |= O_CLOEXEC;
    return f;
}
static int at_fd(int fd) { return fd == -2 ? AT_FDCWD : fd; }
static int at_flags(int flags) {   /* AT_SYMLINK_NOFOLLOW 0x20, AT_REMOVEDIR 0x80, AT_SYMLINK_FOLLOW 0x40 */
    return (flags & 0x20 ? AT_SYMLINK_NOFOLLOW : 0) | (flags & 0x80 ? AT_REMOVEDIR : 0) | (flags & 0x40 ? AT_SYMLINK_FOLLOW : 0);
}
static const int mac_signals[32] = {0, SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGTRAP, SIGABRT, 0 /* EMT */, SIGFPE, SIGKILL, SIGBUS, SIGSEGV, SIGSYS, SIGPIPE, SIGALRM,
                                    SIGTERM, SIGURG, SIGSTOP, SIGTSTP, SIGCONT, SIGCHLD, SIGTTIN, SIGTTOU, SIGIO, SIGXCPU, SIGXFSZ, SIGVTALRM, SIGPROF, SIGWINCH, 0 /* INFO */, SIGUSR1, SIGUSR2};
static int signal_of(int mac) { return mac > 0 && mac < 32 ? mac_signals[mac] : mac; }
static int mac_signal(int linux_signal) { for (int i = 1; i < 32; i++) if (mac_signals[i] == linux_signal) return i; return linux_signal; }
static int wait_status(int status) {   /* the same layout; only the signal's number differs */
    if (WIFSIGNALED(status)) return (status & ~0x7f) | mac_signal(WTERMSIG(status));
    if (WIFSTOPPED(status)) return (mac_signal(WSTOPSIG(status)) << 8) | 0x7f;
    return status;
}
static int limit_of(int mac) {
    switch (mac) { case 0: return RLIMIT_CPU; case 1: return RLIMIT_FSIZE; case 2: return RLIMIT_DATA; case 3: return RLIMIT_STACK; case 4: return RLIMIT_CORE;
    case 5: return RLIMIT_AS; case 6: return RLIMIT_MEMLOCK; case 7: return RLIMIT_NPROC; case 8: return RLIMIT_NOFILE; }
    return -1;
}

/* --- files ---------------------------------------------------------------------------------------------------- */

#define VARIADIC(name, target, reg) int name(void); \
    asm(".text\n.global " #name "\n.type " #name ", %function\n" #name ":\n mov " reg ", sp\n b " #target "\n")

int v_openat(int fd, const char *path, int flags, const uint64_t *arg);
int v_openat(int fd, const char *path, int flags, const uint64_t *arg) { return openat(at_fd(fd), path, open_flags(flags), flags & 0x200 ? (int)*arg : 0); }
VARIADIC(s_openat, v_openat, "x3");
static int s_unlinkat(int fd, const char *p, int f) { return unlinkat(at_fd(fd), p, at_flags(f)); }
static int s_fchmodat(int fd, const char *p, mode_t m, int f) { return fchmodat(at_fd(fd), p, m, at_flags(f) & AT_SYMLINK_NOFOLLOW); }
static int s_utimensat(int fd, const char *p, const struct timespec *t, int f) { return utimensat(at_fd(fd), p, t, at_flags(f)); }
static int s_mkpath(const char *path, mode_t mode) {
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, mode); *s = '/'; }
    return mkdir(p, mode) && errno != EEXIST ? errno : 0;
}
static int copy_fd(int from, int to) {
    char buffer[1 << 16];
    for (ssize_t n; (n = read(from, buffer, sizeof buffer)) != 0;) {
        if (n < 0) return -1;
        for (ssize_t done = 0; done < n;) { ssize_t w = write(to, buffer + done, n - done); if (w < 0) return -1; done += w; }
    }
    return 0;
}
static int s_copyfile(const char *from, const char *to, void *state, uint32_t flags) {
    (void)state; (void)flags;
    int a = open(from, O_RDONLY | O_CLOEXEC), b = a < 0 ? -1 : open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int r = a < 0 || b < 0 ? -1 : copy_fd(a, b);
    if (a >= 0) close(a);
    if (b >= 0) close(b);
    return r;
}
static int s_fcopyfile(int from, int to, void *state, uint32_t flags) { (void)state; (void)flags; return copy_fd(from, to); }
static int s_clonefile(const char *from, const char *to, uint32_t flags) { (void)flags; return s_copyfile(from, to, NULL, 0); }
static void *s_state_alloc(void) { return calloc(1, 16); }

/* struct dirent with 64-bit inodes: d_ino, d_seekoff, d_reclen, d_namlen, d_type, d_name[1024] */
struct mac_dirent { uint64_t ino, seekoff; uint16_t reclen, namlen; uint8_t type; char name[1024]; } __attribute__((packed));
static void *s_readdir(DIR *d) {
    static __thread struct mac_dirent e;
    struct dirent *l = readdir(d);
    if (!l) return NULL;
    memset(&e, 0, 21);
    e.ino = l->d_ino; e.seekoff = l->d_off; e.reclen = sizeof e; e.namlen = strlen(l->d_name); e.type = l->d_type;
    snprintf(e.name, sizeof e.name, "%s", l->d_name);
    return &e;
}
static void *s_fdopendir(int fd) { return fdopendir(fd); }

/* struct statfs (64-bit) and struct statvfs */
static void fill_statfs(const struct statfs *l, uint8_t *to) {
    memset(to, 0, 2168);
    uint32_t bsize = l->f_bsize, type = l->f_type, flags = 0;
    int32_t iosize = l->f_bsize;
    uint64_t v[5] = {l->f_blocks, l->f_bfree, l->f_bavail, l->f_files, l->f_ffree};
    memcpy(to, &bsize, 4); memcpy(to + 4, &iosize, 4); memcpy(to + 8, v, 40); memcpy(to + 48, &l->f_fsid, 8);
    memcpy(to + 60, &type, 4); memcpy(to + 64, &flags, 4);
    strcpy((char *)to + 72, "apfs"); strcpy((char *)to + 88, "/"); strcpy((char *)to + 1112, "/dev/disk0");
}
static int s_statfs(const char *p, void *to) { struct statfs l; if (statfs(p, &l)) return -1; fill_statfs(&l, to); return 0; }
static int s_fstatfs(int fd, void *to) { struct statfs l; if (fstatfs(fd, &l)) return -1; fill_statfs(&l, to); return 0; }
static int s_statvfs(const char *p, uint64_t *to) {
    struct statvfs l;
    if (statvfs(p, &l)) return -1;
    to[0] = l.f_bsize; to[1] = l.f_frsize;
    uint32_t *c = (uint32_t *)(to + 2);
    c[0] = l.f_blocks > UINT32_MAX ? UINT32_MAX : l.f_blocks; c[1] = l.f_bfree > UINT32_MAX ? UINT32_MAX : l.f_bfree; c[2] = l.f_bavail > UINT32_MAX ? UINT32_MAX : l.f_bavail;
    c[3] = l.f_files; c[4] = l.f_ffree; c[5] = l.f_favail;
    to[5] = l.f_fsid; to[6] = l.f_flag; to[7] = l.f_namemax;
    return 0;
}

/* --- processes ----------------------------------------------------------------------------------------------------- */

static int is_macho(const char *path) {
    uint32_t magic = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    if (read(fd, &magic, 4) != 4) magic = 0;
    close(fd);
    return magic == 0xfeedfacf || magic == 0xbebafeca;
}
static int s_execve(const char *path, char *const argv[], char *const envp[]) {
    if (is_macho(path)) { char **a = machorun_command(path, argv); return execve(a[0], a, envp); }
    return execve(path, argv, envp);
}
static int s_execv(const char *path, char *const argv[]) { return s_execve(path, argv, environ); }

/* posix_spawn_file_actions_t and posix_spawnattr_t are one pointer on macOS: it points at Linux's */
static int fa_init(posix_spawn_file_actions_t **a) { *a = calloc(1, sizeof **a); return posix_spawn_file_actions_init(*a); }
static int fa_destroy(posix_spawn_file_actions_t **a) { int r = posix_spawn_file_actions_destroy(*a); free(*a); return r; }
static int fa_open(posix_spawn_file_actions_t **a, int fd, const char *p, int flags, mode_t mode) { return posix_spawn_file_actions_addopen(*a, fd, p, open_flags(flags), mode); }
static int fa_dup2(posix_spawn_file_actions_t **a, int fd, int to) { return posix_spawn_file_actions_adddup2(*a, fd, to); }
static int fa_close(posix_spawn_file_actions_t **a, int fd) { return posix_spawn_file_actions_addclose(*a, fd); }
static int s_posix_spawn(pid_t *pid, const char *path, posix_spawn_file_actions_t **a, void **attr, char *const argv[], char *const envp[]) {
    (void)attr;
    if (is_macho(path)) { char **c = machorun_command(path, argv); return posix_spawn(pid, c[0], a ? *a : NULL, NULL, c, envp ? envp : environ); }
    return posix_spawn(pid, path, a ? *a : NULL, NULL, argv, envp ? envp : environ);
}
static pid_t s_wait4(pid_t pid, int *status, int options, struct rusage *u) { int s; pid_t r = wait4(pid, &s, options, u); if (r > 0 && status) *status = wait_status(s); return r; }
static pid_t s_wait(int *status) { return s_wait4(-1, status, 0, NULL); }
static pid_t s_waitpid(pid_t pid, int *status, int options) { return s_wait4(pid, status, options, NULL); }
static int s_kill(pid_t pid, int sig) { return kill(pid, signal_of(sig)); }
static int s_raise(int sig) { return raise(signal_of(sig)); }

/* Crash handlers and signal masks stay as they are: LLVM installs them to print a stack, which isn't needed here */
static int s_sigaction(int sig, const void *act, uint64_t *old) { (void)sig; (void)act; if (old) memset(old, 0, 16); return 0; }
static int s_sigprocmask(int how, const uint32_t *set, uint32_t *old) { (void)how; (void)set; if (old) *old = 0; return 0; }
static int s_task_ports(void) { return 0; }
static int s_task_get_ports(uint32_t task, uint32_t mask, void *masks, uint32_t *count, void *a, void *b, void *c) { (void)task; (void)mask; (void)masks; (void)a; (void)b; (void)c; if (count) *count = 0; return 0; }

static int s_getrlimit(int r, struct rlimit *l) { int k = limit_of(r); if (k < 0) { l->rlim_cur = l->rlim_max = RLIM_INFINITY; return 0; } return getrlimit(k, l); }
static int s_setrlimit(int r, const struct rlimit *l) { int k = limit_of(r); return k < 0 ? 0 : setrlimit(k, l) ? 0 : 0; }
static int s_proc_pid_rusage(int pid, int flavor, void *buffer) { (void)pid; (void)flavor; (void)buffer; errno = ENOTSUP; return -1; }
static int s_proc_name(int pid, char *to, uint32_t size) {
    char path[64], name[256] = "";
    snprintf(path, sizeof path, "/proc/%d/comm", pid);
    FILE *f = fopen(path, "r");
    if (f) { if (fgets(name, sizeof name, f)) name[strcspn(name, "\n")] = 0; fclose(f); }
    snprintf(to, size, "%s", name);
    return strlen(to);
}

/* struct passwd: name, passwd, uid, gid, change, class, gecos, dir, shell, expire, fields */
static void *mac_passwd(struct passwd *p) {
    static __thread struct { char *name, *passwd; uint32_t uid, gid; int64_t change; char *class_, *gecos, *dir, *shell; int64_t expire; int32_t fields; } m;
    if (!p) return NULL;
    m.name = p->pw_name; m.passwd = p->pw_passwd; m.uid = p->pw_uid; m.gid = p->pw_gid; m.change = 0; m.class_ = "";
    m.gecos = p->pw_gecos; m.dir = p->pw_dir; m.shell = p->pw_shell; m.expire = 0; m.fields = 0;
    return &m;
}
static void *s_getpwuid(uid_t u) { return mac_passwd(getpwuid(u)); }
static void *s_getpwnam(const char *n) { return mac_passwd(getpwnam(n)); }

static int s_uname(char *to) {   /* five fields of 256 characters on macOS */
    struct utsname u;
    if (uname(&u)) return -1;
    memset(to, 0, 5 * 256);
    snprintf(to, 256, "Darwin"); snprintf(to + 256, 256, "%s", u.nodename); snprintf(to + 512, 256, "25.0.0");
    snprintf(to + 768, 256, "Darwin Kernel Version 25.0.0"); snprintf(to + 1024, 256, "arm64");
    return 0;
}
static size_t s_confstr(int name, char *to, size_t size) {
    static char temp[4096];   /* USER_TEMP_DIR, USER_CACHE_DIR: TMPDIR, with the slash macOS ends them with */
    const char *t = getenv("TMPDIR");
    snprintf(temp, sizeof temp, "%s%s", t && *t ? t : "/tmp", t && *t && t[strlen(t) - 1] == '/' ? "" : "/");
    const char *v = name == 65537 || name == 65538 ? temp : name == 1 ? "/usr/bin:/bin:/usr/sbin:/sbin" : NULL;
    if (!v) { errno = EINVAL; return 0; }
    if (to && size) snprintf(to, size, "%s", v);
    return strlen(v) + 1;
}

/* named semaphores: sem_open(name, oflag, mode, value) takes the last two on the stack */
void *v_sem_open(const char *name, int oflag, const uint64_t *arg);
void *v_sem_open(const char *name, int oflag, const uint64_t *arg) {
    int f = (oflag & 0x200 ? O_CREAT : 0) | (oflag & 0x800 ? O_EXCL : 0);
    sem_t *s = f & O_CREAT ? sem_open(name, f, (mode_t)arg[0], (unsigned)arg[1]) : sem_open(name, f);
    return s == SEM_FAILED ? (void *)-1 : s;
}
VARIADIC(s_sem_open, v_sem_open, "x2");

static void s_malloc_zone_statistics(void *zone, uint64_t *stats) {   /* blocks_in_use (32 bit), size_in_use, max_size_in_use, size_allocated */
    (void)zone;
    struct mallinfo2 i = mallinfo2();
    uint32_t blocks = i.ordblks + i.hblks;
    memcpy(stats, &blocks, 4); stats[1] = i.uordblks + i.hblkhd; stats[2] = stats[1]; stats[3] = i.arena + i.hblkhd;
}

/* --- threads and waiting ----------------------------------------------------------------------------------------- */

/* pthread_rwlock_t: a signature, then room enough for Linux's lock (PTHREAD_RWLOCK_INITIALIZER is zeros on both) */
static pthread_rwlock_t *rw(void *p) { return (pthread_rwlock_t *)((uint8_t *)p + 8); }
static int rw_init(void *p, const void *a) { (void)a; memset(p, 0, 8 + sizeof(pthread_rwlock_t)); *(uint64_t *)p = 0x2DA8B3B4; return pthread_rwlock_init(rw(p), NULL); }
static int rw_destroy(void *p) { return pthread_rwlock_destroy(rw(p)); }
static int rw_rdlock(void *p) { return pthread_rwlock_rdlock(rw(p)); }
static int rw_wrlock(void *p) { return pthread_rwlock_wrlock(rw(p)); }
static int rw_tryrdlock(void *p) { return pthread_rwlock_tryrdlock(rw(p)) ? 16 : 0; }
static int rw_trywrlock(void *p) { return pthread_rwlock_trywrlock(rw(p)) ? 16 : 0; }
static int rw_unlock(void *p) { return pthread_rwlock_unlock(rw(p)); }
static int s_pthread_sigmask(int how, const uint32_t *set, uint32_t *old) { return s_sigprocmask(how, set, old); }
static uint32_t s_mach_thread_np(pthread_t t) { (void)t; return syscall(SYS_gettid); }
static int s_key_delete(uint64_t key) { return pthread_key_delete(key); }

/* __ulock_wait(operation, address, value, timeout in µs) and __ulock_wake(operation, address, value): libc++'s atomic wait */
static int s_ulock_wait(uint32_t op, uint32_t *address, uint64_t value, uint32_t timeout) {
    (void)op;
    struct timespec t = {timeout / 1000000, (timeout % 1000000) * 1000};
    long r = syscall(SYS_futex, address, FUTEX_WAIT_PRIVATE, (uint32_t)value, timeout ? &t : NULL, NULL, 0);
    return r < 0 && errno != EAGAIN && errno != EINTR && errno != ETIMEDOUT ? -1 : 0;
}
static int s_ulock_wake(uint32_t op, uint32_t *address, uint64_t value) {
    (void)value;
    syscall(SYS_futex, address, FUTEX_WAKE_PRIVATE, op & 0x100 ? INT_MAX : 1, NULL, NULL, 0);
    return 0;
}

/* --- the dynamic loader --------------------------------------------------------------------------------------------- */

static int s_dlclose(void *h) { (void)h; return 0; }
static int s_dlopen_preflight(const char *p) { return access(p, R_OK) == 0; }
static int s_NSGetExecutablePath(char *to, uint32_t *size) { return machorun_executable_path(to, size); }
static char ***s_NSGetEnviron(void) { return &environ; }
static void s_register_remove(void *f) { (void)f; }

/* --- locales: always "C" -------------------------------------------------------------------------------------- */

static void *s_newlocale(int mask, const char *name, void *base) { (void)mask; (void)name; (void)base; static uint64_t c_locale[8]; return c_locale; }
static void s_freelocale(void *l) { (void)l; }
static int s_mb_cur_max_l(void *l) { (void)l; return 1; }
static void *s_localeconv_l(void *l) { (void)l; return localeconv(); }
static int s_tolower_l(int c, void *l) { (void)l; return tolower(c); }
static int s_toupper_l(int c, void *l) { (void)l; return toupper(c); }
static int s_strcoll_l(const char *a, const char *b, void *l) { (void)l; return strcoll(a, b); }
static size_t s_strxfrm_l(char *a, const char *b, size_t n, void *l) { (void)l; return strxfrm(a, b, n); }
static int s_wcscoll_l(const wchar_t *a, const wchar_t *b, void *l) { (void)l; return wcscoll(a, b); }
static size_t s_wcsxfrm_l(wchar_t *a, const wchar_t *b, size_t n, void *l) { (void)l; return wcsxfrm(a, b, n); }
static size_t s_strftime_l(char *s, size_t n, const char *f, const struct tm *t, void *l) { (void)l; return strftime(s, n, f, t); }
static double s_strtod_l(const char *s, char **e, void *l) { (void)l; return strtod(s, e); }
static float s_strtof_l(const char *s, char **e, void *l) { (void)l; return strtof(s, e); }
static double s_strtold(const char *s, char **e) { return strtod(s, e); }   /* long double is double on arm64 macOS */
static double s_strtold_l(const char *s, char **e, void *l) { (void)l; return strtod(s, e); }
static long long s_strtoll_l(const char *s, char **e, int b, void *l) { (void)l; return strtoll(s, e, b); }
static unsigned long long s_strtoull_l(const char *s, char **e, int b, void *l) { (void)l; return strtoull(s, e, b); }
static double s_wcstold(const wchar_t *s, wchar_t **e) { return wcstod(s, e); }
static wint_t s_btowc_l(int c, void *l) { (void)l; return btowc(c); }
static int s_wctob_l(wint_t c, void *l) { (void)l; return wctob(c); }
static int s_mbtowc_l(wchar_t *w, const char *s, size_t n, void *l) { (void)l; return mbtowc(w, s, n); }
static size_t s_mbrtowc_l(wchar_t *w, const char *s, size_t n, mbstate_t *p, void *l) { (void)l; return mbrtowc(w, s, n, p); }
static size_t s_mbrlen_l(const char *s, size_t n, mbstate_t *p, void *l) { (void)l; return mbrlen(s, n, p); }
static size_t s_wcrtomb_l(char *s, wchar_t w, mbstate_t *p, void *l) { (void)l; return wcrtomb(s, w, p); }
static size_t s_mbsrtowcs_l(wchar_t *d, const char **s, size_t n, mbstate_t *p, void *l) { (void)l; return mbsrtowcs(d, s, n, p); }
static size_t s_mbsnrtowcs_l(wchar_t *d, const char **s, size_t m, size_t n, mbstate_t *p, void *l) { (void)l; return mbsnrtowcs(d, s, m, n, p); }
static size_t s_wcsnrtombs_l(char *d, const wchar_t **s, size_t m, size_t n, mbstate_t *p, void *l) { (void)l; return wcsnrtombs(d, s, m, n, p); }

/* snprintf_l(s, n, locale, format, ...) and asprintf_l(&s, locale, format, ...) */
int v_snprintf_l(char *s, size_t n, void *l, const char *f, const uint64_t *a);
int v_snprintf_l(char *s, size_t n, void *l, const char *f, const uint64_t *a) { (void)l; return v_snprintf(s, n, f, a); }
VARIADIC(s_snprintf_l, v_snprintf_l, "x4");
int v_asprintf_l(char **s, void *l, const char *f, const uint64_t *a);
int v_asprintf_l(char **s, void *l, const char *f, const uint64_t *a) { (void)l; return v_asprintf(s, f, a); }
VARIADIC(s_asprintf_l, v_asprintf_l, "x3");
/* sscanf's arguments are all pointers: Linux's sscanf gets the first 24 of them */
int v_sscanf(const char *s, const char *f, const uint64_t *a);
int v_sscanf(const char *s, const char *f, const uint64_t *a) {
    return sscanf(s, f, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15], a[16], a[17], a[18], a[19], a[20], a[21], a[22], a[23]);
}
VARIADIC(s_sscanf, v_sscanf, "x2");
int v_sscanf_l(const char *s, void *l, const char *f, const uint64_t *a);
int v_sscanf_l(const char *s, void *l, const char *f, const uint64_t *a) { (void)l; return v_sscanf(s, f, a); }
VARIADIC(s_sscanf_l, v_sscanf_l, "x3");
/* swprintf(wide, n, wide format, ...): the format narrowed, formatted, widened again */
int v_swprintf(wchar_t *s, size_t n, const wchar_t *f, const uint64_t *a);
int v_swprintf(wchar_t *s, size_t n, const wchar_t *f, const uint64_t *a) {
    char narrow[1024], out[4096];
    size_t i = 0;
    for (; f[i] && i < sizeof narrow - 1; i++) narrow[i] = (char)f[i];
    narrow[i] = 0;
    int len = v_snprintf(out, sizeof out, narrow, a);
    if (len < 0 || (size_t)len >= n) return -1;
    for (int k = 0; k <= len; k++) s[k] = (unsigned char)out[k];
    return len;
}
VARIADIC(s_swprintf, v_swprintf, "x3");

/* <ctype.h> on macOS reads _DefaultRuneLocale: magic[8], encoding[32], two functions, invalid rune, then the classes
 * of the first 256 characters at 60, their lower and upper case at 1084 and 2108 */
#define RUNE_A 0x100
#define RUNE_C 0x200
#define RUNE_D 0x400
#define RUNE_G 0x800
#define RUNE_L 0x1000
#define RUNE_P 0x2000
#define RUNE_S 0x4000
#define RUNE_U 0x8000
#define RUNE_X 0x10000
#define RUNE_B 0x20000
#define RUNE_R 0x40000
static uint8_t rune_locale[4096] __attribute__((aligned(16)));
static void runes(void) {
    memcpy(rune_locale, "RuneMagA", 8); strcpy((char *)rune_locale + 8, "NONE");
    uint32_t *type = (uint32_t *)(rune_locale + 60), *lower = (uint32_t *)(rune_locale + 1084), *upper = (uint32_t *)(rune_locale + 2108);
    for (int c = 0; c < 256; c++) {
        uint32_t t = 0;
        if (c < 128) {
            if (isalpha(c)) t |= RUNE_A; if (iscntrl(c)) t |= RUNE_C; if (isdigit(c)) t |= RUNE_D | (c - '0'); if (isgraph(c)) t |= RUNE_G;
            if (islower(c)) t |= RUNE_L; if (ispunct(c)) t |= RUNE_P; if (isspace(c)) t |= RUNE_S; if (isupper(c)) t |= RUNE_U;
            if (isxdigit(c)) t |= RUNE_X | (isdigit(c) ? 0 : (tolower(c) - 'a' + 10)); if (isblank(c)) t |= RUNE_B; if (isprint(c)) t |= RUNE_R;
        }
        type[c] = t; lower[c] = c < 128 ? tolower(c) : c; upper[c] = c < 128 ? toupper(c) : c;
    }
}
static uint32_t s_maskrune(int c, unsigned long mask) { return c >= 0 && c < 256 ? ((uint32_t *)(rune_locale + 60))[c] & mask : (iswalpha(c) ? RUNE_A & mask : 0); }
static uint32_t s_maskrune_l(int c, unsigned long mask, void *l) { (void)l; return s_maskrune(c, mask); }
static int s_ctolower(int c) { return c >= 0 && c < 128 ? tolower(c) : (int)towlower(c); }
static int s_ctoupper(int c) { return c >= 0 && c < 128 ? toupper(c) : (int)towupper(c); }

/* --- Apple's own libraries -------------------------------------------------------------------------------------- */

/* CC_SHA256_CTX is 104 bytes; it holds this state */
struct sha { uint32_t h[8]; uint64_t length; uint8_t buffer[64]; };
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
static void sha_block(uint32_t *h, const uint8_t *p) {
    uint32_t w[64], a[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(a, h, 32);
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = a[7] + (ROR(a[4], 6) ^ ROR(a[4], 11) ^ ROR(a[4], 25)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
        uint32_t t2 = (ROR(a[0], 2) ^ ROR(a[0], 13) ^ ROR(a[0], 22)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
        memmove(a + 1, a, 28); a[4] += t1; a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += a[i];
}
static int sha_init(struct sha *c) {
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(c->h, start, 32); c->length = 0; return 1;
}
static int sha_update(struct sha *c, const void *data, uint32_t n) {
    const uint8_t *p = data;
    while (n) {
        size_t used = c->length % 64, take = 64 - used < n ? 64 - used : n;
        memcpy(c->buffer + used, p, take); c->length += take; p += take; n -= take;
        if (c->length % 64 == 0) sha_block(c->h, c->buffer);
    }
    return 1;
}
static int sha_final(uint8_t *to, struct sha *c) {
    uint64_t bits = c->length * 8;
    uint8_t pad = 0x80, zero = 0, len[8];
    sha_update(c, &pad, 1);
    while (c->length % 64 != 56) sha_update(c, &zero, 1);
    for (int i = 0; i < 8; i++) len[i] = bits >> (56 - 8 * i);
    sha_update(c, len, 8);
    for (int i = 0; i < 8; i++) { to[4 * i] = c->h[i] >> 24; to[4 * i + 1] = c->h[i] >> 16; to[4 * i + 2] = c->h[i] >> 8; to[4 * i + 3] = c->h[i]; }
    return 1;
}

/* CoreFoundation: no preferences are set; strings are kept only to be released */
static int s_pref_bool(const void *key, const void *app, uint8_t *valid) { (void)key; (void)app; if (valid) *valid = 0; return 0; }
static long s_pref_int(const void *key, const void *app, uint8_t *valid) { (void)key; (void)app; if (valid) *valid = 0; return 0; }
static void *s_cfstring(const void *allocator, const char *s, uint32_t encoding) { (void)allocator; (void)encoding; return strdup(s ? s : ""); }
static void *s_cfstring_nocopy(const void *allocator, const char *s, uint32_t encoding, const void *deallocator) { (void)deallocator; return s_cfstring(allocator, s, encoding); }
static void s_cfrelease(void *p) { (void)p; }   /* also constant strings: leaking a few bytes is safer than freeing those */
static uint64_t cf_data[16];

static void *s_dispatch_data_map(void *data, const void **buffer, size_t *size) { (void)data; if (buffer) *buffer = NULL; if (size) *size = 0; return NULL; }
static void s_crash(const char *message) { fprintf(stderr, "machorun: the program crashed on purpose: %s\n", message ? message : "?"); _exit(134); }
static char *s_compose(void) { return NULL; }
static int s_fault(void) { return 0; }
static int s_nothing(void) { return 0; }

/* no network: nothing to connect to */
static int s_socket(int d, int t, int p) { (void)d; (void)t; (void)p; errno = EACCES; return -1; }
static int s_connect(int s, const void *a, unsigned n) { (void)s; (void)a; (void)n; errno = ECONNREFUSED; return -1; }
static long s_send(int s, const void *b, size_t n, int f) { (void)s; (void)b; (void)n; (void)f; errno = 57; return -1; }
static long s_recv(int s, void *b, size_t n, int f) { (void)s; (void)b; (void)n; (void)f; errno = 57; return -1; }
static int s_getaddrinfo(const char *h, const char *s, const void *hints, void **res) { (void)h; (void)s; (void)hints; if (res) *res = NULL; return 8; /* EAI_NONAME */ }

extern char __divti3[], __udivti3[];   /* 128-bit division, from libgcc */
static int s_sysctl(int *name, unsigned n, void *old, size_t *oldlen, void *new_, size_t newlen) { (void)name; (void)n; (void)old; (void)oldlen; (void)new_; (void)newlen; errno = ENOENT; return -1; }
void machorun_tlv_thunk(void);

/* setjmp / longjmp: a jmp_buf is 192 bytes on macOS, too few for Linux's; this keeps x19-x30, sp and d8-d15 */
int s_setjmp(void *); void s_longjmp(void *, int);
asm(".text\n.global s_setjmp\n.type s_setjmp, %function\ns_setjmp:\n"
    " stp x19, x20, [x0]\n stp x21, x22, [x0, #16]\n stp x23, x24, [x0, #32]\n stp x25, x26, [x0, #48]\n stp x27, x28, [x0, #64]\n stp x29, x30, [x0, #80]\n"
    " mov x9, sp\n str x9, [x0, #96]\n stp d8, d9, [x0, #104]\n stp d10, d11, [x0, #120]\n stp d12, d13, [x0, #136]\n stp d14, d15, [x0, #152]\n mov w0, #0\n ret\n"
    ".global s_longjmp\n.type s_longjmp, %function\ns_longjmp:\n"
    " ldp x19, x20, [x0]\n ldp x21, x22, [x0, #16]\n ldp x23, x24, [x0, #32]\n ldp x25, x26, [x0, #48]\n ldp x27, x28, [x0, #64]\n ldp x29, x30, [x0, #80]\n"
    " ldr x9, [x0, #96]\n mov sp, x9\n ldp d8, d9, [x0, #104]\n ldp d10, d11, [x0, #120]\n ldp d12, d13, [x0, #136]\n ldp d14, d15, [x0, #152]\n"
    " cmp w1, #0\n csinc w0, w1, wzr, ne\n ret\n");

static int s_random_bytes(void *to, size_t n) { for (size_t i = 0; i < n; i += 256) if (getentropy((char *)to + i, n - i < 256 ? n - i : 256)) return -4300; return 0; }
static int s_mach_port_deallocate(uint32_t task, uint32_t port) { (void)task; (void)port; return 0; }
static uint32_t s_mach_thread_self(void) { return syscall(SYS_gettid); }
static void s_icache(void *p, size_t n) { __builtin___clear_cache((char *)p, (char *)p + n); }
static void s_uuid_unparse(const uint8_t *u, char *to) {
    sprintf(to, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
}
/* libarchive's mode_t is 16 bits on macOS: the value is passed in a register either way */
static void s_entry_perm(struct archive_entry *e, uint32_t mode) { archive_entry_set_perm(e, mode & 0xffff); }
static void s_entry_filetype(struct archive_entry *e, uint32_t type) { archive_entry_set_filetype(e, type & 0xffff); }

/* CommonCrypto's elliptic curves (P-256), through OpenSSL. Keys are EC_KEY; the binary format is X9.63: 04 || X || Y [|| D] */
enum { CC_OK = 0, CC_PARAM = -4300, CC_DECODE = -4304, CC_UNIMPLEMENTED = -4305 };
static int ec_generate(size_t bits, EC_KEY **pub, EC_KEY **priv) {
    if (bits != 256) return CC_UNIMPLEMENTED;
    EC_KEY *k = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    if (!k || !EC_KEY_generate_key(k)) return CC_PARAM;
    *priv = k; *pub = EC_KEY_dup(k);
    EC_KEY_set_private_key(*pub, NULL);
    return CC_OK;
}
static size_t ec_size(EC_KEY *k) { (void)k; return 256; }
static void ec_release(EC_KEY *k) { if (k) EC_KEY_free(k); }
static int ec_export(int format, uint8_t *out, size_t *out_len, int type, EC_KEY *k) {
    if (format != 0) return CC_UNIMPLEMENTED;
    uint8_t buf[200];
    size_t n = EC_POINT_point2oct(EC_KEY_get0_group(k), EC_KEY_get0_public_key(k), POINT_CONVERSION_UNCOMPRESSED, buf, sizeof buf, NULL);
    if (!n) return CC_PARAM;
    if (type == 1) { const BIGNUM *d = EC_KEY_get0_private_key(k); if (!d) return CC_PARAM; BN_bn2binpad(d, buf + n, 32); n += 32; }
    if (*out_len < n) { *out_len = n; return -4301; }
    memcpy(out, buf, n); *out_len = n;
    return CC_OK;
}
static int ec_import(int format, const uint8_t *in, size_t len, int type, EC_KEY **key) {
    if (format != 0) return CC_UNIMPLEMENTED;
    EC_KEY *k = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    EC_POINT *p = EC_POINT_new(EC_KEY_get0_group(k));
    size_t point = type == 1 ? len - 32 : len;
    if (!EC_POINT_oct2point(EC_KEY_get0_group(k), p, in, point, NULL) || !EC_KEY_set_public_key(k, p)) { EC_POINT_free(p); EC_KEY_free(k); return CC_DECODE; }
    EC_POINT_free(p);
    if (type == 1) { BIGNUM *d = BN_bin2bn(in + point, 32, NULL); EC_KEY_set_private_key(k, d); BN_free(d); }
    *key = k;
    return CC_OK;
}
static int ec_sign(EC_KEY *k, const uint8_t *hash, size_t n, uint8_t *sig, size_t *sig_len) {
    unsigned len = *sig_len;
    if (!ECDSA_sign(0, hash, n, sig, &len, k)) return CC_PARAM;
    *sig_len = len;
    return CC_OK;
}
static int ec_verify(EC_KEY *k, const uint8_t *hash, size_t n, const uint8_t *sig, size_t sig_len, uint32_t *valid) {
    int r = ECDSA_verify(0, hash, n, sig, sig_len, k);
    *valid = r == 1;
    return r < 0 ? CC_DECODE : CC_OK;
}

int v_abort_report(const char *f, const uint64_t *a);
int v_abort_report(const char *f, const uint64_t *a) { char m[1024]; v_snprintf(m, sizeof m, f, a); fprintf(stderr, "machorun: the program aborted: %s\n", m); _exit(134); }
VARIADIC(s_abort_report, v_abort_report, "x1");
int v_syslog(int priority, const char *f, const uint64_t *a);
int v_syslog(int priority, const char *f, const uint64_t *a) { if (trace()) { char m[1024]; v_snprintf(m, sizeof m, f, a); TRACE("syslog %d: %s", priority, m); } return 0; }
VARIADIC(s_syslog, v_syslog, "x2");
static double s_exp10(double x) { return exp10(x); }

static const struct { const char *name; void *value; } more[] = {
#define S(name) {#name, (void *)name}
#define R(name, value) {name, (void *)(value)}
    /* files */
    R("openat", s_openat), R("openat$NOCANCEL", s_openat), R("unlinkat", s_unlinkat), R("fchmodat", s_fchmodat), R("utimensat", s_utimensat),
    S(chdir), S(chown), S(fchmod), S(fchown), S(link), S(symlink), S(truncate), S(isatty), S(remove), S(umask), S(chmod), S(futimes),
    R("mkpath_np", s_mkpath), R("copyfile", s_copyfile), R("fcopyfile", s_fcopyfile), R("clonefile", s_clonefile),
    R("copyfile_state_alloc", s_state_alloc), R("copyfile_state_free", free),
    S(opendir), S(closedir), R("readdir", s_readdir), R("readdir$INODE64", s_readdir), R("opendir$INODE64", opendir), R("fdopendir", s_fdopendir), R("fdopendir$INODE64", s_fdopendir),
    R("statfs", s_statfs), R("statfs$INODE64", s_statfs), R("fstatfs", s_fstatfs), R("fstatfs$INODE64", s_fstatfs), R("statvfs", s_statvfs),
    S(fopen), S(fclose), S(fread), S(fseek), S(fseeko), S(ftello), S(ftell), S(getc), S(ungetc), S(fileno), S(setbuf), S(setvbuf), S(fgets), S(feof), S(ferror),
    S(fputwc), S(getwc), S(ungetwc), S(fgetwc), S(putwc), S(fdopen), S(rewind), S(clearerr), S(tmpfile),
    /* processes */
    S(fork), R("execv", s_execv), R("execve", s_execve), R("wait", s_wait), R("wait4", s_wait4), R("waitpid", s_waitpid), R("kill", s_kill), R("raise", s_raise), S(alarm),
    R("posix_spawn", s_posix_spawn), R("posix_spawnp", s_posix_spawn), R("posix_spawn_file_actions_init", fa_init), R("posix_spawn_file_actions_destroy", fa_destroy),
    R("posix_spawn_file_actions_addopen", fa_open), R("posix_spawn_file_actions_adddup2", fa_dup2), R("posix_spawn_file_actions_addclose", fa_close),
    R("sigaction", s_sigaction), R("sigprocmask", s_sigprocmask), R("pthread_sigmask", s_pthread_sigmask), R("task_set_exception_ports", s_task_ports), R("task_get_exception_ports", s_task_get_ports),
    R("getrlimit", s_getrlimit), R("setrlimit", s_setrlimit), S(getrusage), R("proc_pid_rusage", s_proc_pid_rusage), R("proc_name", s_proc_name),
    R("getpwuid", s_getpwuid), R("getpwnam", s_getpwnam), R("confstr", s_confstr), S(getsid), S(getpriority), R("uname", s_uname), S(gethostname),
    R("sem_open", s_sem_open), S(sem_close), S(sem_post), S(sem_wait), S(sem_unlink), S(sem_trywait),
    R("malloc_zone_statistics", s_malloc_zone_statistics), S(localtime_r), S(gmtime_r), S(strftime), S(mktime), S(timegm), S(localtime), S(gmtime), S(tzset),
    /* threads */
    R("pthread_rwlock_init", rw_init), R("pthread_rwlock_destroy", rw_destroy), R("pthread_rwlock_rdlock", rw_rdlock), R("pthread_rwlock_wrlock", rw_wrlock),
    R("pthread_rwlock_tryrdlock", rw_tryrdlock), R("pthread_rwlock_trywrlock", rw_trywrlock), R("pthread_rwlock_unlock", rw_unlock),
    R("pthread_mach_thread_np", s_mach_thread_np), R("pthread_key_delete", s_key_delete), R("__ulock_wait", s_ulock_wait), R("__ulock_wake", s_ulock_wake),
    /* the loader */
    R("abort_report_np", s_abort_report), R("syslog$DARWIN_EXTSN", s_syslog), R("syslog", s_syslog), S(openlog), S(closelog),
    R("_tlv_bootstrap", machorun_tlv_thunk), R("_tlv_atexit", s_register_remove),
    R("dlopen", machorun_dlopen), R("dlsym", machorun_dlsym), R("dlerror", machorun_dlerror), R("dladdr", machorun_dladdr), R("dlclose", s_dlclose),
    R("dlopen_preflight", s_dlopen_preflight), R("_dyld_find_unwind_sections", machorun_unwind_sections), R("_dyld_register_func_for_remove_image", s_register_remove),
    R("_dyld_register_func_for_add_image", s_register_remove), R("_NSGetExecutablePath", s_NSGetExecutablePath), R("_NSGetEnviron", s_NSGetEnviron),
    /* locales and characters */
    R("newlocale", s_newlocale), R("freelocale", s_freelocale), R("uselocale", s_newlocale), S(setlocale), R("___mb_cur_max_l", s_mb_cur_max_l), R("___mb_cur_max", s_mb_cur_max_l),
    R("localeconv_l", s_localeconv_l), S(localeconv), R("___tolower_l", s_tolower_l), R("___toupper_l", s_toupper_l), R("__tolower", s_ctolower), R("__toupper", s_ctoupper),
    R("__maskrune", s_maskrune), R("__maskrune_l", s_maskrune_l), R("_DefaultRuneLocale", rune_locale),
    R("strcoll_l", s_strcoll_l), R("strxfrm_l", s_strxfrm_l), R("wcscoll_l", s_wcscoll_l), R("wcsxfrm_l", s_wcsxfrm_l), R("strftime_l", s_strftime_l),
    R("strtod_l", s_strtod_l), R("strtof_l", s_strtof_l), R("strtold", s_strtold), R("strtold_l", s_strtold_l), R("strtoll_l", s_strtoll_l), R("strtoull_l", s_strtoull_l),
    S(strtof), S(strtoul), S(strtol), S(strcoll), S(strxfrm), S(strpbrk), S(strsignal), S(strcasestr), S(strrchr), S(strtok),
    R("btowc_l", s_btowc_l), R("wctob_l", s_wctob_l), R("mbtowc_l", s_mbtowc_l), R("mbrtowc_l", s_mbrtowc_l), R("mbrlen_l", s_mbrlen_l), R("wcrtomb_l", s_wcrtomb_l),
    R("mbsrtowcs_l", s_mbsrtowcs_l), R("mbsnrtowcs_l", s_mbsnrtowcs_l), R("wcsnrtombs_l", s_wcsnrtombs_l),
    S(btowc), S(wctob), S(mbtowc), S(mbrtowc), S(mbrlen), S(wcrtomb), S(mbsrtowcs), S(wcsrtombs),
    S(wcslen), S(wmemchr), S(wmemcmp), S(wmemcpy), S(wmemmove), S(wmemset), S(wcstod), S(wcstof), R("wcstold", s_wcstold), S(wcstol), S(wcstoll), S(wcstoul), S(wcstoull),
    R("snprintf_l", s_snprintf_l), R("asprintf_l", s_asprintf_l), R("sscanf", s_sscanf), R("sscanf_l", s_sscanf_l), R("swprintf", s_swprintf),
    S(catopen), S(catgets), S(catclose), S(nl_langinfo),
    /* numbers */
    S(acos), S(asin), S(atan), S(atan2), S(cos), S(cosh), S(sin), S(sinh), S(tan), S(tanh), S(modf), S(log2f), S(fabs), S(hypot), S(expm1), S(log1p), S(cbrt), S(fmin), S(fmax),
    S(powf), S(sqrtf), S(expf), S(logf), S(roundf), S(truncf), S(fmodf), S(nearbyint), S(rint), S(lround), S(llround), S(atof), S(atoll), S(labs), S(llabs),
    R("__exp10", s_exp10), S(random), S(srandom), S(rand), S(srand), S(feclearexcept), S(fetestexcept), S(fegetround), S(fesetround), S(__divti3), S(__udivti3),
    /* Apple's libraries */
    R("setjmp", s_setjmp), R("_setjmp", s_setjmp), R("longjmp", s_longjmp), R("_longjmp", s_longjmp), R("_Exit", _exit),
    R("CCRandomGenerateBytes", s_random_bytes), R("mach_port_deallocate", s_mach_port_deallocate), R("mach_thread_self", s_mach_thread_self),
    R("sys_icache_invalidate", s_icache), R("sys_dcache_flush", s_icache), R("uuid_unparse", s_uuid_unparse), R("uuid_unparse_upper", s_uuid_unparse),
    R("CCECCryptorGeneratePair", ec_generate), R("CCECGetKeySize", ec_size), R("CCECCryptorRelease", ec_release), R("CCECCryptorExportKey", ec_export),
    R("CCECCryptorImportKey", ec_import), R("CCECCryptorSignHash", ec_sign), R("CCECCryptorVerifyHash", ec_verify),
    S(archive_entry_free), S(archive_entry_new), S(archive_entry_pathname), R("archive_entry_set_filetype", s_entry_filetype), S(archive_entry_set_pathname),
    R("archive_entry_set_perm", s_entry_perm), S(archive_entry_set_size), S(archive_entry_size), S(archive_read_close), S(archive_read_data), S(archive_read_free),
    S(archive_read_new), S(archive_read_next_header), S(archive_read_open_memory), S(archive_read_support_filter_bzip2), S(archive_read_support_format_tar),
    S(archive_write_close), S(archive_write_data), S(archive_write_free), S(archive_write_header), S(archive_write_new), S(archive_write_open_memory),
    S(archive_write_set_format_pax_restricted), S(archive_error_string), S(archive_read_support_format_all), S(archive_read_support_filter_all),
    S(BZ2_bzBuffToBuffCompress), S(BZ2_bzBuffToBuffDecompress), S(BZ2_bzDecompress), S(BZ2_bzDecompressEnd), S(BZ2_bzDecompressInit),
    S(BZ2_bzCompress), S(BZ2_bzCompressEnd), S(BZ2_bzCompressInit),
    R("CC_SHA256_Init", sha_init), R("CC_SHA256_Update", sha_update), R("CC_SHA256_Final", sha_final),
    R("CFPreferencesGetAppBooleanValue", s_pref_bool), R("CFPreferencesGetAppIntegerValue", s_pref_int), R("CFStringCreateWithCString", s_cfstring),
    R("CFStringCreateWithCStringNoCopy", s_cfstring_nocopy), R("CFRelease", s_cfrelease), R("kCFAllocatorDefault", cf_data), R("kCFAllocatorNull", cf_data + 1),
    R("__CFConstantStringClassReference", cf_data + 2),
    R("dispatch_data_create_map", s_dispatch_data_map), R("xpc_release", s_nothing), R("_os_crash_msg", s_crash), R("_os_log_send_and_compose_impl", s_compose),
    R("os_fault_with_payload", s_fault), R("os_release", s_nothing), R("os_signpost_id_generate", s_nothing), R("_os_signpost_emit_with_name_impl", s_nothing),
    R("socket", s_socket), R("connect", s_connect), R("send", s_send), R("recv", s_recv), R("getaddrinfo", s_getaddrinfo), R("freeaddrinfo", s_nothing),
    R("gethostuuid", s_fault), R("sysctl", s_sysctl),
};

void *darwin_more_symbol(const char *name) {
    static int ready;
    if (!ready) { runes(); ready = 1; }
    for (size_t i = 0; i < sizeof more / sizeof *more; i++)
        if (!strcmp(more[i].name, name)) return more[i].value;
    return NULL;
}
