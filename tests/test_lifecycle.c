#include <assert.h>
#include <stdio.h>

#include "a7r3a_lifecycle.h"

static unsigned order_index(unsigned bit)
{
    unsigned i;
    for (i = 0u; i < sizeof(A7R3A_TEARDOWN_ORDER) / sizeof(A7R3A_TEARDOWN_ORDER[0]); i++) {
        if (A7R3A_TEARDOWN_ORDER[i] == bit)
            return i;
    }
    return (unsigned)-1;
}

int main(void)
{
    unsigned seen = 0u;
    unsigned i;

    for (i = 0u; i < sizeof(A7R3A_TEARDOWN_ORDER) / sizeof(A7R3A_TEARDOWN_ORDER[0]); i++) {
        unsigned bit = A7R3A_TEARDOWN_ORDER[i];
        assert(bit != 0u);
        assert((bit & (bit - 1u)) == 0u);       /* one module per entry */
        assert((seen & bit) == 0u);             /* no duplicates */
        seen |= bit;
    }
    assert(seen == A7R3A_LIFE_ALL);             /* no module forgotten */

    /* Full default and partial bisect modes. */
    assert(a7r3a_lifecycle_full_default(0x7fu));
    assert(a7r3a_lifecycle_full_default(0xffffffffu));
    assert(!a7r3a_lifecycle_full_default(0x00u));
    assert(!a7r3a_lifecycle_full_default(0x1fu));
    assert(a7r3a_lifecycle_full_default(0x7fu | A7R3A_LIFE_MASK)); /* non-core bits ignored */

    /* Dependants are removed before the infrastructure they run on. */
    assert(order_index(A7R3A_LIFE_CONFIG) < order_index(A7R3A_LIFE_TAB7));
    assert(order_index(A7R3A_LIFE_TAB7) < order_index(A7R3A_LIFE_INPUT));
    /* The menu must stop calling calibration getters/setters first. */
    assert(order_index(A7R3A_LIFE_TAB7) < order_index(A7R3A_LIFE_DCAL));
    assert(order_index(A7R3A_LIFE_TAB7) < order_index(A7R3A_LIFE_EVDIAL));
    assert(order_index(A7R3A_LIFE_MASK) < order_index(A7R3A_LIFE_FB_HOOK));
    assert(order_index(A7R3A_LIFE_LUT_VIEW) < order_index(A7R3A_LIFE_LUT));
    assert(order_index(A7R3A_LIFE_GESTURE) < order_index(A7R3A_LIFE_INPUT));
    assert(order_index(A7R3A_LIFE_TOUCH) < order_index(A7R3A_LIFE_INPUT));
    /* menu_touch_remove() calls gesture_set_enabled(0), so the touch module
     * must be torn down while the gesture module and input are still present. */
    assert(order_index(A7R3A_LIFE_TOUCH) < order_index(A7R3A_LIFE_GESTURE));
    /* dual_hud's layout hook calls pb_focus_on_disp_mode(); remove it first. */
    assert(order_index(A7R3A_LIFE_DUAL) < order_index(A7R3A_LIFE_PB_FOCUS));
    assert(order_index(A7R3A_LIFE_SFX) < order_index(A7R3A_LIFE_INPUT));
    /* Double exposure is menu-owned and uses input/fb/pb_focus hooks. */
    assert(order_index(A7R3A_LIFE_TAB7) < order_index(A7R3A_LIFE_DEXP));
    assert(order_index(A7R3A_LIFE_DEXP) < order_index(A7R3A_LIFE_INPUT));
    assert(order_index(A7R3A_LIFE_DEXP) < order_index(A7R3A_LIFE_FB_HOOK));
    /* A2: the radial menu owns input raw/key callbacks and is menu-driven. */
    assert(order_index(A7R3A_LIFE_TAB7) < order_index(A7R3A_LIFE_RADIAL));
    assert(order_index(A7R3A_LIFE_RADIAL) < order_index(A7R3A_LIFE_INPUT));
    assert(order_index(A7R3A_LIFE_RADIAL) < order_index(A7R3A_LIFE_FB_HOOK));
    /* A3: the V2 focus-bracket sidebar runs on the engine, input and fb panel;
     * it must be torn down before all three. */
    assert(order_index(A7R3A_LIFE_FB_VIEW) < order_index(A7R3A_LIFE_FOCUS_BRACKET));
    assert(order_index(A7R3A_LIFE_FB_VIEW) < order_index(A7R3A_LIFE_INPUT));
    assert(order_index(A7R3A_LIFE_FB_VIEW) < order_index(A7R3A_LIFE_FB_HOOK));
    assert(order_index(A7R3A_LIFE_FB_VIEW) < order_index(A7R3A_LIFE_FB_OPEN));
    assert(order_index(A7R3A_LIFE_PB_WAVE) < order_index(A7R3A_LIFE_FB_HOOK));
    assert(order_index(A7R3A_LIFE_PB_FOCUS) < order_index(A7R3A_LIFE_FB_HOOK));
    assert(order_index(A7R3A_LIFE_DUAL) < order_index(A7R3A_LIFE_FB_HOOK));
    assert(order_index(A7R3A_LIFE_FB_HOOK) < order_index(A7R3A_LIFE_FB_OPEN));

    /* The old gate-file bug: a stock run must still tear everything down. */
    {
        unsigned installed = A7R3A_LIFE_TAB7 | A7R3A_LIFE_LUT |
                             A7R3A_LIFE_GESTURE | A7R3A_LIFE_LUT_VIEW |
                             A7R3A_LIFE_BULB14 | A7R3A_LIFE_STAPLE |
                             A7R3A_LIFE_WIFI5G | A7R3A_LIFE_DCAL |
                             A7R3A_LIFE_CONFIG | A7R3A_LIFE_EVDIAL |
                             A7R3A_LIFE_FB_OPEN;
        for (i = 0u; i < sizeof(A7R3A_TEARDOWN_ORDER) / sizeof(A7R3A_TEARDOWN_ORDER[0]); i++) {
            unsigned bit = A7R3A_TEARDOWN_ORDER[i];
            if (installed & bit) {
                /* A remover was dispatched. */
                installed &= ~bit;
            }
        }
        assert(installed == 0u);
    }

    puts("lifecycle: ok");
    return 0;
}
