/* Streaming address and domain rule parser. No allocation, network or I/O. */
#include "parse.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef int (*emit_fn)(char, const char *, int);
#define WS " \t\r\n"
static char *trim(char *s)
{
    s += strspn(s, WS);
    size_t n = strlen(s);
    while (n && strchr(WS, s[n - 1])) s[--n] = 0;
    return s;
}

static char *unquote(char *s)
{
    size_t n = strlen(s);
    if (n >= 2 && (*s == '"' || *s == '\'') && s[n - 1] == *s) {
        s[n - 1] = 0;
        s++;
    }
    return s;
}

static int prefix(const char *s, const char *p)
{
    return !strncasecmp(s, p, strlen(p));
}

static int alpha(char c) { return c >= 'a' && c <= 'z'; }
static int digit(char c) { return c >= '0' && c <= '9'; }

/* Input is ASCII; for international names callers should supply Punycode.
 * Reject single labels, empty labels and numeric suffixes (malformed IPv4).
 * Strip one supported wildcard only, never generic patterns or URL paths. */
static int domain(const char *s, emit_fn fn, int exclude)
{
    if (s[0] == '*' || s[0] == '+') {
        if (s[1] != '.') return -1;
        s += 2;
    } else if (*s == '.') s++;
    size_t n = strlen(s);
    if (n && s[n - 1] == '.') n--;
    if (!n || n > 253) return -1;
    char out[254];
    size_t label = 0;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c == '.') {
            if (i == label || out[i - 1] == '-') return -1;
            label = i + 1;
        } else {
            if (i - label >= 63 || (c == '-' && i == label)) return -1;
            if (!(alpha(c) || digit(c) || c == '-' || c == '_')) return -1;
        }
        out[i] = c;
    }
    out[n] = 0;
    if (!label || n - label < 2 || out[n - 1] == '-') return -1;
    if (!strncmp(out + label, "xn--", 4)) {
        if (strchr(out + label, '_')) return -1;
    } else {
        for (size_t i = label; i < n; ++i)
            if (!alpha(out[i])) return -1;
    }
    if (!strcmp(out, "localhost.localdomain") || !strcmp(out, "localdomain.localhost")) return 0;
    return fn && fn('d', out, exclude) ? -2 : 1;
}

static int ip(char *s, int family, emit_fn fn)
{
    int af = strchr(s, ':') ? AF_INET6 : AF_INET;
    unsigned bits = af == AF_INET6 ? 128 : 32, len = bits;
    if (family && af != family) return -1;
    char *slash = strchr(s, '/');
    if (slash) {
        len = 0;
        for (char *p = slash + 1; *p; ++p) {
            if (!digit(*p) || p - slash > 3) return -1;
            len = len * 10 + (*p - '0');
        }
        if (!len || len > bits) return -1;
        *slash = 0;
    }
    unsigned char raw[16];
    int ok = inet_pton(af, s, raw);
    if (slash) *slash = '/';
    if (ok != 1) return -1;
    if (len < bits) {
        size_t used = (len + 7) / 8;
        if (len % 8) raw[used - 1] &= (unsigned char)(0xffu << (8 - len % 8));
        memset(raw + used, 0, bits / 8 - used);
    }
    char result[INET6_ADDRSTRLEN + 4];
    if (!inet_ntop(af, raw, result, INET6_ADDRSTRLEN)) return -1;
    if (len != bits) snprintf(result + strlen(result), 5, "/%u", len);
    return fn(af == AF_INET ? '4' : '6', result, 0) ? -2 : 1;
}

static int plain(char *s, emit_fn fn)
{
    if (*s == '[') {
        size_t n = strlen(s);
        if (n < 3 || s[n - 1] != ']') return -1;
        s[n - 1] = 0;
        return ip(s + 1, AF_INET6, fn);
    }
    if (strchr(s, ':') || strchr(s, '/')) return ip(s, 0, fn);
    if (digit(*s)) {
        int n = ip(s, AF_INET, fn);
        if (n != -1) return n;
    }
    return domain(s, fn, 0);
}

static int localhost(const char *s)
{
    static const char *const names[] = {
        "localhost", "localhost6", "local", "broadcasthost", "ip6-localhost",
        "ip6-loopback", "ip6-allnodes", "ip6-allrouters", "ip6-localnet",
        "ip6-mcastprefix", NULL
    };
    for (int i = 0; names[i]; ++i) if (!strcasecmp(s, names[i])) return 1;
    return 0;
}

/* Validate all aliases before the first callback. A malformed line must not
 * leave a partial entry in a list. A hosts mapping emits names only. */
static int aliases(char *s, int dnsmasq, emit_fn fn)
{
    int count = 0;
    for (int pass = 0; pass <= 1; pass++) {
        char *p = s;
        while (*p) {
            char *end = dnsmasq ? strchr(p, '/') : p + strcspn(p, WS);
            if (!end) break; /* The last dnsmasq field is a target, not a name. */
            char saved = *end;
            *end = 0;
            int rc = !dnsmasq && localhost(p) ? 0 : domain(p, pass ? fn : NULL, 0);
            *end = saved;
            if (rc < 0) return rc;
            if (pass) count += rc;
            if (!saved) break;
            p = end + 1;
            if (!dnsmasq) p += strspn(p, WS);
        }
    }
    return count;
}

static int clash(char *s, emit_fn fn)
{
    char *sep = strchr(s, ',');
    *sep = 0;
    char *value = sep + 1, *tail = strchr(value, ',');
    if (tail) *tail = 0;
    s = trim(s);
    value = unquote(trim(value));
    if (!strcasecmp(s, "DOMAIN") || !strcasecmp(s, "DOMAIN-SUFFIX"))
        return domain(value, fn, 0);
    if (!strcasecmp(s, "IP-CIDR")) return ip(value, AF_INET, fn);
    if (!strcasecmp(s, "IP-CIDR6")) return ip(value, AF_INET6, fn);
    return -1;
}

/* RouterOS export: accept a plain address= value, ignoring the other fields
 * without attempting to evaluate scripts, expressions or escaped strings. */
static int mikrotik(char *s, emit_fn fn)
{
    if (strncmp(s, "add ", 4)) return -1;
    char *addr = NULL;
    for (s += 4; *s;) {
        s += strspn(s, WS);
        if (!*s) break;
        char *key = s;
        s += strcspn(s, WS "=");
        if (*s != '=') return -1;
        *s++ = 0;
        char *v = s;
        if (*s == '"') {
            s = strchr(s + 1, '"');
            if (!s || (s[1] && !strchr(WS, s[1]))) return -1;
            s++;
        } else s += strcspn(s, WS);
        if (*s) *s++ = 0;
        v = unquote(v);
        if (!strcmp(key, "address")) {
            if (addr) return -1;
            addr = v;
        }
        if (!strcmp(key, "disabled") && strcmp(v, "no") && strcmp(v, "false")) return 0;
    }
    return addr ? plain(addr, fn) : -1;
}

int lf_parse(char *line, emit_fn fn)
{
    if (!line || !fn) return -1;
    if (!strncmp(line, "\xef\xbb\xbf", 3)) line += 3;
    char *s = trim(line);
    if (!*s || *s == '#' || *s == '!' || *s == ';' || prefix(s, "//") ||
        prefix(s, "[Adblock") || !strcmp(s, "---") || !strcmp(s, "payload:") ||
        !strcmp(s, "rules:")) return 0;
    /* A # in the middle of a dnsmasq target or an Adblock cosmetic filter
     * is part of that rule, not a trailing comment. */
    for (char *p = s + 1; *p; p++)
        if (*p == '#' && strchr(WS, p[-1])) { *p = 0; trim(s); break; }
    if (s[0] == '-' && (s[1] == ' ' || s[1] == '\t')) s = trim(s + 2);
    s = unquote(s);
    if (!*s) return -1;
    if (prefix(s, "/ip firewall address-list") || prefix(s, "/ipv6 firewall address-list")) {
        s = trim(s + (s[3] == 'v' ? 27 : 25));
        if (!*s) return 0;
        return mikrotik(s, fn);
    }
    if (prefix(s, "add ")) return mikrotik(s, fn);
    if (prefix(s, "server=/") || prefix(s, "ipset=/") || prefix(s, "nftset=/") ||
        prefix(s, "address=/") || prefix(s, "local=/")) {
        char *first = strchr(s, '/') + 1;
        return strchr(first, '/') ? aliases(first, 1, fn) : -1;
    }
    int exclude = prefix(s, "@@||");
    if (exclude || prefix(s, "||")) {
        s += exclude ? 4 : 2;
        char *end = strchr(s, '^');
        if (!end || (end[1] && strcmp(end + 1, "$important"))) return -1;
        *end = 0;
        return domain(s, fn, exclude);
    }
    if (strchr(s, ',')) return clash(s, fn);
    int geosite = prefix(s, "domain:") || prefix(s, "full:");
    if (geosite) {
        s = trim(strchr(s, ':') + 1);
        char *attr = strstr(s, ":@");
        if (attr) *attr = 0;
    }
    char *rest = strpbrk(s, WS);
    if (rest) {
        *rest++ = 0;
        rest = trim(rest);
        if (*rest != '@') {
            unsigned char addr[16];
            if (geosite || (inet_pton(AF_INET, s, addr) != 1 &&
                            inet_pton(AF_INET6, s, addr) != 1)) return -1;
            return aliases(rest, 0, fn);
        }
        for (char *p = rest; *p;) {
            if (*p != '@' || !p[1] || strchr(WS, p[1])) return -1;
            p += strcspn(p, WS);
            p += strspn(p, WS);
        }
    }
    return geosite ? domain(s, fn, 0) : plain(s, fn);
}
