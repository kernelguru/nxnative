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
#include <sys/resource.h>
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
    uint32_t rebase_off, rebase_size, bind_off, bind_size, lazy_off, lazy_size;   /* LC_DYLD_INFO */
    uint64_t init_ptrs, init_ptr_count, init_offs, init_off_count;
    int arm64e, tlv, old_binds;
    uint64_t tlv_vars, tlv_vars_size, tlv_start, tlv_end;   /* __thread_vars, and the template of __thread_data / __thread_bss */
    struct { uint64_t addr, size; } tlv_data[4]; int tlv_data_count;
    uint64_t eh_frame, eh_frame_size, unwind_info, unwind_info_size, header;
    char *real;                                            /* the file's absolute path, for dladdr() */
    int fd; uint64_t slice;                                /* the open file, and where its arm64 part starts in it */
};
#define MOST_IMAGES 64
static struct image images[MOST_IMAGES];
static int image_count, list_only, missing, image_count_at_start;
#define TRACE_LOAD(p) do { if (getenv("MACHORUN_TRACE")) fprintf(stderr, "machorun: loaded %s\n", p); } while (0)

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
    m->real = realpath(m->path, NULL);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) die("%s: %s", m->path, strerror(errno));
    m->size = st.st_size;
    m->file = mmap(NULL, m->size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m->file == MAP_FAILED) die("%s: %s", m->path, strerror(errno));
    const uint8_t *whole = m->file;
    m->fd = fd;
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
    m->slice = m->file - whole;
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
                uint64_t addr = u64(x + 32), size = u64(x + 40);
                if (type == 0x13) { m->tlv = 1; m->tlv_vars = addr; m->tlv_vars_size = size; }
                if (type == 0x11 || type == 0x12) {
                    if (!m->tlv_start || addr < m->tlv_start) m->tlv_start = addr;
                    if (addr + size > m->tlv_end) m->tlv_end = addr + size;
                    if (type == 0x11 && m->tlv_data_count < 4) { m->tlv_data[m->tlv_data_count].addr = addr; m->tlv_data[m->tlv_data_count++].size = size; }
                }
                if (!strncmp((const char *)x, "__eh_frame", 16)) { m->eh_frame = addr; m->eh_frame_size = size; }
                if (!strncmp((const char *)x, "__unwind_info", 16)) { m->unwind_info = addr; m->unwind_info_size = size; }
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
            m->rebase_off = u32(c + 8); m->rebase_size = u32(c + 12); m->bind_off = u32(c + 16); m->bind_size = u32(c + 20);
            m->lazy_off = u32(c + 32); m->lazy_size = u32(c + 36);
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
    m->header = text->vmaddr + m->slide;
    /* Each segment is mapped from the file (copy on write), so pages nobody touches are read only when needed and shared
     * between processes: Apple's GPU libraries are up to 190 MB each. Mach-O segments start at 16 KB in the file. */
    uint64_t host = sysconf(_SC_PAGESIZE);
    for (int i = 0; i < m->segs; i++) {
        struct segment *s = &m->seg[i];
        if (!strcmp(s->name, "__PAGEZERO") || !s->vmsize) continue;
        uint64_t at_ = s->vmaddr + m->slide, mapped = 0;
        if (s->filesize && (m->slice + s->fileoff) % host == 0 && at_ % host == 0) {
            mapped = (s->filesize + host - 1) & ~(host - 1);
            if (mmap((void *)at_, mapped, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, m->fd, m->slice + s->fileoff) == MAP_FAILED) die("can't map %s of %s", s->name, m->path);
            if (mapped > s->filesize) memset((void *)(at_ + s->filesize), 0, mapped - s->filesize);
        }
        uint64_t size = (s->vmsize + PAGE - 1) & ~(PAGE - 1);
        if (size > mapped && mprotect((void *)(at_ + mapped), size - mapped, PROT_READ | PROT_WRITE)) die("no memory for %s", m->path);
        if (s->filesize && !mapped) memcpy((void *)at_, at(m, s->fileoff, s->filesize), s->filesize);
    }
    (void)span;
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
    if (!found) found = (uint64_t)darwin_symbol(*symbol == '_' ? symbol + 1 : symbol);   /* dyld_stub_binder has no underscore; lazy pointers are bound at once, so it is never called */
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

static int64_t sleb(const uint8_t **p, const uint8_t *end) {
    int64_t value = 0; int shift = 0; uint8_t byte;
    do { if (*p >= end) die("bad number in bindings"); byte = *(*p)++; value |= (int64_t)(byte & 0x7f) << shift; shift += 7; } while (byte & 0x80);
    if (shift < 64 && (byte & 0x40)) value |= -((int64_t)1 << shift);
    return value;
}

/* The older format: rebase and bind opcodes (<mach-o/loader.h>, REBASE_OPCODE_* and BIND_OPCODE_*) */
static uint64_t old_place(struct image *m, int segment, uint64_t offset) {
    if (segment >= m->segs) die("%s: bad segment in bindings", m->path);
    return m->seg[segment].vmaddr + m->slide + offset;
}
static void old_rebase(struct image *m) {
    const uint8_t *p = m->rebase_size ? at(m, m->rebase_off, m->rebase_size) : NULL, *end = p + m->rebase_size;
    int segment = 0; uint64_t offset = 0;
    while (p && p < end) {
        uint8_t op = *p & 0xf0, imm = *p & 0x0f; p++;
        uint64_t count, skip;
        switch (op) {
        case 0x00: return;
        case 0x10: break;
        case 0x20: segment = imm; offset = uleb(&p, end); break;
        case 0x30: offset += uleb(&p, end); break;
        case 0x40: offset += imm * 8; break;
        case 0x50: case 0x60: case 0x70: case 0x80:
            count = op == 0x50 ? imm : op == 0x70 ? 1 : uleb(&p, end);
            skip = op == 0x70 ? uleb(&p, end) : op == 0x80 ? uleb(&p, end) : 0;
            for (uint64_t i = 0; i < count; i++) {
                uint64_t *q = (uint64_t *)old_place(m, segment, offset);
                *q += m->slide;
                offset += 8 + skip;
            }
            break;
        default: die("%s: rebase opcode %#x", m->path, op);
        }
    }
}
static void old_bind(struct image *m, uint32_t off, uint32_t size, int lazy) {
    const uint8_t *p = size ? at(m, off, size) : NULL, *end = p + size;
    int segment = 0, ordinal = 0, weak = 0; uint64_t offset = 0; int64_t addend = 0; const char *symbol = NULL;
    while (p && p < end) {
        uint8_t op = *p & 0xf0, imm = *p & 0x0f; p++;
        uint64_t count = 1, skip = 0;
        switch (op) {
        case 0x00: if (lazy) continue; return;
        case 0x10: ordinal = imm; break;
        case 0x20: ordinal = uleb(&p, end); break;
        case 0x30: ordinal = imm ? (int8_t)(0xf0 | imm) : 0; break;
        case 0x40: symbol = (const char *)p; weak = imm & 1; p += strnlen(symbol, end - p) + 1; break;
        case 0x50: break;
        case 0x60: addend = sleb(&p, end); break;
        case 0x70: segment = imm; offset = uleb(&p, end); break;
        case 0x80: offset += uleb(&p, end); break;
        case 0x90: case 0xa0: case 0xb0: case 0xc0:
            if (op == 0xc0) { count = uleb(&p, end); skip = uleb(&p, end); }
            for (uint64_t i = 0; i < count; i++) {
                uint64_t v = resolve(m, symbol, ordinal, weak);
                if (!list_only && !missing) { uint64_t *q = (uint64_t *)old_place(m, segment, offset); *q = v ? v + addend : 0; }
                offset += 8 + skip;
            }
            if (op == 0xa0) offset += uleb(&p, end);
            if (op == 0xb0) offset += imm * 8;
            break;
        default: die("%s: bind opcode %#x", m->path, op);
        }
    }
}

static void fix(struct image *m) {
    if (!m->fix_size) {
        if (m->old_binds) {
            if (!list_only) old_rebase(m);
            old_bind(m, m->bind_off, m->bind_size, 0);
            old_bind(m, m->lazy_off, m->lazy_size, 1);
        }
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


/* --- thread-local variables ------------------------------------------------------------------------------------------
 * dyld's way: each descriptor in __thread_vars is {thunk, key, offset}; the thunk returns this thread's address of the
 * variable in x0 and keeps every other register. Here the key is the image's number and each thread gets its own copy
 * of the image's template on first use. */
uint64_t machorun_tlv_get(uint64_t *descriptor);
uint64_t machorun_tlv_get(uint64_t *descriptor) {
    static __thread uint8_t *blocks[MOST_IMAGES];
    uint64_t k = descriptor[1];
    if (k >= (uint64_t)image_count) die("bad thread-local descriptor");
    if (!blocks[k]) {
        struct image *m = &images[k];
        uint8_t *b = calloc(1, m->tlv_end - m->tlv_start + 16);
        if (!b) die("no memory for thread-local variables");
        for (int i = 0; i < m->tlv_data_count; i++)
            memcpy(b + (m->tlv_data[i].addr - m->tlv_start), (void *)(m->tlv_data[i].addr + m->slide), m->tlv_data[i].size);
        blocks[k] = b;
    }
    return (uint64_t)blocks[k] + descriptor[2];
}
void machorun_tlv_thunk(void);
asm(".text\n.global machorun_tlv_thunk\n.type machorun_tlv_thunk, %function\nmachorun_tlv_thunk:\n"
    " stp x29, x30, [sp, #-16]!\n mov x29, sp\n"
    " stp x1, x2, [sp, #-16]!\n stp x3, x4, [sp, #-16]!\n stp x5, x6, [sp, #-16]!\n stp x7, x8, [sp, #-16]!\n"
    " stp x9, x10, [sp, #-16]!\n stp x11, x12, [sp, #-16]!\n stp x13, x14, [sp, #-16]!\n stp x15, x16, [sp, #-16]!\n stp x17, x18, [sp, #-16]!\n"
    " stp q0, q1, [sp, #-32]!\n stp q2, q3, [sp, #-32]!\n stp q4, q5, [sp, #-32]!\n stp q6, q7, [sp, #-32]!\n"
    " stp q16, q17, [sp, #-32]!\n stp q18, q19, [sp, #-32]!\n stp q20, q21, [sp, #-32]!\n stp q22, q23, [sp, #-32]!\n"
    " stp q24, q25, [sp, #-32]!\n stp q26, q27, [sp, #-32]!\n stp q28, q29, [sp, #-32]!\n stp q30, q31, [sp, #-32]!\n"
    " mrs x9, nzcv\n str x9, [sp, #-16]!\n"
    " bl machorun_tlv_get\n"
    " ldr x9, [sp], #16\n msr nzcv, x9\n"
    " ldp q30, q31, [sp], #32\n ldp q28, q29, [sp], #32\n ldp q26, q27, [sp], #32\n ldp q24, q25, [sp], #32\n"
    " ldp q22, q23, [sp], #32\n ldp q20, q21, [sp], #32\n ldp q18, q19, [sp], #32\n ldp q16, q17, [sp], #32\n"
    " ldp q6, q7, [sp], #32\n ldp q4, q5, [sp], #32\n ldp q2, q3, [sp], #32\n ldp q0, q1, [sp], #32\n"
    " ldp x17, x18, [sp], #16\n ldp x15, x16, [sp], #16\n ldp x13, x14, [sp], #16\n ldp x11, x12, [sp], #16\n ldp x9, x10, [sp], #16\n"
    " ldp x7, x8, [sp], #16\n ldp x5, x6, [sp], #16\n ldp x3, x4, [sp], #16\n ldp x1, x2, [sp], #16\n"
    " ldp x29, x30, [sp], #16\n ret\n");

static void thread_locals(struct image *m) {
    if (!m->tlv) return;
    uint64_t *d = (uint64_t *)(m->tlv_vars + m->slide);
    for (uint64_t i = 0; i < m->tlv_vars_size / 24; i++) {
        d[3 * i] = (uint64_t)machorun_tlv_thunk;
        d[3 * i + 1] = m - images;
    }
}

/* --- what dyld answers at run time ----------------------------------------------------------------------------------- */
static int saved_argc; static char **saved_argv, **saved_envp;
static char *lib_args[2 * MOST_IMAGES]; static int lib_arg_count;
static char dl_error[512];

static struct image *image_at(uint64_t address) {
    for (int i = 0; i < image_count; i++) {
        struct image *m = &images[i];
        for (int k = 0; k < m->segs; k++) {
            struct segment *s = &m->seg[k];
            if (strcmp(s->name, "__PAGEZERO") && address >= s->vmaddr + m->slide && address < s->vmaddr + m->slide + s->vmsize) return m;
        }
    }
    return NULL;
}

static const char *base_name(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }

static void initialize(struct image *m, int argc, char **argv, char **envp, char **apple);
static void protect(struct image *m);
static void fix(struct image *m);
static char *apple_env[] = {"executable_path=program", NULL};

/* The file of a library an image needs: @loader_path, @rpath (beside it, then ../lib) and absolute paths that exist */
static char *find_library(struct image *by, const char *name) {
    char dir[4096], try_[4096];
    snprintf(dir, sizeof dir, "%s", by && by->real ? by->real : ".");
    char *slash = strrchr(dir, '/'); if (slash) *slash = 0;
    const char *rest = !strncmp(name, "@loader_path/", 13) ? name + 13 : !strncmp(name, "@rpath/", 7) ? name + 7 : !strncmp(name, "@executable_path/", 17) ? name + 17 : NULL;
    if (!rest) return access(name, R_OK) ? NULL : strdup(name);
    snprintf(try_, sizeof try_, "%s/%s", dir, rest); if (!access(try_, R_OK)) return strdup(try_);
    snprintf(try_, sizeof try_, "%s/../lib/%s", dir, rest); if (!access(try_, R_OK)) return strdup(try_);
    return NULL;
}

static struct image *loaded(const char *path) {
    char *real = realpath(path, NULL);
    for (int i = 0; i < image_count; i++) {
        struct image *m = &images[i];
        if ((m->name && !strcmp(m->name, path)) || (real && m->real && !strcmp(m->real, real)) || !strcmp(m->path, path)) { free(real); return m; }
    }
    for (int i = 0; i < image_count; i++)   /* a library given with --lib by its install name, asked for by another path */
        if (images[i].name && !strcmp(base_name(images[i].name), base_name(path)) && strncmp(path, "/usr/lib/", 9) && strncmp(path, "/System/", 8)) { free(real); return &images[i]; }
    free(real);
    return NULL;
}

void *machorun_dlopen(const char *path, int mode) {
    (void)mode;
    if (!path) return &images[image_count_at_start - 1];
    struct image *m = loaded(path);
    if (m) return m;
    if (getenv("MACHORUN_TRACE")) fprintf(stderr, "machorun: dlopen %s\n", path);
    if (access(path, R_OK)) { snprintf(dl_error, sizeof dl_error, "dlopen(%s): no such file", path); if (getenv("MACHORUN_TRACE")) fprintf(stderr, "machorun: %s\n", dl_error); return NULL; }
    if (image_count == MOST_IMAGES) { snprintf(dl_error, sizeof dl_error, "dlopen(%s): too many images", path); return NULL; }
    int first = image_count;
    m = &images[image_count++];
    m->path = strdup(path);
    open_image(m); map_image(m);
    /* the libraries it needs that aren't there yet and aren't macOS's own */
    for (int k = first; k < image_count; k++)
        for (int n = 0; n < images[k].need_count; n++) {
            const char *need = images[k].needs[n];
            if (!strncmp(need, "/usr/lib/", 9) || !strncmp(need, "/System/", 8) || loaded(need)) continue;
            char *file = find_library(&images[k], need);
            if (!file) { snprintf(dl_error, sizeof dl_error, "dlopen(%s): %s not found", path, need); continue; }
            struct image *d = &images[image_count++];
            d->path = file; d->name = need;
            open_image(d); map_image(d);
        }
    int before = missing;
    for (int k = first; k < image_count; k++) fix(&images[k]);
    if (missing != before) die("dlopen(%s): %d functions are missing", path, missing - before);
    for (int k = first; k < image_count; k++) { thread_locals(&images[k]); protect(&images[k]); }
    for (int k = first; k < image_count; k++) initialize(&images[k], saved_argc, saved_argv, saved_envp, apple_env);
    TRACE_LOAD(path);
    return m;
}

void *machorun_dlsym(void *handle, const char *name) {
    char symbol[1024];
    snprintf(symbol, sizeof symbol, "_%s", name);
    if (handle == (void *)-2 || handle == (void *)-1 || handle == (void *)-3 || handle == (void *)-5) {   /* RTLD_DEFAULT, NEXT, SELF, MAIN_ONLY */
        for (int i = 0; i < image_count; i++) { uint64_t a = exported(&images[i], symbol); if (a) return (void *)a; }
    } else {
        uint64_t a = exported((struct image *)handle, symbol); if (a) return (void *)a;
    }
    void *d = darwin_symbol(name);
    if (!d) snprintf(dl_error, sizeof dl_error, "dlsym(%s): symbol not found", name);
    if (getenv("MACHORUN_TRACE")) fprintf(stderr, "machorun: dlsym %s -> %p\n", name, d);
    return d;
}
char *machorun_dlerror(void) { if (!*dl_error) return NULL; static char copy[512]; memcpy(copy, dl_error, sizeof copy); *dl_error = 0; return copy; }

int machorun_dladdr(const void *address, void **info) {   /* Dl_info: fname, fbase, sname, saddr */
    struct image *m = image_at((uint64_t)address);
    if (!m) return 0;
    info[0] = m->real ? m->real : (char *)m->path; info[1] = (void *)m->header; info[2] = NULL; info[3] = NULL;
    return 1;
}

int machorun_unwind_sections(uint64_t address, uint64_t *info) {   /* struct dyld_unwind_sections */
    struct image *m = image_at(address);
    if (!m) return 0;
    info[0] = m->header;
    info[1] = m->eh_frame ? m->eh_frame + m->slide : 0; info[2] = m->eh_frame_size;
    info[3] = m->unwind_info ? m->unwind_info + m->slide : 0; info[4] = m->unwind_info_size;
    return 1;
}

int machorun_executable_path(char *to, uint32_t *size) {
    struct image *p = &images[image_count_at_start - 1];
    const char *path = p->real ? p->real : p->path;
    if (strlen(path) + 1 > *size) { *size = strlen(path) + 1; return -1; }
    strcpy(to, path);
    return 0;
}

/* Another macOS program is run by machorun, with the same libraries */
char **machorun_command(const char *path, char *const argv[]) {
    /* argv[0] of the result is what to run: machorun itself, or with MACHORUN_QEMU (as "qemu-aarch64 [options]") that first */
    static char self[4096];
    if (!*self && !realpath("/proc/self/exe", self)) strcpy(self, "/proc/self/exe");
    int n = 0; while (argv[n]) n++;
    char *qemu = getenv("MACHORUN_QEMU") ? strdup(getenv("MACHORUN_QEMU")) : NULL;
    char **out = calloc(n + lib_arg_count + 24, sizeof *out);
    int k = 0;
    for (char *t = qemu ? strtok(qemu, " ") : NULL; t && k < 16; t = strtok(NULL, " ")) out[k++] = t;
    out[k++] = self;
    for (int i = 0; i < lib_arg_count; i++) out[k++] = lib_args[i];
    out[k++] = (char *)path;
    for (int i = 1; i < n; i++) out[k++] = argv[i];
    return out;
}

int main(int argc, char **argv, char **envp) {
    int i = 1;
    { /* a Mac lets a program open far more files than Linux's usual soft limit of 1024 (Apple's compilers map every library they read): up to the hard limit */
        struct rlimit l;
        if (!getrlimit(RLIMIT_NOFILE, &l) && l.rlim_cur < l.rlim_max) { l.rlim_cur = l.rlim_max; setrlimit(RLIMIT_NOFILE, &l); }
    }
    for (; i < argc && !strncmp(argv[i], "--", 2); i++) {
        if (!strcmp(argv[i], "--imports")) { list_only = 1; continue; }
        if (!strcmp(argv[i], "--lib") && i + 1 < argc && strchr(argv[i + 1], '=') && image_count < MOST_IMAGES - 1) {
            lib_args[lib_arg_count++] = argv[i]; lib_args[lib_arg_count++] = argv[i + 1];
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
        fix(&images[k]);
    }
    if (list_only) { printf("%d missing\n", missing); return missing ? 3 : 0; }
    if (missing) die("%d functions are missing", missing);
    for (int k = 0; k < image_count; k++) { thread_locals(&images[k]); protect(&images[k]); }
    image_count_at_start = image_count;
    saved_argc = argc - i; saved_argv = argv + i; saved_envp = envp;
    if (!program->entry) die("%s has no main function", program->path);
    darwin_start(argv[i]);
    int start_count = image_count;
    for (int k = 0; k < start_count; k++) initialize(&images[k], argc - i, argv + i, envp, apple_env);
    int (*entry)(int, char **, char **, char **) = (void *)(program->base + program->entry);
    exit(entry(argc - i, argv + i, envp, apple_env));
}
