/* hook_guard.h - fail-safe installation of GOT / vtable hooks inside im.elf.
 *
 * Motivation: a single mis-rebased offset used to be fatal - the module wrote
 * its hook over a GOT slot that belonged to an unrelated symbol, so the first
 * call through that slot jumped into a handler with the wrong ABI and took the
 * whole process down (watchdog reset -> RAM cleared -> module lost).
 *
 * With these guards a bad offset becomes a *skipped feature* plus a log line,
 * never a crash.
 *
 * Contract:
 *   - every address is validated *before* the store;
 *   - the store is read back and checked;
 *   - the original value is always handed back so unload() can restore it.
 *
 * Freestanding: no libc, no allocation. Needs only the module's readable check.
 */

#ifndef A7R3A_HOOK_GUARD_H
#define A7R3A_HOOK_GUARD_H

#include <stdint.h>

#ifndef A7_HOOK_LOG
#define A7_HOOK_LOG(...) ((void)0)
#endif

/* Provided by a7r3_sys.c */
extern int a7r3_pm_readable(const void *addr, unsigned len);

struct a7_hook {
    volatile uint32_t *slot;   /* GOT slot or vtable word */
    uint32_t orig;
    uint32_t want;
    int installed;
};

/* A slot is trustworthy when the value it currently holds looks like code
 * inside the same library: either the lazy-binding PLT0 stub, or a resolved
 * function. Anything else means we computed the wrong address. */
static inline int a7_slot_is_code(const void *lib_base, uint32_t rx_off, uint32_t rx_size,
                                  uint32_t value)
{
    uint32_t lo = (uint32_t)(uintptr_t)lib_base + rx_off;
    uint32_t hi = lo + rx_size;
    uint32_t v = value & ~1u;                 /* drop the Thumb bit */
    return v >= lo && v < hi;
}

/* Validate and install one function-level hook. Returns 0 on success,
 * negative on refusal (nothing written). */
static inline int a7_hook_got(struct a7_hook *h, void *lib_base,
                              uint32_t got_off, uint32_t rx_off, uint32_t rx_size,
                              const void *handler)
{
    volatile uint32_t *slot = (volatile uint32_t *)((char *)lib_base + got_off);
    uint32_t cur, want = (uint32_t)(uintptr_t)handler;

    h->installed = 0;
    if (got_off == 0u) {                      /* rebase marked the entry REJECT */
        A7_HOOK_LOG("HOOK_REJECT disabled", 0, 0, 0);
        return -5;
    }
    if (!a7r3_pm_readable((const void *)slot, 4u)) {
        A7_HOOK_LOG("HOOK_REJECT unreadable slot", got_off, 0, 0);
        return -1;
    }
    cur = *slot;
    if (!a7_slot_is_code(lib_base, rx_off, rx_size, cur)) {
        A7_HOOK_LOG("HOOK_REJECT slot not code", got_off, cur, 0);
        return -2;
    }
    if ((cur & ~1u) == (want & ~1u)) {
        A7_HOOK_LOG("HOOK_SKIP already ours", got_off, cur, 0);
        return -3;
    }
    h->slot = slot;
    h->orig = cur;
    h->want = want;
    *slot = want;
    if (*slot != want) {                      /* write-back check */
        *slot = cur;
        A7_HOOK_LOG("HOOK_REJECT writeback", got_off, 0, 0);
        return -4;
    }
    h->installed = 1;
    A7_HOOK_LOG("HOOK_OK", got_off, cur, want);
    return 0;
}

static inline void a7_hook_uninstall(struct a7_hook *h)
{
    if (h->installed && h->slot) {
        *h->slot = h->orig;
        h->installed = 0;
    }
}

/* vtable-slot variant: the slot must live inside a run of code pointers, so a
 * wrong vtable base is caught instead of silently patching a data word. */
static inline int a7_hook_vslot(struct a7_hook *h, void *lib_base,
                                uint32_t slot_off, uint32_t rx_off, uint32_t rx_size,
                                const void *handler)
{
    volatile uint32_t *slot = (volatile uint32_t *)((char *)lib_base + slot_off);
    int i, run = 0;

    if (!a7r3_pm_readable((const void *)((char *)slot - 8), 16u + 4u))
        return -1;
    for (i = -2; i <= 2; i++) {
        uint32_t w = slot[i];
        if (a7_slot_is_code(lib_base, rx_off, rx_size, w))
            run++;
    }
    if (run < 3) {
        A7_HOOK_LOG("VSLOT_REJECT not a vtable", slot_off, run, 0);
        return -2;
    }
    return a7_hook_got(h, lib_base, slot_off, rx_off, rx_size, handler);
}

#endif /* A7R3A_HOOK_GUARD_H */
