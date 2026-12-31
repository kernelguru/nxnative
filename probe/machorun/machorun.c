/* machorun: run a small macOS arm64 command-line program on aarch64 Linux, also under qemu-user.
 *
 * Made for one job: Rosetta's oahd-helper, which reads Intel code from one file descriptor and writes ARM code to
 * another. It maps the Mach-O files, applies their chained fixups and binds the imports to the functions in darwin.c.
 * There is no macOS kernel and no dyld here. A missing import is reported by name, not guessed.
 *
 *   machorun [--lib INSTALL_NAME=FILE ...] [--imports] PROGRAM [ARGUMENTS ...]
 *
 * Formats: Apple's <mach-o/loader.h>, <mach-o/fixup-chains.h> and <mach-o/nlist.h>. */
#define _GNU_SOURCE
#include "machorun.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAGE 0x4000ull
struct segment { char name[17]; uint64_t vmaddr, vmsize, fileoff, filesize; uint32_t prot; };
struct image {
    const char *path, *name;            /* file, install name */
    const uint8_t *file; size_t size;   /* the arm64 part */
    struct segment seg[32]; int segs;
    const char *needs[64]; int need_count;
    uint64_t base, slide, entry;
    uint32_t fix_off, fix_size, trie_off, trie_size;
    uint64_t init_ptrs, init_ptr_count, init_offs, init_off_count;
    int arm64e, tlv, old_binds;
};
static struct image images[16];
static int image_count, list_only, missing;

void die(const char *format, ...) {
    va_list list;
    va_start(list, format);
    fputs("machorun: ", stderr);
    vfprintf(stderr, format, list);
    fputc('\n', stderr);
    va_end(list);
    _exit(70);
}

static const uint8_t *at(const struct image *m, uint64_t offset, uint64_t length) {
    if (offset > m->size || length > m->size - offset) die("%s is cut short", m->path);
    return m->file + offset;
}
static uint32_t u32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t u64(const void *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static void open_image(struct image *m) {
    int fd = open(m->path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) die("%s: %s", m->path, strerror(errno));
    m->size = st.st_size;
    m->file = mmap(NULL, m->size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m->file == MAP_FAILED) die("%s: %s", m->path, strerror(errno));
    close(fd);
    if (__builtin_bswap32(u32(at(m, 0, 8))) == 0xcafebabe) {
        uint32_t n = __builtin_bswap32(u32(m->file + 4)), i;
        for (i = 0; i < n; i++) {
            const uint8_t *arch = at(m, 8 + 20 * i, 20);
            if (__builtin_bswap32(u32(arch)) == 0x0100000c) {
                uint32_t offset = __builtin_bswap32(u32(arch + 8)), size = __builtin_bswap32(u32(arch + 12));
                m->file = at(m, offset, size);
                m->size = size;
                break;
            }
        }
        if (i == n) die("%s has no arm64 code", m->path);
    }
    const uint8_t *head = at(m, 0, 32);
    if (u32(head) != 0xfeedfacf || u32(head + 4) != 0x0100000c) die("%s isn't an arm64 Mach-O file", m->path);
    m->arm64e = (u32(head + 8) & 0xffffff) == 2;
    uint64_t where = 32, end = 32 + u32(head + 20);
    for (uint32_t i = 0; i < u32(head + 16); i++) {
        const uint8_t *c = at(m, where, 8);
        uint32_t command = u32(c), size = u32(c + 4);
        if (size < 8 || where + size > end) die("%s: bad load command", m->path);
        at(m, where, size);
        switch (command) {
        case 0x19: { /* LC_SEGMENT_64 */
            struct segment *s = &m->seg[m->segs++];
            if (m->segs == 32) die("%s has too many segments", m->path);
            memcpy(s->name, c + 8, 16);
            s->vmaddr = u64(c + 24); s->vmsize = u64(c + 32); s->fileoff = u64(c + 40); s->filesize = u64(c + 48);
            s->prot = u32(c + 60);
            for (uint32_t k = 0; k < u32(c + 64); k++) {
                const uint8_t *x = c + 72 + 80 * k;
                uint32_t type = u32(x + 64) & 0xff;
                if (type == 0x09) { m->init_ptrs = u64(x + 32); m->init_ptr_count = u64(x + 40) / 8; }
                if (type == 0x16) { m->init_offs = u64(x + 32); m->init_off_count = u64(x + 40) / 4; }
                if (type == 0x13) m->tlv = 1;
            }
            break;
        }
        case 0x0c: case 0x80000018: case 0x8000001f: case 0x80000023: /* the kinds of LC_LOAD_DYLIB */
            if (m->need_count == 64) die("%s needs too many libraries", m->path);
            m->needs[m->need_count++] = (const char *)c + u32(c + 8);
            break;
        case 0x0d: if (!m->name) m->name = (const char *)c + u32(c + 8); break;   /* LC_ID_DYLIB */
        case 0x80000028: m->entry = u64(c + 8); break;                           /* LC_MAIN */
        case 0x80000033: m->trie_off = u32(c + 8); m->trie_size = u32(c + 12); break;
        case 0x80000034: m->fix_off = u32(c + 8); m->fix_size = u32(c + 12); break;
        case 0x22: case 0x80000022:                                             /* LC_DYLD_INFO */
            m->old_binds = 1;
            m->trie_off = u32(c + 40); m->trie_size = u32(c + 44);
            break;
        }
        where += size;
    }
}

static struct segment *segment(struct image *m, const char *name) {
    for (int i = 0; i < m->segs; i++) if (!strcmp(m->seg[i].name, name)) return &m->seg[i];
    return NULL;
}

/* Everything is copied into one writable block first; protect() sets the final rights. */
static void map_image(struct image *m) {
    struct segment *text = segment(m, "__TEXT");
    if (!text) die("%s has no __TEXT", m->path);
    uint64_t low = text->vmaddr, high = 0;
    for (int i = 0; i < m->segs; i++) {
        struct segment *s = &m->seg[i];
        if (!strcmp(s->name, "__PAGEZERO")) continue;
        if (s->vmaddr < low || s->filesize > s->vmsize) die("%s: unexpected segment %s", m->path, s->name);
        if (s->vmaddr + s->vmsize > high) high = s->vmaddr + s->vmsize;
    }
    uint64_t span = (high - low + PAGE - 1) & ~(PAGE - 1);
    uint8_t *room = mmap(NULL, span + PAGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (room == MAP_FAILED) die("no memory for %s", m->path);
    m->base = ((uint64_t)room + PAGE - 1) & ~(PAGE - 1);
    m->slide = m->base - low;
    if (mprotect((void *)m->base, span, PROT_READ | PROT_WRITE)) die("no memory for %s", m->path);
    for (int i = 0; i < m->segs; i++) {
        struct segment *s = &m->seg[i];
        if (strcmp(s->name, "__PAGEZERO") && s->filesize)
            memcpy((void *)(s->vmaddr + m->slide), at(m, s->fileoff, s->filesize), s->filesize);
    }
}

static void protect(struct image *m) {
    for (int i = 0; i < m->segs; i++) {
        struct segment *s = &m->seg[i];
        if (!strcmp(s->name, "__PAGEZERO") || !s->vmsize) continue;
        int prot = (s->prot & 1 ? PROT_READ : 0) | (s->prot & 2 ? PROT_WRITE : 0) | (s->prot & 4 ? PROT_EXEC : 0);
        void *start = (void *)(s->vmaddr + m->slide);
        if (s->prot & 4) __builtin___clear_cache(start, (char *)start + s->vmsize);
        if (mprotect(start, (s->vmsize + PAGE - 1) & ~(PAGE - 1), prot)) die("%s: can't protect %s", m->path, s->name);
    }
}

static uint64_t uleb(const uint8_t **p, const uint8_t *end) {
    uint64_t value = 0;
    for (int shift = 0; *p < end && shift < 64; shift += 7) {
        uint8_t byte = *(*p)++;
        value |= (uint64_t)(byte & 0x7f) << shift;
        if (!(byte & 0x80)) return value;
    }
    die("bad number in an export table");
    return 0;
}

static uint64_t exported(struct image *m, const char *symbol) {
    if (!m->trie_size) return 0;
    const uint8_t *start = at(m, m->trie_off, m->trie_size), *end = start + m->trie_size, *node = start;
    for (int depth = 0; depth < 4096; depth++) {
        const uint8_t *p = node;
        uint64_t size = uleb(&p, end);
        const uint8_t *children = p + size;
        if (children >= end) return 0;
        if (!*symbol) {
            if (!size) return 0;
            uint64_t flags = uleb(&p, end);
            if (flags & 0x18) die("%s: %s is re-exported or has a resolver", m->path, symbol);
            return m->base + uleb(&p, end);
        }
        p = children + 1;
        const uint8_t *next = NULL;
        for (int n = *children; n; n--) {
            const char *edge = (const char *)p;
            size_t length = strnlen(edge, end - p);
            p += length + 1;
            if (p >= end) return 0;
            uint64_t offset = uleb(&p, end);
            if (!strncmp(symbol, edge, length)) {
                if (offset >= m->trie_size) return 0;
                symbol += length;
                next = start + offset;
                break;
            }
        }
        if (!next) return 0;
        node = next;
    }
    return 0;
}


static uint64_t resolve(struct image *m, const char *symbol, int ordinal, int weak) {
    const char *library = ordinal > 0 && ordinal <= m->need_count ? m->needs[ordinal - 1] : "?";
    uint64_t found = 0;
    for (int i = 0; i < image_count && !found; i++)
        if (&images[i] != m || ordinal <= 0) {
            if (ordinal > 0 && images[i].name && strcmp(images[i].name, library)) continue;
            found = exported(&images[i], symbol);
        }
    if (!found && *symbol == '_') found = (uint64_t)darwin_symbol(symbol + 1);
    if (list_only) printf("%-8s %-60s %s\n", found ? "ok" : weak ? "weak" : "MISSING", symbol, library);
    if (!found && !weak) {
        missing++;
        if (!list_only) fprintf(stderr, "machorun: missing %s (%s)\n", symbol, library);
    }
    return found;
}

/* arm64e signs pointers. The keys belong to this process, so the loader can sign with plain instructions. */
static uint64_t sign(uint64_t pointer, uint64_t place, int key, int diversify, uint32_t extra) {
    if (!pointer) return 0;
    uint64_t modifier = extra;
    if (diversify) modifier = (place & 0xffffffffffffull) | (uint64_t)extra << 48;
    register uint64_t x0 asm("x0") = pointer;
    register uint64_t x1 asm("x1") = modifier;
    switch (key) {
    case 0: asm volatile(".arch armv8.3-a\npacia x0, x1" : "+r"(x0) : "r"(x1)); break;
    case 1: asm volatile(".arch armv8.3-a\npacib x0, x1" : "+r"(x0) : "r"(x1)); break;
    case 2: asm volatile(".arch armv8.3-a\npacda x0, x1" : "+r"(x0) : "r"(x1)); break;
    default: asm volatile(".arch armv8.3-a\npacdb x0, x1" : "+r"(x0) : "r"(x1)); break;
    }
    return x0;
}

static void fix(struct image *m) {
    if (!m->fix_size) {
        if (m->old_binds) die("%s uses the older kind of bindings (LC_DYLD_INFO)", m->path);
        return;
    }
    const uint8_t *f = at(m, m->fix_off, m->fix_size), *end = f + m->fix_size;
    uint32_t starts = u32(f + 4), imports = u32(f + 8), names = u32(f + 12), count = u32(f + 16), format = u32(f + 20);
    static const int sizes[] = {0, 4, 8, 16};
    if (u32(f) || u32(f + 24) || format < 1 || format > 3 || (uint64_t)imports + (uint64_t)count * sizes[format] > m->fix_size)
        die("%s: unknown fixup format", m->path);
    uint64_t *bound = calloc(count + 1, 8);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = f + imports + i * sizes[format];
        int ordinal, weak;
        uint32_t name;
        int64_t addend = 0;
        if (format == 3) {
            uint64_t v = u64(p);
            ordinal = (int16_t)v; weak = v >> 16 & 1; name = v >> 32; addend = u64(p + 8);
        } else {
            uint32_t v = u32(p);
            ordinal = (int8_t)v; weak = v >> 8 & 1; name = v >> 9;
            if (format == 2) addend = (int32_t)u32(p + 4);
        }
        const char *symbol = (const char *)f + names + name;
        if ((const uint8_t *)symbol >= end || !memchr(symbol, 0, end - (const uint8_t *)symbol)) die("%s: bad import", m->path);
        bound[i] = resolve(m, symbol, ordinal, weak);
        if (bound[i]) bound[i] += addend;
    }
    if (list_only || missing) { free(bound); return; }

    const uint8_t *table = f + starts;
    for (uint32_t s = 0; s < u32(table); s++) {
        uint32_t where = u32(table + 4 + 4 * s);
        if (!where) continue;
        const uint8_t *info = table + where;
        if (info + 24 > end) die("%s: bad fixup table", m->path);
        uint32_t page_size = info[4] | info[5] << 8, kind = info[6] | info[7] << 8, pages = info[20] | info[21] << 8;
        uint64_t offset = u64(info + 8);
        int arm64e = kind == 1 || kind == 9 || kind == 12;
        if (!arm64e && kind != 2 && kind != 6) die("%s: pointer format %u isn't supported", m->path, kind);
        for (uint32_t page = 0; page < pages; page++) {
            uint32_t first = info[22 + 2 * page] | info[23 + 2 * page] << 8;
            if (first == 0xffff) continue;
            if (first & 0x8000) die("%s: several chains in a page", m->path);
            uint64_t place = m->base + offset + (uint64_t)page * page_size + first;
            for (;;) {
                uint64_t v = u64((void *)place), result;
                uint32_t next, step;
                if (arm64e) {
                    int bind = v >> 62 & 1, authenticated = v >> 63;
                    next = v >> 51 & 0x7ff;
                    step = 8;
                    if (bind) {
                        uint32_t ordinal = kind == 12 ? v & 0xffffff : v & 0xffff;
                        if (ordinal >= count) die("%s: bad import number", m->path);
                        result = bound[ordinal];
                        if (!authenticated && result) result += (int64_t)(v << 13) >> 45; /* 19 bits from bit 32 */
                    } else if (authenticated) {
                        result = m->base + (v & 0xffffffff);
                    } else {
                        result = v & 0x7ffffffffffull;
                        result = (kind == 1 ? result + m->slide : result + m->base) | (v >> 43 & 0xff) << 56;
                    }
                    if (authenticated) result = sign(result, place, v >> 49 & 3, v >> 48 & 1, v >> 32 & 0xffff);
                } else {
                    next = v >> 51 & 0xfff;
                    step = 4;
                    if (v >> 63) {
                        uint32_t ordinal = v & 0xffffff;
                        if (ordinal >= count) die("%s: bad import number", m->path);
                        result = bound[ordinal] ? bound[ordinal] + (v >> 24 & 0xff) : 0;
                    } else {
                        result = v & 0xfffffffffull;
                        result = (kind == 2 ? result + m->slide : result + m->base) | (v >> 36 & 0xff) << 56;
                    }
                }
                memcpy((void *)place, &result, 8);
                if (!next) break;
                place += (uint64_t)next * step;
            }
        }
    }
    free(bound);
}

static void initialize(struct image *m, int argc, char **argv, char **envp, char **apple) {
    typedef void (*function)(int, char **, char **, char **);
    for (uint64_t i = 0; i < m->init_off_count; i++)
        ((function)(m->base + u32((void *)(m->init_offs + m->slide + 4 * i))))(argc, argv, envp, apple);
    for (uint64_t i = 0; i < m->init_ptr_count; i++) {
        uint64_t pointer = u64((void *)(m->init_ptrs + m->slide + 8 * i));
        ((function)(pointer & 0xffffffffffffull))(argc, argv, envp, apple); /* without its signature, if it has one */
    }
}

int main(int argc, char **argv, char **envp) {
    int i = 1;
    for (; i < argc && !strncmp(argv[i], "--", 2); i++) {
        if (!strcmp(argv[i], "--imports")) { list_only = 1; continue; }
        if (!strcmp(argv[i], "--lib") && i + 1 < argc && strchr(argv[i + 1], '=') && image_count < 15) {
            char *pair = strdup(argv[++i]), *equal = strchr(pair, '=');
            *equal = 0;
            images[image_count].name = pair;
            images[image_count++].path = equal + 1;
            continue;
        }
        die("unknown option %s", argv[i]);
    }
    if (i >= argc) die("usage: machorun [--lib INSTALL_NAME=FILE ...] [--imports] PROGRAM [ARGUMENTS ...]");
    struct image *program = &images[image_count++];
    program->path = argv[i];
    for (int k = 0; k < image_count; k++) { open_image(&images[k]); map_image(&images[k]); }
    for (int k = 0; k < image_count; k++) {
        if (list_only) printf("%s: %s\n", images[k].path, images[k].arm64e ? "arm64e" : "arm64");
        if (images[k].tlv) {
            if (!list_only) die("%s has thread-local variables, which aren't supported", images[k].path);
            puts("MISSING  thread-local variables");
            missing++;
        }
        fix(&images[k]);
    }
    if (list_only) { printf("%d missing\n", missing); return missing ? 3 : 0; }
    if (missing) die("%d functions are missing", missing);
    for (int k = 0; k < image_count; k++) protect(&images[k]);
    if (!program->entry) die("%s has no main function", program->path);
    darwin_start(argv[i]);
    static char *apple[] = {"executable_path=program", NULL};
    for (int k = 0; k < image_count; k++) initialize(&images[k], argc - i, argv + i, envp, apple);
    int (*entry)(int, char **, char **, char **) = (void *)(program->base + program->entry);
    exit(entry(argc - i, argv + i, envp, apple));
}
