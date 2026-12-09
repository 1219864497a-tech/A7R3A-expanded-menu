/* Static tables shared by the A7R3A FL4 kernel module. */
#ifndef FL4_DATA_H
#define FL4_DATA_H

#include <stdint.h>

/* Default Creative-Style tone curve (10-bit, 96 samples).  Used as the blend
 * baseline when no user look is selected. */
static const uint32_t FL4_STOCK_GAMMA[96] = {
    15u, 30u, 47u, 63u, 80u, 97u, 113u, 129u, 145u, 160u, 174u, 188u,
    201u, 214u, 226u, 239u, 250u, 262u, 273u, 285u, 296u, 307u, 318u, 329u,
    340u, 351u, 361u, 372u, 383u, 393u, 403u, 413u, 431u, 448u, 464u, 479u,
    493u, 506u, 518u, 531u, 542u, 554u, 565u, 577u, 588u, 599u, 609u, 620u,
    640u, 658u, 675u, 691u, 706u, 720u, 734u, 746u, 758u, 769u, 779u, 788u,
    797u, 806u, 814u, 821u, 850u, 877u, 898u, 914u, 929u, 942u, 953u, 961u,
    972u, 982u, 989u, 996u, 1003u, 1009u, 1016u, 1023u, 1023u, 1023u, 1023u, 1023u,
    1023u, 1023u, 1023u, 1023u, 1023u, 1023u, 1023u, 1023u, 1023u, 1023u, 1023u, 1023u,
};

static const uint32_t FL4_ZERO_GRID_1620[405] __attribute__((aligned(16))) = { 0u };

/* Recognized standard Creative-Style 9-segment exponent axes.
 *
 * The image pipeline hands the gamma hook a 9-word axis in front of the 96
 * ordinates.  Picture Profiles (S-Log2/S-Log3, HLG) use a different axis, and
 * applying a LUT on top of a log curve produces a wrong, double-transformed
 * image.  When the observed axis matches none of these rows the module treats
 * Picture Profile as active and leaves every pipeline untouched (pass-through).
 *
 * Row 0 is the axis measured on this body (A7R3A fw1.00): pseg=cseg=2,2,4,3,4,4,3,3,4. */
static const uint32_t FL4_KNOWN_SEGS[5][9] = {
    { 2u, 2u, 4u, 3u, 4u, 4u, 3u, 3u, 4u },
    { 2u, 2u, 4u, 3u, 4u, 4u, 3u, 4u, 3u },
    { 2u, 2u, 3u, 4u, 4u, 4u, 4u, 3u, 3u },
    { 3u, 3u, 4u, 4u, 3u, 3u, 3u, 4u, 3u },
    { 4u, 3u, 3u, 4u, 3u, 3u, 3u, 4u, 3u },
};

#endif /* FL4_DATA_H */
