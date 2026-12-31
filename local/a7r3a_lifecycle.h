/*
 * a7r3a_lifecycle.h - bookkeeping shared by the A7R3A plugin worker and its
 * host-side regression test.
 *
 * Every module that installs a hook or changes shared state gets one bit.
 * The bit is set when installation is attempted (so a partially completed
 * install is still torn down) and cleared only after its remover was called.
 * Teardown is unconditional: it must not depend on optional "new feature"
 * gate files, because the stock configuration installs those features too.
 */
#ifndef A7R3A_LIFECYCLE_H
#define A7R3A_LIFECYCLE_H

/* Bit values of /tmp_bt/addon_i1 .. addon_i7, as used by install_mask(). */
#define A7R3A_CORE_GATE_MASK 0x7fu

enum a7r3a_life_bit {
    A7R3A_LIFE_TAB7     = 1u << 0,
    A7R3A_LIFE_WIFI5G   = 1u << 1,
    A7R3A_LIFE_STAPLE   = 1u << 2,
    A7R3A_LIFE_BULB14   = 1u << 3,
    A7R3A_LIFE_LUT_VIEW = 1u << 4,
    A7R3A_LIFE_LUT      = 1u << 5,
    A7R3A_LIFE_GESTURE  = 1u << 6,
    A7R3A_LIFE_PERF     = 1u << 7,
    A7R3A_LIFE_TOUCH    = 1u << 8,
    A7R3A_LIFE_SFX      = 1u << 9,
    A7R3A_LIFE_PB_WAVE  = 1u << 10,
    A7R3A_LIFE_PB_FOCUS = 1u << 11,
    A7R3A_LIFE_DUAL     = 1u << 12,
    A7R3A_LIFE_INPUT    = 1u << 13,
    A7R3A_LIFE_FB_HOOK  = 1u << 14,
    A7R3A_LIFE_FB_OPEN  = 1u << 15,
    A7R3A_LIFE_MASK     = 1u << 16,
    A7R3A_LIFE_DCAL     = 1u << 17,
    A7R3A_LIFE_CONFIG   = 1u << 18,
    A7R3A_LIFE_EVDIAL   = 1u << 19,
    A7R3A_LIFE_REAR_LCD60 = 1u << 20, /* V2.10 rear LCD 60fps (independent display hook) */
    A7R3A_LIFE_LV_WAVE  = 1u << 23, /* V2.10 live-view scope (read-only /dev/mem mapping) */
    A7R3A_LIFE_AUDIO_POS = 1u << 24, /* V2.10 audio-meter relocation while scope is on */
    A7R3A_LIFE_SHOOT    = 1u << 21,  /* SA2 shoot-assist umbrella (owns evdial/config) */
    A7R3A_LIFE_FOCUS_BRACKET = 1u << 22, /* V2 focus-bracket engine (replaced classic port) */
    A7R3A_LIFE_DEXP     = 1u << 25, /* V2.10 in-camera double exposure (default off) */
    A7R3A_LIFE_RADIAL   = 1u << 26, /* V2.10 circular quick menu (full build only) */
    A7R3A_LIFE_FB_VIEW  = 1u << 27  /* V2 focus-bracket sidebar (full build only) */
};

#define A7R3A_LIFE_ALL 0xfffffffu

/*
 * Dependants first, infrastructure last.  The plugin worker dispatches this
 * table; the regression test checks that it is a permutation of every module
 * bit, so adding a module without a teardown entry fails the build.
 */
static const unsigned A7R3A_TEARDOWN_ORDER[] = {
    A7R3A_LIFE_SHOOT,
    A7R3A_LIFE_FB_VIEW,
    A7R3A_LIFE_FOCUS_BRACKET,
    A7R3A_LIFE_CONFIG,
    A7R3A_LIFE_TAB7,
    A7R3A_LIFE_RADIAL,
    A7R3A_LIFE_DEXP,
    A7R3A_LIFE_EVDIAL,
    A7R3A_LIFE_DCAL,
    A7R3A_LIFE_MASK,
    A7R3A_LIFE_WIFI5G,
    A7R3A_LIFE_STAPLE,
    A7R3A_LIFE_BULB14,
    A7R3A_LIFE_LUT_VIEW,
    A7R3A_LIFE_LUT,
    A7R3A_LIFE_TOUCH,
    A7R3A_LIFE_GESTURE,
    A7R3A_LIFE_PERF,
    A7R3A_LIFE_SFX,
    A7R3A_LIFE_PB_WAVE,
    A7R3A_LIFE_AUDIO_POS,
    A7R3A_LIFE_LV_WAVE,
    A7R3A_LIFE_REAR_LCD60,
    A7R3A_LIFE_DUAL,
    A7R3A_LIFE_PB_FOCUS,
    A7R3A_LIFE_INPUT,
    A7R3A_LIFE_FB_HOOK,
    A7R3A_LIFE_FB_OPEN
};

/*
 * install_mask() returns 0 when no explicit addon_iN gate exists; the worker
 * maps that to all core gates.  Optional modules and perf hooks are only
 * installed for that complete, tested configuration.  A partial bisect run
 * must not quietly bring them up as well.
 */
static inline int a7r3a_lifecycle_full_default(unsigned core_mask)
{
    return (core_mask & A7R3A_CORE_GATE_MASK) == A7R3A_CORE_GATE_MASK;
}

#endif /* A7R3A_LIFECYCLE_H */
