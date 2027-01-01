/* The part of macOS' libSystem that a small command-line program needs, on Linux.
 *
 * Differences that matter here: Apple passes variable arguments on the stack, struct stat, flags and error numbers are
 * laid out differently, pages have 16 KB, and locks are initialized by the program itself with Apple's constants.
 * Pointers to functions can be signed on arm64e, so they lose their signature before they are called. */
#define _GNU_SOURCE
#include "machorun.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/futex.h>
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#define PAGE 0x4000ul
#define PLAIN(f) ((__typeof__(f))((uint64_t)(f) & 0xffffffffffffull))
static int tracing;
static const char *program_name = "program";
#define TRACE(...) do { if (tracing) { fprintf(stderr, "machorun: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* --- printf ---------------------------------------------------------------------------------------------------- */

struct text { char *data; size_t length, room; };
static void add(struct text *t, const char *data, size_t length) {
    if (t->length + length + 1 > t->room) {
        t->room = (t->length + length + 1) * 2;
        t->data = realloc(t->data, t->room);
        if (!t->data) die("out of memory");
    }
    memcpy(t->data + t->length, data, length);
    t->length += length;
    t->data[t->length] = 0;
}

/* Apple's va_list is a pointer to 8-byte slots. */
static struct text format_text(const char *f, const uint64_t *arg) {
    struct text out = {0};
    int error = errno;
    add(&out, "", 0);
    while (*f) {
        size_t plain = strcspn(f, "%");
        add(&out, f, plain);
        f += plain;
        if (!*f) break;
        char spec[64] = "%";
        int n = 1, wide = 0;
        for (f++; *f && strchr("-+ #0123456789.*'", *f); f++) {
            if (*f == '*') n += snprintf(spec + n, sizeof spec - n, "%d", (int)*arg++);
            else spec[n++] = *f;
            if (n > 48) die("printf format is too long");
        }
        for (; *f && strchr("hljztqL", *f); f++) {
            if (*f == 'h') wide--;
            else wide = 2;
        }
        char kind = *f ? *f++ : '%', small[512], *big = small;
        uint64_t v = kind == '%' || kind == 'm' ? 0 : *arg++;
        double d;
        memcpy(&d, &v, 8);
        int length;
#define PUT(value) do { length = snprintf(small, sizeof small, spec, value); \
        if (length >= (int)sizeof small) { big = malloc(length + 1); snprintf(big, length + 1, spec, value); } } while (0)
        switch (kind) {
        case 'd': case 'i':
            strcpy(spec + n, "lld");
            PUT((long long)(wide == 2 ? (int64_t)v : wide == 0 ? (int32_t)v : wide == -1 ? (int16_t)v : (int8_t)v));
            break;
        case 'u': case 'x': case 'X': case 'o':
            spec[n] = spec[n + 1] = 'l'; spec[n + 2] = kind; spec[n + 3] = 0;
            PUT((unsigned long long)(wide == 2 ? v : wide == 0 ? (uint32_t)v : wide == -1 ? (uint16_t)v : (uint8_t)v));
            break;
        case 'c': strcpy(spec + n, "c"); PUT((int)v); break;
        case 's': strcpy(spec + n, "s"); PUT(v ? (const char *)v : "(null)"); break;
        case 'p': length = snprintf(small, sizeof small, "0x%llx", (unsigned long long)v); break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
            spec[n] = kind; spec[n + 1] = 0; PUT(d); break;
        case 'm': length = snprintf(small, sizeof small, "%s", strerror(error)); break;
        case '%': small[0] = '%'; length = 1; break;
        default: die("printf format %%%c isn't supported", kind);
        }
#undef PUT
        add(&out, big, length);
        if (big != small) free(big);
    }
    return out;
}

static int put_file(FILE *f, const char *format, const uint64_t *arg) {
    struct text t = format_text(format, arg);
    int n = fwrite(t.data, 1, t.length, f) == t.length ? (int)t.length : -1;
    free(t.data);
    return n;
}
static int put_buffer(char *to, size_t room, const char *format, const uint64_t *arg) {
    struct text t = format_text(format, arg);
    if (room) {
        size_t n = t.length < room ? t.length : room - 1;
        memcpy(to, t.data, n);
        to[n] = 0;
    }
    free(t.data);
    return t.length;
}
int v_printf(const char *f, const uint64_t *a) { return put_file(stdout, f, a); }
int v_fprintf(FILE *o, const char *f, const uint64_t *a) { return put_file(o, f, a); }
int v_snprintf(char *s, size_t n, const char *f, const uint64_t *a) { return put_buffer(s, n, f, a); }
int v_sprintf(char *s, const char *f, const uint64_t *a) { return put_buffer(s, SIZE_MAX, f, a); }
int v_snprintf_chk(char *s, size_t n, int x, size_t y, const char *f, const uint64_t *a) { (void)x; (void)y; return put_buffer(s, n, f, a); }
int v_sprintf_chk(char *s, int x, size_t y, const char *f, const uint64_t *a) { (void)x; return put_buffer(s, y, f, a); }
int v_asprintf(char **s, const char *f, const uint64_t *a) { struct text t = format_text(f, a); *s = t.data; return t.length; }
int v_dprintf(int fd, const char *f, const uint64_t *a) {
    struct text t = format_text(f, a);
    int n = write(fd, t.data, t.length);
    free(t.data);
    return n;
}

/* Variable arguments start at the caller's stack pointer: hand it on as one more ordinary argument. */
#define VARIADIC(name, target, reg) int name(void); \
    asm(".text\n.global " #name "\n.type " #name ", %function\n" #name ":\n mov " reg ", sp\n b " #target "\n")
VARIADIC(s_printf, v_printf, "x1");
VARIADIC(s_fprintf, v_fprintf, "x2");
VARIADIC(s_snprintf, v_snprintf, "x3");
VARIADIC(s_sprintf, v_sprintf, "x2");
VARIADIC(s_snprintf_chk, v_snprintf_chk, "x5");
VARIADIC(s_sprintf_chk, v_sprintf_chk, "x4");
VARIADIC(s_asprintf, v_asprintf, "x2");
VARIADIC(s_dprintf, v_dprintf, "x2");
int s_vm_remap(void); /* its last three arguments are on the stack: x8 can't carry a ninth in C */
asm(".text\n.global s_vm_remap\n.type s_vm_remap, %function\ns_vm_remap:\n mov x9, sp\n stp x29, x30, [sp, #-32]!\n mov x29, sp\n"
    " str x9, [sp, #-16]!\n bl v_vm_remap\n mov sp, x29\n ldp x29, x30, [sp], #32\n ret\n");
VARIADIC(s_open, v_open, "x2");
VARIADIC(s_fcntl, v_fcntl, "x2");
int s_chkstk(void);
asm(".text\n.global s_chkstk\n.type s_chkstk, %function\ns_chkstk:\n ret\n");

/* --- files and memory -------------------------------------------------------------------------------------------- */

static int *s_error(void) {
    if (errno == EAGAIN) errno = 35;
    return &errno;
}

int v_open(const char *path, int flags, const uint64_t *arg) {
    int f = flags & 3;
    if (flags & 0x4) f |= O_NONBLOCK;
    if (flags & 0x8) f |= O_APPEND;
    if (flags & 0x200) f |= O_CREAT;
    if (flags & 0x400) f |= O_TRUNC;
    if (flags & 0x800) f |= O_EXCL;
    if (flags & 0x1000000) f |= O_CLOEXEC;
    int fd = open(path, f, flags & 0x200 ? (int)*arg : 0);
    TRACE("open %s -> %d", path, fd);
    return fd;
}

int v_fcntl(int fd, int command, const uint64_t *arg) {
    switch (command) {
    case 0: return fcntl(fd, F_DUPFD, (int)*arg);
    case 1: case 2: return fcntl(fd, command, (int)*arg);
    case 3: return (fcntl(fd, F_GETFL) & 3);
    case 50: { /* F_GETPATH */
        char link[64];
        snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        ssize_t n = readlink(link, (char *)*arg, 1023);
        if (n < 0) return -1;
        ((char *)*arg)[n] = 0;
        return 0;
    }
    case 42: case 44: case 45: case 48: case 51: return 0; /* hints about storage */
    case 7: case 8: case 9: { /* F_GETLK, F_SETLK, F_SETLKW: struct flock is start, len, pid, type, whence on macOS */
        uint8_t *m = (uint8_t *)*arg;
        struct flock l = {0};
        int64_t start, len; int32_t pid; int16_t type, whence;
        memcpy(&start, m, 8); memcpy(&len, m + 8, 8); memcpy(&pid, m + 16, 4); memcpy(&type, m + 20, 2); memcpy(&whence, m + 22, 2);
        l.l_start = start; l.l_len = len; l.l_pid = pid; l.l_whence = whence;
        l.l_type = type == 1 ? F_RDLCK : type == 3 ? F_WRLCK : F_UNLCK;   /* macOS: F_RDLCK 1, F_UNLCK 2, F_WRLCK 3 */
        int r = fcntl(fd, command == 7 ? F_GETLK : command == 8 ? F_SETLK : F_SETLKW, &l);
        if (!r && command == 7) {
            type = l.l_type == F_RDLCK ? 1 : l.l_type == F_WRLCK ? 3 : 2; start = l.l_start; len = l.l_len; pid = l.l_pid;
            memcpy(m, &start, 8); memcpy(m + 8, &len, 8); memcpy(m + 16, &pid, 4); memcpy(m + 20, &type, 2);
        }
        return r;
    }
    }
    fprintf(stderr, "machorun: fcntl %d isn't supported\n", command);
    errno = EINVAL;
    return -1;
}

static int convert(int result, const struct stat *s, uint8_t *to) {
    if (result) return result;
    memset(to, 0, 144);
#define FIELD(offset, type, value) do { type x = (type)(value); memcpy(to + offset, &x, sizeof x); } while (0)
    FIELD(0, int32_t, s->st_dev); FIELD(4, uint16_t, s->st_mode); FIELD(6, uint16_t, s->st_nlink);
    FIELD(8, uint64_t, s->st_ino); FIELD(16, uint32_t, s->st_uid); FIELD(20, uint32_t, s->st_gid);
    FIELD(24, int32_t, s->st_rdev);
    memcpy(to + 32, &s->st_atim, 16); memcpy(to + 48, &s->st_mtim, 16); memcpy(to + 64, &s->st_ctim, 16); memcpy(to + 80, &s->st_mtim, 16);
    FIELD(96, int64_t, s->st_size); FIELD(104, int64_t, s->st_blocks); FIELD(112, int32_t, s->st_blksize);
    return 0;
}
static int s_fstat(int fd, void *to) { struct stat s; return convert(fstat(fd, &s), &s, to); }
static int s_stat(const char *path, void *to) { struct stat s; return convert(stat(path, &s), &s, to); }
static int s_lstat(const char *path, void *to) { struct stat s; return convert(lstat(path, &s), &s, to); }

/* What is mapped where. mach_vm_remap() shows the same memory at a second address, which Linux only does for files. So
 * memory without a file comes from one in RAM, and mappings of files are remembered with a descriptor of their own. */
/* fd: one descriptor per open file (its device, inode and access mode), shared by every mapping of it and closed with the last: a compiler that maps a thousand
   libraries of one folder keeps a thousand, not one per mapping */
struct region { uint64_t start, size, offset; int fd, flags; uint64_t dev, ino; int mode; };
static struct region *regions;
static size_t region_count, region_room;
static pthread_mutex_t region_lock = PTHREAD_MUTEX_INITIALIZER;
static int ram = -1;
static int pinned = -1;   /* the descriptor a new mapping takes: forget() must not close it while the mapping replaces older ones of the same file */
static uint64_t ram_end;

static void remember(struct region r) {
    if (region_count == region_room) {
        region_room = region_room ? region_room * 2 : 64;
        regions = realloc(regions, region_room * sizeof *regions);
        if (!regions) die("out of memory");
    }
    regions[region_count++] = r;
}
static void dropped(struct region r) { /* this piece isn't mapped any more */
    if (r.fd == ram) {
        for (size_t i = 0; i < region_count; i++)
            if (regions[i].fd == ram && regions[i].offset < r.offset + r.size && r.offset < regions[i].offset + regions[i].size) return;
        fallocate(ram, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, r.offset, r.size);
        return;
    }
    if (r.fd == pinned) return;
    for (size_t i = 0; i < region_count; i++) if (regions[i].fd == r.fd) return;
    close(r.fd);
}
static void forget(uint64_t start, uint64_t size) {
    for (size_t i = region_count; i-- > 0;) {
        struct region r = regions[i];
        uint64_t end = r.start + r.size, from = r.start > start ? r.start : start, to = end < start + size ? end : start + size;
        if (from >= to) continue;
        regions[i] = regions[--region_count];
        struct region a = r, b = r, c = r;
        a.size = from - r.start;
        b.start = to; b.size = end - to; b.offset = r.offset + (to - r.start);
        c.start = from; c.size = to - from; c.offset = r.offset + (from - r.start);
        if (from > r.start) remember(a);
        if (to < end) remember(b);
        dropped(c);
    }
}
/* fd -1: new memory */
static void *map(uint64_t address, uint64_t length, int prot, int flags, int fd, uint64_t offset, int fixed) {
    length = (length + PAGE - 1) & ~(PAGE - 1); /* programs count on 16 KB pages */
    if (!length) { errno = EINVAL; return MAP_FAILED; }
    uint64_t start = address;
    pthread_mutex_lock(&region_lock);
    if (!fixed) {
        uint64_t room = (uint64_t)mmap((void *)address, length + PAGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if ((void *)room == MAP_FAILED) { pthread_mutex_unlock(&region_lock); return MAP_FAILED; }
        start = (room + PAGE - 1) & ~(PAGE - 1);
        if (start > room) munmap((void *)room, start - room);
        if (room + PAGE > start) munmap((void *)(start + length), room + PAGE - start);
    }
    int own = -1, mode = 0;
    struct stat st = {0};
    if (fd < 0) {
        if (ram < 0 && (ram = memfd_create("memory", MFD_CLOEXEC)) < 0) die("no memory: %s", strerror(errno));
        own = ram;
        offset = ram_end;
        flags = MAP_SHARED | MAP_NORESERVE;
        if (ftruncate(ram, ram_end += length)) die("no memory: %s", strerror(errno));
    } else {
        if (fd == ram) own = ram;
        else {
            if (fstat(fd, &st)) { pthread_mutex_unlock(&region_lock); return MAP_FAILED; }
            mode = fcntl(fd, F_GETFL) & O_ACCMODE;
            for (size_t i = 0; i < region_count && own < 0; i++)
                if (regions[i].fd != ram && regions[i].dev == (uint64_t)st.st_dev && regions[i].ino == (uint64_t)st.st_ino && regions[i].mode == mode) own = regions[i].fd;
            if (own < 0) {
                if ((own = dup(fd)) < 0) die("too many files are open (%zu mappings of files; ulimit -n)", region_count);
                fcntl(own, F_SETFD, FD_CLOEXEC);
            }
        }
    }
    void *result = mmap((void *)start, length, prot, flags | MAP_FIXED, own, offset);
    int error = errno;
    if (result == MAP_FAILED) {
        if (!fixed) munmap((void *)start, length);
        int shared = 0;
        for (size_t i = 0; i < region_count; i++) if (regions[i].fd == own) shared = 1;
        if (own != ram && !shared) close(own);
    } else {
        pinned = own;
        forget(start, length);
        pinned = -1;
        remember((struct region){start, length, offset, own, flags, (uint64_t)st.st_dev, (uint64_t)st.st_ino, mode});
    }
    pthread_mutex_unlock(&region_lock);
    TRACE("map %llu bytes, fd %d -> %p", (unsigned long long)length, fd, result);
    errno = error;
    return result;
}
static int unmap(uint64_t start, uint64_t size) {
    size = (size + PAGE - 1) & ~(PAGE - 1);
    pthread_mutex_lock(&region_lock);
    int result = munmap((void *)start, size);
    if (!result) forget(start, size);
    pthread_mutex_unlock(&region_lock);
    return result;
}
static void *s_mmap(void *address, size_t length, int prot, int flags, int fd, off_t offset) {
    int private = (flags & 2) != 0, anonymous = (flags & 0x1000) != 0;
    if (offset & (PAGE - 1)) { errno = EINVAL; return MAP_FAILED; }
    return map((uint64_t)address, length, prot & 7, private ? MAP_PRIVATE : MAP_SHARED, anonymous ? -1 : fd, anonymous ? 0 : offset, (flags & 0x10) != 0);
}
static int s_munmap(void *p, size_t n) { return unmap((uint64_t)p, n); }

/* kern_return_t: 0 success, 1 invalid address, 3 no space, 4 invalid argument */
static int s_vm_allocate(uint32_t task, uint64_t *address, uint64_t size, int flags) {
    (void)task;
    int anywhere = flags & 1;
    void *p = map(anywhere ? 0 : *address & ~(PAGE - 1), size, PROT_READ | PROT_WRITE, 0, -1, 0, !anywhere);
    if (p == MAP_FAILED) return 3;
    *address = (uint64_t)p;
    return 0;
}
static int s_vm_deallocate(uint32_t task, uint64_t address, uint64_t size) { (void)task; return size && unmap(address, size) ? 4 : 0; }
int v_vm_remap(uint32_t task, uint64_t *target, uint64_t size, uint64_t mask, int flags, uint32_t from_task, uint64_t source, int copy, const uint64_t *arg);
int v_vm_remap(uint32_t task, uint64_t *target, uint64_t size, uint64_t mask, int flags, uint32_t from_task, uint64_t source, int copy, const uint64_t *arg) {
    (void)task; (void)from_task;
    uint64_t skip = source & (PAGE - 1), end;
    int anywhere = flags & 1, prot = PROT_READ | PROT_WRITE;
    source -= skip;
    size = (size + skip + PAGE - 1) & ~(PAGE - 1);
    if (mask > PAGE - 1 || !size) die("mach_vm_remap: mask %llx, size %llu isn't supported", (unsigned long long)mask, (unsigned long long)size);
    end = source + size;
    uint64_t place = (uint64_t)map(anywhere ? 0 : *target & ~(PAGE - 1), size, prot, 0, -1, 0, !anywhere);
    if ((void *)place == MAP_FAILED) return 3;
    for (uint64_t at = source; at < end;) {
        struct region r = {0};
        pthread_mutex_lock(&region_lock);
        for (size_t i = 0; i < region_count; i++) if (regions[i].start <= at && at < regions[i].start + regions[i].size) r = regions[i];
        pthread_mutex_unlock(&region_lock);
        uint64_t length = r.size ? r.start + r.size - at : 0, to = place + (at - source);
        if (length > end - at) length = end - at;
        /* A private mapping of a file could have been written to, then only its memory tells. Reading is all the helper does. */
        if (!r.size) die("mach_vm_remap: nothing known about %llx", (unsigned long long)at);
        if (copy && r.fd == ram) {
            /* oahd-helper gives the source back right after this, so the target gets its pages. Saves a gigabyte. */
            if (map(to, length, prot, r.flags, ram, r.offset + (at - r.start), 1) == MAP_FAILED) return 3;
        } else if (copy) memcpy((void *)to, (void *)at, length);
        else if (map(to, length, r.flags & MAP_PRIVATE ? PROT_READ : prot, r.flags, r.fd, r.offset + (at - r.start), 1) == MAP_FAILED) return 3;
        if (!copy && r.flags & MAP_PRIVATE) {
            if (memcmp((void *)to, (void *)at, length < PAGE ? length : PAGE)) die("mach_vm_remap: a changed file mapping isn't supported");
            prot = PROT_READ;
        }
        at += length;
    }
    *target = place + (flags & 0x100000 ? skip : 0); /* VM_FLAGS_RETURN_DATA_ADDR */
    if (arg[0]) *(int *)arg[0] = prot;
    if (arg[1]) *(int *)arg[1] = prot;
    return 0;
}
static int s_mprotect(void *p, size_t n, int prot) { return mprotect(p, (n + PAGE - 1) & ~(PAGE - 1), prot & 7); }
static int s_madvise(void *p, size_t n, int a) { (void)p; (void)n; (void)a; return 0; }
static int s_msync(void *p, size_t n, int f) { return msync(p, n, f & 1 ? MS_ASYNC : MS_SYNC); }

static void *type_malloc(size_t n, uint64_t t) { (void)t; return malloc(n); }
static void *type_calloc(size_t n, size_t s, uint64_t t) { (void)t; return calloc(n, s); }
static void *type_realloc(void *p, size_t n, uint64_t t) { (void)t; return realloc(p, n); }
static void *type_aligned(size_t a, size_t n, uint64_t t) { (void)t; void *p; return posix_memalign(&p, a < 8 ? 8 : a, n) ? NULL : p; }
static int type_posix(void **p, size_t a, size_t n, uint64_t t) { (void)t; return posix_memalign(p, a, n); }
static void *type_valloc(size_t n, uint64_t t) { return type_aligned(PAGE, n, t); }
static void *s_valloc(size_t n) { return type_aligned(PAGE, n, 0); }
static void *s_reallocf(void *p, size_t n) { void *q = realloc(p, n); if (!q) free(p); return q; }

static void *memcpy_chk(void *a, const void *b, size_t n, size_t m) { if (n > m) die("buffer overflow"); return memcpy(a, b, n); }
static void *memmove_chk(void *a, const void *b, size_t n, size_t m) { if (n > m) die("buffer overflow"); return memmove(a, b, n); }
static void *memset_chk(void *a, int c, size_t n, size_t m) { if (n > m) die("buffer overflow"); return memset(a, c, n); }
static size_t s_strlcpy(char *a, const char *b, size_t n) { size_t l = strlen(b); if (n) { size_t k = l < n ? l : n - 1; memcpy(a, b, k); a[k] = 0; } return l; }
static size_t s_strlcat(char *a, const char *b, size_t n) { size_t l = strnlen(a, n); return l == n ? n + strlen(b) : l + s_strlcpy(a + l, b, n - l); }
static size_t strlcpy_chk(char *a, const char *b, size_t n, size_t m) { if (n > m) die("buffer overflow"); return s_strlcpy(a, b, n); }
static size_t strlcat_chk(char *a, const char *b, size_t n, size_t m) { if (n > m) die("buffer overflow"); return s_strlcat(a, b, n); }
static char *strcpy_chk(char *a, const char *b, size_t m) { return memcpy_chk(a, b, strlen(b) + 1, m); }
static char *strcat_chk(char *a, const char *b, size_t m) { size_t l = strlen(a); strcpy_chk(a + l, b, m - l); return a; }
static char *strncpy_chk(char *a, const char *b, size_t n, size_t m) { if (n > m) die("buffer overflow"); return strncpy(a, b, n); }
static void pattern(uint8_t *to, const uint8_t *from, size_t n, size_t width) { for (size_t i = 0; i < n; i++) to[i] = from[i % width]; }
static void pattern4(void *a, const void *b, size_t n) { pattern(a, b, n, 4); }
static void pattern8(void *a, const void *b, size_t n) { pattern(a, b, n, 8); }
static void pattern16(void *a, const void *b, size_t n) { pattern(a, b, n, 16); }
static int s_memset_s(void *a, size_t m, int c, size_t n) { memset(a, c, n < m ? n : m); return n > m; }
static int s_strerror_r(int e, char *to, size_t n) { s_strlcpy(to, strerror(e), n); return 0; }

/* --- digests ------------------------------------------------------------------------------------------------------- */

/* Apple's <corecrypto/ccdigest.h>: a context is the number of bits, the state, one block and the bytes in it. */
struct digest {
    size_t output, state, block, oid_size;
    const uint8_t *oid;
    const void *initial;
    void (*compress)(uint32_t *state, size_t blocks, const uint8_t *data);
    void (*final)(const struct digest *d, uint8_t *context, uint8_t *to);
    uint64_t kind;
    void *pair;
};
static uint32_t big(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t left(uint32_t v, int n) { return v << n | v >> (32 - n); }
static void sha1_compress(uint32_t *h, size_t blocks, const uint8_t *data) {
    for (; blocks--; data += 64) {
        uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            w[i] = i < 16 ? big(data + 4 * i) : left(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            uint32_t f = i < 20 ? ((b & c) | (~b & d)) + 0x5a827999 : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1
                       : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc : (b ^ c ^ d) + 0xca62c1d6;
            uint32_t t = left(a, 5) + f + e + w[i];
            e = d; d = c; c = left(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
}
static const uint32_t k256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};
static void sha256_compress(uint32_t *h, size_t blocks, const uint8_t *data) {
    for (; blocks--; data += 64) {
        uint32_t w[64], v[8];
        memcpy(v, h, 32);
        for (int i = 0; i < 64; i++) {
            if (i < 16) w[i] = big(data + 4 * i);
            else {
                uint32_t x = w[i - 15], y = w[i - 2];
                w[i] = w[i - 16] + w[i - 7] + (left(x, 25) ^ left(x, 14) ^ x >> 3) + (left(y, 15) ^ left(y, 13) ^ y >> 10);
            }
            uint32_t e = v[4], a = v[0];
            uint32_t t = v[7] + (left(e, 26) ^ left(e, 21) ^ left(e, 7)) + ((e & v[5]) ^ (~e & v[6])) + k256[i] + w[i];
            uint32_t u = (left(a, 30) ^ left(a, 19) ^ left(a, 10)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 28);
            v[4] += t;
            v[0] = t + u;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
}
static void digest_init(const struct digest *d, uint8_t *c) {
    memset(c, 0, 8 + d->state + d->block + 4);
    memcpy(c + 8, d->initial, d->state);
}
static void digest_update(const struct digest *d, uint8_t *c, size_t n, const uint8_t *data) {
    uint32_t used;
    uint64_t bits;
    memcpy(&used, c + 8 + d->state + d->block, 4);
    memcpy(&bits, c, 8);
    bits += (uint64_t)n * 8; /* all of them here, final() adds nothing */
    memcpy(c, &bits, 8);
    uint8_t *box = c + 8 + d->state;
    if (used) {
        size_t part = d->block - used < n ? d->block - used : n;
        memcpy(box + used, data, part);
        used += part; data += part; n -= part;
        if (used == d->block) { d->compress((uint32_t *)(c + 8), 1, box); used = 0; }
    }
    if (n >= d->block) { d->compress((uint32_t *)(c + 8), n / d->block, data); data += n / d->block * d->block; n %= d->block; }
    if (n) { memcpy(box, data, n); used = n; }
    memcpy(box + d->block, &used, 4);
}
static void digest_final(const struct digest *d, uint8_t *c, uint8_t *to) {
    uint64_t bits;
    uint32_t used, state[8];
    memcpy(&bits, c, 8);
    memcpy(&used, c + 8 + d->state + d->block, 4);
    uint8_t tail[128] = {0};
    memcpy(tail, c + 8 + d->state, used);
    tail[used] = 0x80;
    size_t length = used < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++) tail[length - 1 - i] = bits >> 8 * i;
    memcpy(state, c + 8, d->state);
    d->compress(state, length / 64, tail);
    for (size_t i = 0; i < d->output; i++) to[i] = state[i / 4] >> (24 - 8 * (i % 4));
}
static const uint32_t start1[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
static const uint32_t start256[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
static const struct digest d_sha1 = {20, 20, 64, 7, (const uint8_t *)"\x06\x05\x2b\x0e\x03\x02\x1a", start1, sha1_compress, digest_final, 0, NULL};
static const struct digest d_sha256 = {32, 32, 64, 11, (const uint8_t *)"\x06\x09\x60\x86\x48\x01\x65\x03\x04\x02\x01", start256, sha256_compress, digest_final, 0, NULL};
static const struct digest *s_sha1(void) { return &d_sha1; }
static const struct digest *s_sha256(void) { return &d_sha256; }
static uint8_t *s_cc_sha256(const void *data, uint32_t n, uint8_t *to) {
    uint8_t c[8 + 32 + 64 + 4];
    digest_init(&d_sha256, c);
    digest_update(&d_sha256, c, n, data);
    digest_final(&d_sha256, c, to);
    return to;
}

/* --- libc++'s std::string ---------------------------------------------------------------------------------------------- */

/* On ARM Macs: data, size, capacity with the top bit set, or up to 22 characters in place with the size in the last byte. */
union string { struct { char *data; uint64_t size, room; } l; struct { char data[23]; uint8_t size; } s; };
static void string_grow(union string *s, size_t old_room, size_t more, size_t size, size_t before, size_t gone, size_t added) {
    size_t want = old_room + more, room = want > 2 * old_room ? want : 2 * old_room;
    room = room < 23 ? 24 : (room | 15) + 1;
    int is_long = s->s.size >> 7;
    char *old = is_long ? s->l.data : s->s.data, *data = malloc(room);
    if (!data) die("out of memory");
    memcpy(data, old, before);
    memcpy(data + before + added, old + before + gone, size - gone - before);
    if (is_long) free(old);
    s->l.data = data;
    s->l.size = before + added + (size - gone - before);
    s->l.room = room | 1ull << 63;
}
static union string *string_append(union string *s, const char *from, size_t n) {
    int is_long = s->s.size >> 7;
    size_t size = is_long ? s->l.size : s->s.size, room = is_long ? (s->l.room & ~(1ull << 63)) - 1 : 22;
    if (n > room - size) {
        char *mine = malloc(n); /* from may be a part of the string itself */
        if (!mine) die("out of memory");
        memcpy(mine, from, n);
        string_grow(s, room, size + n - room, size, size, 0, n);
        memcpy(s->l.data + size, mine, n);
        s->l.data[size + n] = 0;
        free(mine);
        return s;
    }
    char *data = is_long ? s->l.data : s->s.data;
    memmove(data + size, from, n);
    data[size + n] = 0;
    if (is_long) s->l.size = size + n; else s->s.size = size + n;
    return s;
}

static void string_push(union string *s, char c) { string_append(s, &c, 1); }

/* --- locks and threads --------------------------------------------------------------------------------------------- */

static void futex_wait(uint32_t *p, uint32_t value, const struct timespec *until) {
    syscall(SYS_futex, p, FUTEX_WAIT_BITSET_PRIVATE | (until ? FUTEX_CLOCK_REALTIME : 0), value, until, NULL, FUTEX_BITSET_MATCH_ANY);
}
static void futex_wake(uint32_t *p, int count) { syscall(SYS_futex, p, FUTEX_WAKE_PRIVATE, count, NULL, NULL, 0); }
static void lock_word(uint32_t *p) {
    uint32_t free_ = 0;
    if (__atomic_compare_exchange_n(p, &free_, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(p, 2, __ATOMIC_ACQUIRE)) futex_wait(p, 2, NULL);
}
static int try_word(uint32_t *p) { uint32_t f = 0; return __atomic_compare_exchange_n(p, &f, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED); }
static void unlock_word(uint32_t *p) { if (__atomic_exchange_n(p, 0, __ATOMIC_RELEASE) == 2) futex_wake(p, 1); }

/* Apple's pthread_mutex_t has 64 bytes: a signature, then room of its own. Zeros after it mean "unlocked". */
struct mutex { uint64_t signature; uint32_t word, owner, depth, recursive; };
struct cond { uint64_t signature; uint32_t sequence; };
static uint32_t me(void) { static __thread uint32_t id; if (!id) id = syscall(SYS_gettid); return id; }
static int recursive(struct mutex *m) { return m->recursive || (uint32_t)m->signature == 0x32AAABA2; }
static int mutex_init(struct mutex *m, const uint32_t *attribute) {
    memset(m, 0, sizeof *m);
    m->signature = 0x32AAABA7;
    m->recursive = attribute && attribute[2] == 2;
    return 0;
}
static int mutex_lock(struct mutex *m) {
    if (recursive(m) && __atomic_load_n(&m->owner, __ATOMIC_RELAXED) == me()) { m->depth++; return 0; }
    lock_word(&m->word);
    __atomic_store_n(&m->owner, me(), __ATOMIC_RELAXED);
    return 0;
}
static int mutex_trylock(struct mutex *m) {
    if (recursive(m) && __atomic_load_n(&m->owner, __ATOMIC_RELAXED) == me()) { m->depth++; return 0; }
    if (!try_word(&m->word)) return EBUSY;
    __atomic_store_n(&m->owner, me(), __ATOMIC_RELAXED);
    return 0;
}
static int mutex_unlock(struct mutex *m) {
    if (m->depth) { m->depth--; return 0; }
    __atomic_store_n(&m->owner, 0, __ATOMIC_RELAXED);
    unlock_word(&m->word);
    return 0;
}
static int nothing(void) { return 0; }
static int attr_init(uint32_t *a) { a[0] = a[1] = a[2] = 0; return 0; }
static int attr_settype(uint32_t *a, int type) { a[2] = type; return 0; }
static int cond_init(struct cond *c, const void *a) { (void)a; memset(c, 0, sizeof *c); c->signature = 0x3CB0B1BB; return 0; }
static int cond_timedwait(struct cond *c, struct mutex *m, const struct timespec *until) {
    uint32_t seen = __atomic_load_n(&c->sequence, __ATOMIC_ACQUIRE);
    mutex_unlock(m);
    futex_wait(&c->sequence, seen, until);
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    int late = until && (now.tv_sec > until->tv_sec || (now.tv_sec == until->tv_sec && now.tv_nsec >= until->tv_nsec));
    mutex_lock(m);
    return late ? 60 : 0; /* Apple's ETIMEDOUT */
}
static int cond_wait(struct cond *c, struct mutex *m) { return cond_timedwait(c, m, NULL); }
static int cond_signal(struct cond *c) { __atomic_add_fetch(&c->sequence, 1, __ATOMIC_RELEASE); futex_wake(&c->sequence, 1); return 0; }
static int cond_broadcast(struct cond *c) { __atomic_add_fetch(&c->sequence, 1, __ATOMIC_RELEASE); futex_wake(&c->sequence, INT_MAX); return 0; }

static struct mutex once_lock = {.signature = 0x32AAABA2};
static void once(uint64_t *state, void (*function)(void *), void *context) {
    if (__atomic_load_n(state, __ATOMIC_ACQUIRE) == ~0ull) return;
    mutex_lock(&once_lock);
    if (*state != ~0ull) { PLAIN(function)(context); __atomic_store_n(state, ~0ull, __ATOMIC_RELEASE); }
    mutex_unlock(&once_lock);
}
static void run_void(void *f) { ((void (*)(void))f)(); }
static int s_pthread_once(uint64_t *state, void (*f)(void)) { once(state, run_void, (void *)PLAIN(f)); return 0; }
struct block { void *isa; int flags, reserved; void (*invoke)(); };
static void s_dispatch_once(uint64_t *state, struct block *b) { once(state, (void (*)(void *))b->invoke, b); }
static void s_dispatch_once_f(uint64_t *state, void *c, void (*f)(void *)) { once(state, f, c); }
/* On all cores, as macOS does it. The caller works, too. Inside of it, a second one runs on its thread alone. */
struct apply { size_t next, count; struct block *block; void *context; void (*function)(void *, size_t); };
static __thread int applying;
static long most_threads;
static void *apply_some(void *p) {
    struct apply *a = p;
    applying++;
    for (size_t i; (i = __atomic_fetch_add(&a->next, 1, __ATOMIC_RELAXED)) < a->count;) {
        if (a->block) PLAIN(a->block->invoke)(a->block, i); else a->function(a->context, i);
        if (applying == 1 && i % 16 == 15) malloc_trim(0); /* what one image needed isn't of use for the others */
    }
    applying--;
    return NULL;
}
static void apply(struct apply a) {
    long threads = applying ? 1 : most_threads, made = 0;
    if ((size_t)threads > a.count) threads = a.count;
    if (threads > 64) threads = 64;
    pthread_t list[64];
    pthread_attr_t big;
    pthread_attr_init(&big);
    pthread_attr_setstacksize(&big, 1 << 23);
    while (made + 1 < threads && !pthread_create(&list[made], &big, apply_some, &a)) made++;
    pthread_attr_destroy(&big);
    apply_some(&a);
    while (made > 0) pthread_join(list[--made], NULL);
}
static void s_dispatch_apply(size_t n, void *q, struct block *b) { (void)q; apply((struct apply){0, n, b, NULL, NULL}); }
static void s_dispatch_apply_f(size_t n, void *q, void *c, void (*f)(void *, size_t)) { (void)q; apply((struct apply){0, n, NULL, c, PLAIN(f)}); }

static void *s_queue_create(const char *label, void *attribute) {
    (void)label; (void)attribute;
    struct mutex *m = calloc(1, 64);
    if (m) m->signature = 0x32AAABA2;
    return m;
}
static void s_dispatch_sync(struct mutex *queue, struct block *b) { mutex_lock(queue); PLAIN(b->invoke)(b); mutex_unlock(queue); }
static void block_assign(void *to, const void *object, int flags) { (void)flags; memcpy(to, &object, 8); } /* blocks never leave the stack */

struct start { void *(*function)(void *); void *argument; };
static void *run_thread(void *p) { struct start s = *(struct start *)p; free(p); return s.function(s.argument); }
static int s_pthread_create(pthread_t *t, const uint64_t *attribute, void *(*function)(void *), void *argument) {
    struct start *s = malloc(sizeof *s);
    *s = (struct start){PLAIN(function), argument};
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, attribute && attribute[1] > 1 << 23 ? attribute[1] : 1 << 23);
    int result = pthread_create(t, &a, run_thread, s);
    pthread_attr_destroy(&a);
    return result;
}
static int thread_attr_init(uint64_t *a) { memset(a, 0, 64); a[0] = 0x54485241; return 0; }
static int thread_attr_stack(uint64_t *a, size_t n) { a[1] = n; return 0; }
static int s_key_create(uint64_t *key, void (*f)(void *)) { pthread_key_t k; int r = pthread_key_create(&k, f ? PLAIN(f) : NULL); *key = k; return r; }
static int s_setspecific(uint64_t key, const void *v) { return pthread_setspecific(key, v); }
static void *s_getspecific(uint64_t key) { return pthread_getspecific(key); }
static int s_setname(const char *n) { (void)n; return 0; }
static int s_main_np(void) { return getpid() == (int)me(); }

/* --- the system -------------------------------------------------------------------------------------------------------- */

static long s_sysconf(int name) {
    switch (name) {
    case 29: return PAGE;
    case 57: case 58: return sysconf(_SC_NPROCESSORS_ONLN);
    case 200: return sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE) / PAGE;
    }
    TRACE("sysconf %d isn't known", name);
    errno = EINVAL;
    return -1;
}
static int s_sysctlbyname(const char *name, void *to, size_t *size, void *new_, size_t new_size) {
    (void)new_; (void)new_size;
    uint64_t v;
    if (!strcmp(name, "hw.ncpu") || !strcmp(name, "hw.activecpu") || !strcmp(name, "hw.logicalcpu") || !strcmp(name, "hw.physicalcpu"))
        v = sysconf(_SC_NPROCESSORS_ONLN);
    else if (!strcmp(name, "hw.pagesize")) v = PAGE;
    else if (!strcmp(name, "hw.memsize")) v = (uint64_t)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE);
    else if (!strcmp(name, "kern.bootargs")) { errno = ENOENT; return -1; }
    else { fprintf(stderr, "machorun: sysctl %s isn't known\n", name); errno = ENOENT; return -1; }
    size_t n = to && size && *size < 8 ? *size : 8;
    if (to) memcpy(to, &v, n);
    if (size) *size = n;
    return 0;
}
static int s_getpagesize(void) { return PAGE; }
static uint64_t s_absolute(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static int s_timebase(uint32_t *to) { to[0] = to[1] = 1; return 0; }
static int s_clock_gettime(int clock, struct timespec *t) { return clock_gettime(clock == 0 ? CLOCK_REALTIME : clock == 12 ? CLOCK_PROCESS_CPUTIME_ID : clock == 16 ? CLOCK_THREAD_CPUTIME_ID : CLOCK_MONOTONIC, t); }
static uint64_t s_clock_nsec(int clock) { struct timespec t; s_clock_gettime(clock, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static void s_random_buf(void *to, size_t n) { for (size_t i = 0; i < n; i += 256) if (getentropy((char *)to + i, n - i < 256 ? n - i : 256)) die("no random numbers"); }
static uint32_t s_random(void) { uint32_t v; s_random_buf(&v, 4); return v; }
static const char *s_progname(void) { return program_name; }
static void s_assert(const char *function, const char *file, int line, const char *what) { die("assertion failed: %s (%s, %s:%d)", what, function ? function : "?", file, line); }
static void s_abort(void) { die("the program called abort()"); }
static void s_reason(uint32_t space, uint64_t code, const char *reason, uint64_t flags) { (void)flags; die("the program gave up: %s (%u, %llu)", reason ? reason : "?", space, (unsigned long long)code); }
static void s_payload(uint32_t space, uint64_t code, void *p, uint32_t n, const char *reason, uint64_t flags) { (void)p; (void)n; s_reason(space, code, reason, flags); }
static void s_stack(void) { die("the program's stack was overwritten"); }
/* C++ destructors of static objects, run at exit in reverse order: LLVM flushes its buffered output (outs()) in one */
static struct { void (*f)(void *); void *a; } *exits;
static size_t exit_count, exit_room;
static pthread_mutex_t exit_lock = PTHREAD_MUTEX_INITIALIZER;
static void run_exits(void) {
    for (;;) {
        pthread_mutex_lock(&exit_lock);
        if (!exit_count) { pthread_mutex_unlock(&exit_lock); return; }
        void (*f)(void *) = exits[--exit_count].f; void *a = exits[exit_count].a;
        pthread_mutex_unlock(&exit_lock);
        f(a);
    }
}
static int s_cxa_atexit(void (*f)(void *), void *a, void *d) {
    (void)d;
    pthread_mutex_lock(&exit_lock);
    if (!exits) atexit(run_exits);
    if (exit_count == exit_room) { exit_room = exit_room ? 2 * exit_room : 256; exits = realloc(exits, exit_room * sizeof *exits); }
    exits[exit_count].f = PLAIN(f); exits[exit_count++].a = a;
    pthread_mutex_unlock(&exit_lock);
    return 0;
}
static int s_atexit(void (*f)(void)) { return atexit(PLAIN(f)); }
static void s_qsort(void *b, size_t n, size_t s, int (*f)(const void *, const void *)) { qsort(b, n, s, PLAIN(f)); }
static void *s_bsearch(const void *k, const void *b, size_t n, size_t s, int (*f)(const void *, const void *)) { return bsearch(k, b, n, s, PLAIN(f)); }
static uint64_t zero(void) { return 0; }
static void log_message(void *image, void *log, uint8_t type, const char *format) { (void)image; (void)log; TRACE("log (%d): %s", type, format); }
static void *s_new(size_t n) { void *p = malloc(n ? n : 1); if (!p) die("out of memory"); return p; }
static void *s_new_typed(size_t n, uint64_t type) { (void)type; return s_new(n); }
static void *s_new_aligned(size_t n, size_t a) { void *p = type_aligned(a, n ? n : 1, 0); if (!p) die("out of memory"); return p; }
static void s_throw(void) { die("the program threw a C++ exception"); }
static void s_virtual(void) { die("the program called a pure virtual function"); }
static int guard_acquire(uint8_t *g) { if (__atomic_load_n(g, __ATOMIC_ACQUIRE)) return 0; mutex_lock(&once_lock); if (*g) { mutex_unlock(&once_lock); return 0; } return 1; }
static void guard_release(uint8_t *g) { __atomic_store_n(g, 1, __ATOMIC_RELEASE); mutex_unlock(&once_lock); }
static void guard_abort(uint8_t *g) { (void)g; mutex_unlock(&once_lock); }

/* Objective-C is only there for XprotectFramework, which there is none of here: its class is nil, and so is what comes of it. */
static void *s_same(void *object) { return object; }
static uint64_t s_send(void *object, const char *selector) {
    if (object) die("the program sends %s to an object, which isn't supported", selector ? selector : "a message");
    return 0;
}
static int s_raw_fcntl(int fd, int command, uint64_t arg) { return v_fcntl(fd, command, &arg); }

/* Asks the kernel for a signature, which the translation of a program needs. A shared cache does without. */
static int s_sandbox_ms(const char *policy, int call, void *argument) {
    (void)argument;
    fprintf(stderr, "machorun: the program asks %s in the kernel (%d), which isn't there\n", policy, call);
    errno = ENOSYS;
    return -1;
}

/* dyld's description of one file of the shared cache, which oahd-helper mapped as it is. Worked out from the call in 26B131,
 * from Apple's <mach-o/dyld_cache_format.h> and from the header of Apple's own translation, which has the UUID and the
 * addresses. The list in a file names the images of all files; only those in this one count. */
static int s_subcache_info(const uint8_t *cache, uint8_t *uuid, uint64_t *count, const uint8_t **images, uint64_t *unused,
                           uint64_t *read_only, uint64_t *read_only_size, uint64_t *read_write, uint64_t *read_write_size) {
    uint32_t mapping, mappings, list, listed;
    uint64_t start, size, room = *count, found = 0;
    if (memcmp(cache, "dyld_v1  x86_64", 15)) return 0;
    memcpy(&mapping, cache + 0x10, 4);
    memcpy(&mappings, cache + 0x14, 4);
    if (mapping < 0x1c8 || mapping > PAGE || !mappings) return 0;
    memcpy(&start, cache + mapping, 8);
    memcpy(&size, cache + mapping + 8, 8);
    memcpy(&list, cache + 0x1c0, 4);
    memcpy(&listed, cache + 0x1c4, 4);
    if (list > size || listed > (size - list) / 32) return 0;
    memcpy(uuid, cache + 0x58, 16);
    for (uint32_t i = 0; i < listed; i++) {
        uint64_t address;
        memcpy(&address, cache + list + 32ull * i, 8);
        if (address < start || address - start >= size) continue;
        if (found == room) { fprintf(stderr, "machorun: more than %llu images in a shared cache\n", (unsigned long long)room); return 0; }
        images[found++] = cache + (address - start);
    }
    *count = found;
    memcpy(read_only, cache + 0x1a0, 8);
    memcpy(read_only_size, cache + 0x1a8, 8);
    memcpy(read_write, cache + 0x1b0, 8);
    memcpy(read_write_size, cache + 0x1b8, 8);
    *unused = 0xbadbadbadbadbad0; /* oahd-helper stores it and never looks at it */
    fprintf(stderr, "machorun: %llu images, room for Rosetta at %#llx (%#llx) and %#llx (%#llx)\n", (unsigned long long)found, (unsigned long long)*read_only,
            (unsigned long long)*read_only_size, (unsigned long long)*read_write, (unsigned long long)*read_write_size);
    return found > 0;
}

static FILE *v_stdout, *v_stderr, *v_stdin;
static uint64_t v_guard = 0x5bd1e995a7c3f200, v_page = PAGE, v_anything[64];
static uint32_t v_task = 0x203;
static uint64_t v_page_mask = PAGE - 1;
static int v_page_shift = 14;

static const struct { const char *name; void *value; } table[] = {
#define S(name) {#name, (void *)name}
#define R(name, value) {name, (void *)(value)}
    R("printf", s_printf), R("fprintf", s_fprintf), R("snprintf", s_snprintf), R("sprintf", s_sprintf), R("asprintf", s_asprintf),
    R("dprintf", s_dprintf), R("__snprintf_chk", s_snprintf_chk), R("__sprintf_chk", s_sprintf_chk), R("vprintf", v_printf),
    R("vfprintf", v_fprintf), R("vsnprintf", v_snprintf), R("vsprintf", v_sprintf), R("vasprintf", v_asprintf), R("vdprintf", v_dprintf),
    R("__vsnprintf_chk", v_snprintf_chk), R("__vsprintf_chk", v_sprintf_chk),
    S(puts), S(putchar), S(fputs), S(fputc), S(fwrite), S(fflush), S(perror),
    R("__stdoutp", &v_stdout), R("__stderrp", &v_stderr), R("__stdinp", &v_stdin),
    R("open", s_open), R("open$NOCANCEL", s_open), S(close), R("close$NOCANCEL", close), S(read), R("read$NOCANCEL", read),
    S(write), R("write$NOCANCEL", write), S(pread), S(pwrite), S(readv), S(writev), S(lseek), S(ftruncate), S(fsync), S(unlink), S(rename),
    S(access), S(dup), S(dup2), S(getcwd), S(readlink), S(realpath), S(mkdir), S(rmdir), R("realpath$DARWIN_EXTSN", realpath),
    R("fcntl", s_fcntl), R("fcntl$NOCANCEL", s_fcntl), R("fstat", s_fstat), R("stat", s_stat), R("lstat", s_lstat),
    R("fstat$INODE64", s_fstat), R("stat$INODE64", s_stat),
    R("mmap", s_mmap), R("munmap", s_munmap), R("mprotect", s_mprotect), R("madvise", s_madvise), R("posix_madvise", s_madvise), R("msync", s_msync),
    S(malloc), S(calloc), S(realloc), S(free), S(posix_memalign), S(aligned_alloc), R("valloc", s_valloc), R("reallocf", s_reallocf),
    R("malloc_size", malloc_usable_size), R("malloc_type_malloc", type_malloc), R("malloc_type_calloc", type_calloc),
    R("malloc_type_realloc", type_realloc), R("malloc_type_aligned_alloc", type_aligned), R("malloc_type_posix_memalign", type_posix),
    R("malloc_type_valloc", type_valloc), R("malloc_set_zone_name", nothing), R("malloc_default_zone", zero),
    S(memcpy), S(memmove), S(memset), S(memcmp), S(bcmp), S(memchr), S(memmem), S(bzero), R("__bzero", bzero), S(bcopy), S(strlen), S(strnlen), S(strcmp),
    S(strncmp), S(strcasecmp), S(strncasecmp), S(strcpy), S(strncpy), S(strcat), S(strncat), S(strchr), S(strrchr), S(strstr), S(strdup), S(strndup), S(strspn), S(strcspn),
    S(strtok_r), S(strsep), S(strtol), S(strtoul), S(strtoll), S(strtoull), S(strtod), S(atoi), S(atol), S(abs), S(strerror), R("strerror_r", s_strerror_r),
    S(toupper), S(tolower), S(ffs), S(ffsl), S(ffsll),
    R("strlcpy", s_strlcpy), R("strlcat", s_strlcat), R("__memcpy_chk", memcpy_chk), R("__memmove_chk", memmove_chk), R("__memset_chk", memset_chk),
    R("__strlcpy_chk", strlcpy_chk), R("__strlcat_chk", strlcat_chk), R("__strcpy_chk", strcpy_chk), R("__strcat_chk", strcat_chk), R("__strncpy_chk", strncpy_chk),
    R("memset_pattern4", pattern4), R("memset_pattern8", pattern8), R("memset_pattern16", pattern16), R("memset_s", s_memset_s),
    R("__error", s_error), S(exit), S(_exit), R("abort", s_abort), R("__assert_rtn", s_assert), R("abort_with_reason", s_reason), R("abort_with_payload", s_payload),
    R("__stack_chk_fail", s_stack), R("__stack_chk_guard", &v_guard), R("__chkstk_darwin", s_chkstk), R("atexit", s_atexit), R("__cxa_atexit", s_cxa_atexit),
    S(getenv), S(setenv), S(unsetenv), S(getpid), S(getppid), S(getuid), S(geteuid), S(getgid), S(getegid), R("issetugid", nothing), R("getprogname", s_progname), R("setprogname", nothing),
    R("getpagesize", s_getpagesize), R("sysconf", s_sysconf), R("sysctlbyname", s_sysctlbyname), R("mach_absolute_time", s_absolute), R("mach_continuous_time", s_absolute),
    R("mach_approximate_time", s_absolute), R("mach_timebase_info", s_timebase), R("clock_gettime", s_clock_gettime), R("clock_gettime_nsec_np", s_clock_nsec), S(gettimeofday), S(time), S(usleep), S(nanosleep), S(sleep),
    S(sched_yield), S(signal), S(raise), R("arc4random", s_random), R("arc4random_buf", s_random_buf), S(getentropy),
    R("sandbox_init", nothing), R("sandbox_init_with_parameters", nothing), R("sandbox_init_with_extensions", nothing), R("sandbox_free_error", nothing),
    R("setiopolicy_np", nothing), R("setpriority", nothing), R("proc_disable_cpumon", nothing), R("pthread_set_qos_class_self_np", nothing), R("qos_class_self", nothing),
    R("mach_task_self_", &v_task), R("vm_page_size", &v_page), R("vm_kernel_page_size", &v_page), R("vm_page_mask", &v_page_mask), R("vm_kernel_page_mask", &v_page_mask), R("vm_page_shift", &v_page_shift), R("vm_kernel_page_shift", &v_page_shift),
    R("os_log_create", zero), R("os_log_type_enabled", nothing), R("_os_log_impl", log_message), R("_os_log_error_impl", log_message), R("_os_log_fault_impl", log_message), R("_os_log_debug_impl", log_message),
    R("_os_log_default", v_anything), R("os_signpost_enabled", nothing), R("os_variant_has_internal_diagnostics", nothing), R("os_variant_allows_internal_security_policies", nothing),
    R("pthread_mutex_init", mutex_init), R("pthread_mutex_destroy", nothing), R("pthread_mutex_lock", mutex_lock), R("pthread_mutex_trylock", mutex_trylock), R("pthread_mutex_unlock", mutex_unlock),
    R("pthread_mutexattr_init", attr_init), R("pthread_mutexattr_settype", attr_settype), R("pthread_mutexattr_destroy", nothing),
    R("pthread_cond_init", cond_init), R("pthread_cond_destroy", nothing), R("pthread_cond_wait", cond_wait), R("pthread_cond_timedwait", cond_timedwait), R("pthread_cond_signal", cond_signal), R("pthread_cond_broadcast", cond_broadcast),
    R("pthread_once", s_pthread_once), R("pthread_create", s_pthread_create), S(pthread_join), S(pthread_detach), S(pthread_self), S(pthread_equal), R("pthread_main_np", s_main_np), R("pthread_setname_np", s_setname),
    R("pthread_attr_init", thread_attr_init), R("pthread_attr_setstacksize", thread_attr_stack), R("pthread_attr_destroy", nothing), R("pthread_attr_setdetachstate", nothing), R("pthread_attr_set_qos_class_np", nothing),
    R("pthread_key_create", s_key_create), R("pthread_setspecific", s_setspecific), R("pthread_getspecific", s_getspecific),
    R("os_unfair_lock_lock", lock_word), R("os_unfair_lock_lock_with_options", lock_word), R("os_unfair_lock_trylock", try_word), R("os_unfair_lock_unlock", unlock_word),
    R("dispatch_once", s_dispatch_once), R("dispatch_once_f", s_dispatch_once_f), R("dispatch_apply", s_dispatch_apply), R("dispatch_apply_f", s_dispatch_apply_f), R("dispatch_get_global_queue", zero), R("_dispatch_main_q", v_anything),
    R("_NSConcreteStackBlock", v_anything), R("_NSConcreteGlobalBlock", v_anything),
    R("qsort", s_qsort), R("bsearch", s_bsearch), S(floor), S(ceil), S(round), S(trunc), S(sqrt), S(log), S(log2), S(log10), S(exp), S(exp2), S(pow), S(fmod), S(ldexp), S(frexp), S(floorf), S(ceilf),
    R("_Znwm", s_new), R("_Znam", s_new), R("_ZnwmSt11align_val_t", s_new_aligned), R("_ZnamSt11align_val_t", s_new_aligned), R("_ZnwmRKSt9nothrow_t", malloc), R("_ZnamRKSt9nothrow_t", malloc),
    R("_ZdlPv", free), R("_ZdaPv", free), R("_ZdlPvm", free), R("_ZdaPvm", free), R("_ZdlPvSt11align_val_t", free), R("_ZdaPvSt11align_val_t", free), R("_ZdlPvmSt11align_val_t", free),
    R("_ZSt7nothrow", v_anything), R("_ZSt9terminatev", s_throw), R("__cxa_throw", s_throw), R("__cxa_rethrow", s_throw), R("__cxa_allocate_exception", malloc), R("__cxa_begin_catch", s_throw), R("__cxa_end_catch", s_throw), R("_Unwind_Resume", s_throw),
    R("__cxa_free_exception", free), R("__cxa_bad_cast", s_throw), R("__cxa_pure_virtual", s_virtual), R("__gxx_personality_v0", s_throw), R("__cxa_guard_acquire", guard_acquire), R("__cxa_guard_release", guard_release), R("__cxa_guard_abort", guard_abort),
    R("_ZTVN10__cxxabiv117__class_type_infoE", v_anything), R("_ZTVN10__cxxabiv120__si_class_type_infoE", v_anything), R("_ZTVN10__cxxabiv121__vmi_class_type_infoE", v_anything),
    R("ccsha1_di", s_sha1), R("ccsha256_di", s_sha256), R("ccdigest_init", digest_init), R("ccdigest_update", digest_update), R("CC_SHA256", s_cc_sha256),
    R("_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6appendEPKcm", string_append),
    R("_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE9push_backEc", string_push),
    R("_ZNSt3__112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE9__grow_byEmmmmmm", string_grow),
    R("_ZnwmSt19__type_descriptor_t", s_new_typed), R("_ZnamSt19__type_descriptor_t", s_new_typed), R("_ZdlPvSt19__type_descriptor_t", free), R("_ZdaPvSt19__type_descriptor_t", free),
    R("_ZdlPvmSt19__type_descriptor_t", free), R("_ZdaPvmSt19__type_descriptor_t", free),
    R("_Block_object_assign", block_assign), R("_Block_object_dispose", nothing), R("dispatch_queue_create", s_queue_create), R("dispatch_sync", s_dispatch_sync), R("dispatch_release", nothing),
    R("mach_vm_allocate", s_vm_allocate), R("mach_vm_deallocate", s_vm_deallocate), R("mach_vm_remap", s_vm_remap), R("vm_allocate", s_vm_allocate), R("vm_deallocate", s_vm_deallocate),
    R("__fcntl", s_raw_fcntl), R("__sandbox_ms", s_sandbox_ms), R("dyld_shared_subcache_get_info4Rosetta", s_subcache_info),
    R("OBJC_CLASS_$_NSData", v_anything), R("objc_alloc", s_same), R("objc_opt_class", s_same), R("objc_autoreleasePoolPush", zero), R("objc_autoreleasePoolPop", nothing), R("objc_msgSend", s_send),
    R("objc_retain", s_same), R("objc_release", nothing), R("objc_autorelease", s_same),
    R("_ZNSt3__15mutex4lockEv", mutex_lock), R("_ZNSt3__15mutex6unlockEv", mutex_unlock), R("_ZNSt3__15mutex8try_lockEv", mutex_trylock), R("_ZNSt3__15mutexD1Ev", nothing),
    R("_ZNSt3__122__libcpp_verbose_abortEPKcz", s_throw), R("dyld_stub_binder", s_throw),
};

void *darwin_symbol(const char *name) {
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        if (!strcmp(table[i].name, name)) return table[i].value;
    return darwin_more_symbol(name);
}

/* macOS shows every program a read-only page about the processor. The optional features stay off, as Cortex-A76 has few. */
static void common_page(void) {
    uint8_t *page = mmap((void *)0xfffffc000, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (page != (uint8_t *)0xfffffc000) { TRACE("no common page"); return; }
    uint64_t memory = (uint64_t)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE);
    memcpy(page, "commpage 64-bit", 15);
    page[0x1e] = 3;                                                /* version */
    page[0x22] = page[0x34] = page[0x35] = page[0x36] = sysconf(_SC_NPROCESSORS_ONLN);
    page[0x24] = page[0x25] = page[0x37] = 14;                     /* page shifts */
    page[0x26] = 64;                                               /* cache line */
    memcpy(page + 0x38, &memory, 8);
    mprotect(page, PAGE, PROT_READ);
}

void darwin_start(const char *program) {
    const char *slash = strrchr(program, '/');
    program_name = slash ? slash + 1 : program;
    tracing = getenv("MACHORUN_TRACE") != NULL;
    const char *threads = getenv("MACHORUN_THREADS");
    most_threads = threads && atoi(threads) > 0 ? atoi(threads) : sysconf(_SC_NPROCESSORS_ONLN);
    mallopt(M_ARENA_MAX, 4); /* less memory lost between the threads */
    mallopt(M_MMAP_THRESHOLD, 1 << 20);
    mallopt(M_TRIM_THRESHOLD, 1 << 20);
    common_page();
    v_stdout = stdout;
    v_stderr = stderr;
    v_stdin = stdin;
}
