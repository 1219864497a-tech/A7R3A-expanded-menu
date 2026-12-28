#include <stdint.h>
#include "a7r3_config_parse.h"

static int key_eq(const char *a, unsigned alen, const char *b)
{
    unsigned i = 0u;
    if (!b)
        return 0;
    while (b[i] && i < alen) {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return i == alen && b[i] == '\0';
}

static int parse_int_strict(const char *s, unsigned slen, int *out)
{
    unsigned i = 0u, digits = 0u;
    int neg = 0;
    int v = 0;
    while (i < slen && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i < slen && (s[i] == '-' || s[i] == '+')) {
        neg = (s[i] == '-');
        i++;
    }
    while (i < slen && s[i] >= '0' && s[i] <= '9') {
        if (v < 100000)
            v = v * 10 + (int)(s[i] - '0');
        digits++;
        i++;
    }
    while (i < slen && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (digits == 0u || i != slen)
        return 0;
    *out = neg ? -v : v;
    return 1;
}

static unsigned put_str(char *buf, unsigned pos, unsigned cap, const char *s)
{
    while (s && *s && pos + 1u < cap)
        buf[pos++] = *s++;
    if (pos < cap)
        buf[pos] = '\0';
    return pos;
}

static unsigned put_int(char *buf, unsigned pos, unsigned cap, int v)
{
    char tmp[12];
    unsigned n = 0u, x;
    if (v < 0) {
        if (pos + 1u < cap)
            buf[pos++] = '-';
        x = (unsigned)(-(v + 1)) + 1u;
    } else {
        x = (unsigned)v;
    }
    do {
        tmp[n++] = (char)('0' + (x % 10u));
        x /= 10u;
    } while (x && n < 12u);
    while (n > 0u && pos + 1u < cap)
        buf[pos++] = tmp[--n];
    if (pos < cap)
        buf[pos] = '\0';
    return pos;
}

unsigned sa_cfg_format(const struct sa_cfg_kv *kvs, unsigned count,
                       const int *vals, char *buf, unsigned cap)
{
    unsigned pos = 0u, i;
    if (!kvs || !vals || !buf || cap < 32u || count > SA_CFG_MAX_ITEMS)
        return 0u;
    buf[0] = '\0';
    pos = put_str(buf, pos, cap, "version=1\n");
    for (i = 0u; i < count; i++) {
        unsigned need = 0u, klen = 0u;
        const char *s = kvs[i].key;
        while (s && s[klen])
            klen++;
        need = klen + 12u + 1u;
        if (pos + need >= cap)
            return 0u;
        pos = put_str(buf, pos, cap, kvs[i].key);
        if (pos + 1u < cap)
            buf[pos++] = '=';
        pos = put_int(buf, pos, cap, vals[i]);
        if (pos + 1u < cap)
            buf[pos++] = '\n';
        buf[pos < cap ? pos : cap - 1u] = '\0';
    }
    if (pos + 7u >= cap)
        return 0u;
    pos = put_str(buf, pos, cap, "end=1\n");
    return pos;
}

int sa_cfg_parse(const char *buf, int len,
                 const struct sa_cfg_kv *kvs, unsigned count, int *vals,
                 const int *min_v, const int *max_v, int require_end)
{
    int tmp[SA_CFG_MAX_ITEMS];
    uint8_t seen[SA_CFG_MAX_ITEMS];
    int pos = 0, seen_end = 0;
    unsigned i, applied = 0u;

    if (!buf || len < 0 || !kvs || !vals || count > SA_CFG_MAX_ITEMS)
        return -1;
    for (i = 0u; i < SA_CFG_MAX_ITEMS; i++) {
        tmp[i] = 0;
        seen[i] = 0u;
    }

    while (pos < len) {
        int ls = pos, le, eq = -1;
        while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') {
            if (eq < 0 && buf[pos] == '=')
                eq = pos;
            pos++;
        }
        le = pos;
        while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r'))
            pos++;

        if (ls >= le || buf[ls] == '#' || eq <= ls)
            continue;
        if (key_eq(buf + ls, (unsigned)(eq - ls), "version"))
            continue;
        if (key_eq(buf + ls, (unsigned)(eq - ls), "end")) {
            if (le - (eq + 1) >= 1 && buf[eq + 1] == '1')
                seen_end = 1;
            continue;
        }
        for (i = 0u; i < count; i++) {
            if (!key_eq(buf + ls, (unsigned)(eq - ls), kvs[i].key))
                continue;
            {
                int v;
                if (!parse_int_strict(buf + eq + 1, (unsigned)(le - (eq + 1)), &v))
                    break;
                if (min_v && v < min_v[i])
                    v = min_v[i];
                if (max_v && v > max_v[i])
                    v = max_v[i];
                tmp[i] = v;
                seen[i] = 1u;
            }
            break;
        }
    }

    if (require_end && !seen_end)
        return -1;

    for (i = 0u; i < count; i++) {
        if (seen[i]) {
            vals[i] = tmp[i];
            applied++;
        }
    }
    return (int)applied;
}
