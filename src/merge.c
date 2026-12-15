/* Bounded external merge for ListForge. Scratch files use length-prefixed
 * binary keys, not padded structures. A second sorted stream contains only
 * exceptions, so neither the block list nor a prefix tree lives in RAM. */
#define _POSIX_C_SOURCE 200809L
#include "merge.h"
#include <arpa/inet.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define FAN 12
#define ITEMS 8192
#define POOL (160 * 1024)
#define EXCLUDE UINT32_C(0x80000000)
enum { DOMAIN = 1, IPV4, IPV6 };
typedef unsigned long long bytes_t;
typedef struct { unsigned char n, key[255]; } row;
typedef struct { FILE *file; bytes_t bytes; unsigned id; row head; } run;
typedef struct {
    run in[FAN];
    unsigned count, pos, stop;
    int memory;
    row top;
} cursor;

static struct {
    char dir[512];
    const char *error;
    bytes_t quota, reserve, used, block, since_check;
    int compact;
    unsigned nr, end, first[2], last[2];
    unsigned char pool[POOL];
    uint32_t offsets[ITEMS];
    cursor add, sub;
    int (*emit)(char type, const char *value);
} m;

static int fail(const char *msg) {
    if (!m.error) m.error = msg;
    return -1;
}

const char *lf_error(void) { return m.error ? m.error : ""; }

int lf_init(const char *workdir, bytes_t quota, bytes_t reserve, int compact) {
    struct statvfs st;
    memset(&m, 0, sizeof m);
    if (!workdir || !*workdir || strlen(workdir) >= sizeof m.dir ||
        statvfs(workdir, &st) || !st.f_frsize)
        return fail("Недоступен каталог временных файлов");
    strcpy(m.dir, workdir);
    m.quota = quota;
    m.reserve = reserve;
    m.block = st.f_frsize;
    m.compact = compact;
    return 0;
}

/* The first byte is the length of the following key, including type.
 * A label separator sorts below every valid character: a domain and all
 * of its descendants form one contiguous interval. Binary IP addresses
 * are followed by prefix length, so parents precede their children. */
static int cmp(const unsigned char *a, const unsigned char *b) {
    int diff = memcmp(a + 1, b + 1, *a < *b ? *a : *b);
    return diff ? diff : (int)*a - *b;
}
static int compare(const row *a, const row *b) {
    return cmp((const unsigned char *)a, (const unsigned char *)b);
}
static unsigned char *at(uint32_t offset) { return m.pool + (offset & ~EXCLUDE); }
static int cmp_offset(const void *p, const void *q) {
    uint32_t a = *(const uint32_t *)p, b = *(const uint32_t *)q;
    if ((a ^ b) & EXCLUDE) return a < b ? -1 : 1;
    return cmp(at(a), at(b));
}

static bytes_t allocated(bytes_t n) { return (n + m.block - 1) / m.block * m.block; }
static void path(char *buf, int neg, unsigned id) {
    snprintf(buf, 544, "%s/run%d-%u", m.dir, neg, id);
}
static int start(run *w, int neg) {
    char file[544];
    w->bytes = 0;
    w->id = m.last[neg]++;
    path(file, neg, w->id);
    w->file = fopen(file, "wbx");
    return w->file ? 0 : fail("Не удалось создать временный файл");
}

/* A tmpfs can still advertise free blocks when other processes have
 * consumed most of RAM. Use the same reserve for physical memory. */
static int check_memory(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return 0; /* non-Linux tests / chroot without proc */
    char line[128];
    bytes_t kb;
    int low = 0;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "MemAvailable: %llu", &kb) == 1) {
            low = kb < 128 || (kb - 128) * 1024 < m.reserve;
            break;
        }
    fclose(f);
    m.since_check = 0;
    return low ? fail("Недостаточно RAM с учётом резерва") : 0;
}

static int put(run *w, const unsigned char *p) {
    size_t n = 1u + *p;
    bytes_t extra = allocated(w->bytes + n) - allocated(w->bytes);
    if (extra) {
        struct statvfs st;
        if (extra > m.quota - m.used)
            return fail("Превышен лимит места для сортировки");
        if (fflush(w->file) || statvfs(m.dir, &st))
            return fail("Ошибка проверки временного хранилища");
        bytes_t free_bytes = (bytes_t)st.f_bavail * st.f_frsize;
        if (free_bytes < extra || free_bytes - extra < m.reserve)
            return fail("Недостаточно места с учётом резерва");
        if (m.reserve && (!w->bytes || m.since_check >= 128 * 1024) &&
            check_memory())
            return -1;
        m.since_check += extra;
        m.used += extra;
    }
    if (fwrite(p, 1, n, w->file) != n)
        return fail("Ошибка записи при сортировке");
    w->bytes += n;
    return 0;
}

static int spill(void) {
    if (!m.nr) return 0;
    qsort(m.offsets, m.nr, sizeof *m.offsets, cmp_offset);
    unsigned i = 0;
    while (i < m.nr) {
        int neg = !!(m.offsets[i] & EXCLUDE);
        run w;
        if (start(&w, neg)) return -1;
        const unsigned char *prev = NULL;
        while (i < m.nr && !!(m.offsets[i] & EXCLUDE) == neg) {
            unsigned char *p = at(m.offsets[i++]);
            if ((!prev || cmp(prev, p)) && put(&w, p)) break;
            prev = p;
        }
        if (fclose(w.file)) fail("Не удалось сохранить часть списка");
        if (m.error) return -1;
    }
    m.end = m.nr = 0;
    return 0;
}

int lf_add(char type, const char *value, int exclude) {
    if (m.error) return -1;
    if (!value) return fail("Нет значения");
    size_t len = strlen(value);
    if (!len || len > 253) return fail("Некорректная длина записи");
    if ((m.nr == ITEMS || m.end + 256 > POOL) && spill()) return -1;
    unsigned char *p = m.pool + m.end;
    if (type == 'd' || (type == 'e' && exclude)) {
        size_t end = len, i = 2;
        p[1] = DOMAIN;
        while (end) {
            size_t begin = end;
            while (begin && value[begin - 1] != '.') --begin;
            memcpy(p + i, value + begin, end - begin);
            i += end - begin;
            if (!begin) break;
            p[i++] = 1;
            end = begin - 1;
        }
        /* An exact exclusion ends between this name and the first child.
         * With 253 input bytes the resulting key still fits in 255. */
        if (type == 'e') p[i++] = 0;
        p[0] = (unsigned char)(i - 1);
    } else {
        char buf[INET6_ADDRSTRLEN], *tail;
        const char *slash = strchr(value, '/');
        size_t n = slash ? (size_t)(slash - value) : len;
        int bytes = type == '4' ? 4 : 16;
        if ((type != '4' && type != '6') || !n || n >= sizeof buf)
            return fail("Некорректный адрес");
        memcpy(buf, value, n);
        buf[n] = 0;
        long prefix = slash ? strtol(slash + 1, &tail, 10) : bytes * 8;
        if ((slash && *tail) || prefix < 1 || prefix > bytes * 8 ||
            inet_pton(bytes == 4 ? AF_INET : AF_INET6, buf, p + 2) != 1)
            return fail("Некорректный IP или CIDR");
        p[0] = bytes + 2;
        p[1] = bytes == 4 ? IPV4 : IPV6;
        p[bytes + 2] = (unsigned char)prefix;
    }
    m.offsets[m.nr++] = m.end | (exclude ? EXCLUDE : 0);
    m.end += 1u + *p;
    return 0;
}

static int next_run(run *r, int neg) {
    int n = fgetc(r->file);
    if (n == EOF) {
        char file[544];
        if (ferror(r->file)) return fail("Не удалось прочитать часть списка");
        fclose(r->file);
        r->file = NULL;
        r->head.n = 0;
        path(file, neg, r->id);
        if (unlink(file)) return fail("Не удалось освободить временный файл");
        m.used -= allocated(r->bytes);
        return 0;
    }
    row *a = &r->head;
    if (n < 2 || fread(a->key, 1, n, r->file) != (size_t)n ||
        !(a->key[0] == DOMAIN ||
          (a->key[0] == IPV4 && n == 6 && a->key[5] > 0 && a->key[5] <= 32) ||
          (a->key[0] == IPV6 && n == 18 && a->key[17] > 0 && a->key[17] <= 128)))
        return fail("Повреждён временный файл");
    a->n = (unsigned char)n;
    r->bytes += n + 1u;
    return 0;
}
static void close_cursor(cursor *c) {
    for (unsigned i = 0; i < c->count; ++i)
        if (c->in[i].file) fclose(c->in[i].file);
    c->count = 0;
}

/* Advance to next distinct key. Each run was already deduplicated. */
static int advance(cursor *c) {
    c->top.n = 0;
    if (c->memory) {
        if (c->pos == c->stop) return 0;
        unsigned char *p = at(m.offsets[c->pos++]);
        memcpy(&c->top, p, *p + 1u);
        while (c->pos < c->stop && !cmp(p, at(m.offsets[c->pos]))) ++c->pos;
        return 0;
    }
    for (unsigned i = 0; i < c->count; ++i) {
        row *key = &c->in[i].head;
        if (key->n && (!c->top.n || compare(key, &c->top) < 0))
            memcpy(&c->top, key, key->n + 1u);
    }
    if (!c->top.n) return 0;
    for (unsigned i = 0; i < c->count; ++i) {
        row *key = &c->in[i].head;
        if (key->n && !compare(key, &c->top) && next_run(&c->in[i], c == &m.sub))
            return -1;
    }
    return 0;
}

static int open_group(cursor *c, int neg, unsigned nr) {
    for (unsigned i = 0; i < nr; ++i) {
        char file[544];
        run *r = &c->in[c->count++];
        r->bytes = 0;
        r->id = m.first[neg]++;
        path(file, neg, r->id);
        r->file = fopen(file, "rb");
        if (!r->file) return fail("Не удалось открыть часть списка");
        if (next_run(r, neg)) return -1;
    }
    return advance(c);
}
static int prepare(cursor *c, int neg) {
    while (m.last[neg] - m.first[neg] > FAN) {
        unsigned n = m.last[neg] - m.first[neg] - FAN + 1;
        run w;
        if (open_group(c, neg, n > FAN ? FAN : n) || start(&w, neg)) return -1;
        while (c->top.n) {
            if (put(&w, (unsigned char *)&c->top) || advance(c)) break;
        }
        close_cursor(c);
        if (fclose(w.file)) fail("Ошибка сохранения при слиянии");
        if (m.error) return -1;
    }
    return open_group(c, neg, m.last[neg] - m.first[neg]);
}

static int contains(const row *a, const row *b) {
    if (!a->n || !b->n || a->key[0] != b->key[0]) return 0;
    if (a->key[0] == DOMAIN)
        return a->n <= b->n && (a->n == b->n || b->key[a->n] == 1) &&
               !memcmp(a->key, b->key, a->n);
    int prefix = a->key[a->n - 1], bytes = prefix / 8, rem = prefix % 8;
    if (prefix > b->key[b->n - 1] || memcmp(a->key + 1, b->key + 1, bytes))
        return 0;
    return !rem || !((a->key[1 + bytes] ^ b->key[1 + bytes]) >> (8 - rem));
}
static int output(const row *a) {
    char buf[256], type;
    if (a->key[0] == DOMAIN) {
        int end = a->n, j = 0;
        type = 'd';
        while (end > 1) {
            int begin = end;
            while (begin > 1 && a->key[begin - 1] != 1) --begin;
            memcpy(buf + j, a->key + begin, end - begin);
            j += end - begin;
            if (begin > 1) buf[j++] = '.';
            end = begin - 1;
        }
        buf[j] = 0;
    } else {
        type = a->key[0] == IPV4 ? '4' : '6';
        int prefix = a->key[a->n - 1];
        if (!inet_ntop(type == '4' ? AF_INET : AF_INET6, a->key + 1,
                       buf, sizeof buf)) return fail("Ошибка преобразования IP");
        if (prefix != 8 * (a->n - 2))
            snprintf(buf + strlen(buf), 6, "/%d", prefix);
    }
    return m.emit(type, buf) ? fail("Ошибка вывода результата") : 0;
}

/* Descend only into IP prefixes containing a hole. Both sorted cursors
 * move strictly forward. Depth <= 128 and a single prefix is mutated in
 * place. When no hole remains, all contained explicit positives can be
 * copied (or skipped for compact mode) without any extra sorting. */
static int visit(row *a) {
    row *sub = &m.sub.top;
    while (sub->n && compare(sub, a) < 0 && !contains(sub, a))
        if (advance(&m.sub)) return -1;
    int drop = contains(sub, a);
    if (!drop && a->key[0] != DOMAIN && contains(a, sub)) {
        if (m.add.top.n && !compare(&m.add.top, a) && advance(&m.add)) return -1;
        unsigned char *len = &a->key[a->n - 1];
        int bit = (*len)++;
        if (visit(a)) return -1;
        a->key[1 + bit / 8] |= 128u >> (bit % 8);
        if (visit(a)) return -1;
        a->key[1 + bit / 8] &= ~(128u >> (bit % 8));
        --*len;
        return 0;
    }
    int exact = a->key[0] == DOMAIN && sub->n == a->n + 1 &&
                sub->key[a->n] == 0 && !memcmp(sub->key, a->key, a->n);
    if (!drop && !exact && output(a)) return -1;
    while (contains(a, &m.add.top)) {
        if (!drop && (!m.compact || exact) && compare(a, &m.add.top)) {
            if (a->key[0] == DOMAIN) break; /* a child may be excluded */
            if (output(&m.add.top)) return -1;
        }
        if (advance(&m.add)) return -1;
    }
    return 0;
}

int lf_finish(int (*write_item)(char, const char *)) {
    if (m.error) return -1;
    m.emit = write_item;
    if (m.last[0] || m.last[1]) {
        if (spill() || prepare(&m.add, 0) || prepare(&m.sub, 1)) goto done;
    } else {
        qsort(m.offsets, m.nr, sizeof *m.offsets, cmp_offset);
        unsigned i = 0;
        while (i < m.nr && !(m.offsets[i] & EXCLUDE)) ++i;
        m.add.memory = m.sub.memory = 1;
        m.add.stop = m.sub.pos = i;
        m.sub.stop = m.nr;
        advance(&m.add);
        advance(&m.sub);
    }
    while (m.add.top.n) {
        row root = m.add.top;
        if (visit(&root)) break;
    }
    /* Unused negative runs still have to be removed. */
    while (!m.error && m.sub.top.n) if (advance(&m.sub)) break;
done:
    close_cursor(&m.add);
    close_cursor(&m.sub);
    return m.error ? -1 : 0;
}
