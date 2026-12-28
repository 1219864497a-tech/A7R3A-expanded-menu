#ifndef A7R3_CONFIG_PARSE_H
#define A7R3_CONFIG_PARSE_H

/*
 * Pure freestanding key=value text codec for SD-card CONFIG.CFG.
 * No syscalls, no libc, no floating point; host-unit-tested.
 * Format:
 *   version=1
 *   key=int_value
 *   ...
 *   end=1
 * Requiring the trailing "end=1" marker rejects files left half-written by a
 * sudden power loss, so a bad file never half-applies settings.
 */

struct sa_cfg_kv {
    const char *key;
};

#define SA_CFG_MAX_ITEMS 64u

/* Serialize version + items + end=1. Returns byte length (>0) or 0 on overflow. */
unsigned sa_cfg_format(const struct sa_cfg_kv *kvs, unsigned count,
                       const int *vals, char *buf, unsigned cap);

/* Parse into temp storage and commit to vals[] only if complete & valid.
 * Applies each entry's [min_v, max_v] clamp. Returns matched item count (>=0),
 * or -1 on invalid input / missing required end=1 marker. */
int sa_cfg_parse(const char *buf, int len,
                 const struct sa_cfg_kv *kvs, unsigned count, int *vals,
                 const int *min_v, const int *max_v, int require_end);

#endif /* A7R3_CONFIG_PARSE_H */
