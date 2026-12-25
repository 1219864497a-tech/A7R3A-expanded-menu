/* Pure-Chinese display aliases for the bundled LUT packs and their looks.
 *
 * Used only when a7r3_lut_get_name_lang() == A7R3_LUT_NAME_LANG_PURE_ZH
 * (the "纯中文" menu choice).  The default mode is the original upstream
 * English name.  These are display strings only: the .bin files, IDs, CRC,
 * kernel catalog and LUT behavior are untouched.
 *
 * Keys are case-insensitive ASCII; pack keys are the short pack name from
 * pack_short_name() ("a7r3_looks_kodak.bin" -> "kodak").  Look keys are the
 * original upstream display name stored at entry offset 32.
 * Unknown names fall back to the original text in both modes.
 *
 * Pure Chinese here means: no Latin letters or English abbreviations.
 * Arabic digits are kept where they are the model number (e.g. 400 / 2383).
 * Every value is <= 31 UTF-8 bytes and <= 22 display columns so it fits the
 * 32-byte label buffers and the native option row like the longest original.
 */
#ifndef A7R3_LUT_ZH_NAMES_H
#define A7R3_LUT_ZH_NAMES_H

struct lut_zh_alias {
    const char *en;
    const char *zh;
};

/* Pack list names (g_pack_name) in pure-Chinese mode. */
static const struct lut_zh_alias a7r3_lut_pack_zh_aliases[] = {
    { "kodak",                    "柯达" },
    { "fuji",                     "富士" },
    { "leica",                    "徕卡" },
    { "sony",                     "索尼" },
    { "ricoh",                    "理光" },
    { "panasonic-s5m2-classic",   "松下五系二代经典" },
};

/* Look list names (g_look_names), keyed by the original upstream display name.
 * Latin model names are translated or described in Chinese (for example
 * Portra -> 波特拉, HC+ -> 超高对比, ZV-1 II -> 二代) so this mode contains no
 * English words or abbreviations.  Keep the keys exactly equal to the names
 * in the bundled lut binaries; tests/test_lut_zh_names.py checks full
 * coverage. */
static const struct lut_zh_alias a7r3_lut_look_zh_aliases[] = {
    /* Kodak (15) */
    { "Kodak Portra 160",       "柯达 波特拉160" },
    { "Kodak Portra 400",       "柯达 波特拉400" },
    { "Kodak Portra 800",       "柯达 波特拉800" },
    { "Kodak Gold 200",         "柯达 金200" },
    { "Kodak Ektar 100",        "柯达 艾克塔100" },
    { "Kodak UltraMax 400",     "柯达 全能400" },
    { "Kodak ColorPlus 200",    "柯达 彩加200" },
    { "Kodak Ektachrome E100",  "柯达 反转片100" },
    { "Kodak 2383",             "柯达 电影正片2383" },
    { "Kodak Tri-X 400",        "柯达 经典黑白400" },
    { "Kodak T-Max 100",        "柯达 细腻黑白100" },
    { "Kodak T-Max 400",        "柯达 均衡黑白400" },
    { "Kodak T-Max P3200",      "柯达 高感黑白3200" },
    { "Kodak Double-X",         "柯达 电影黑白" },
    { "CineStill 800T",         "电影卷800灯光片" },

    /* Fujifilm (12) - Chinese film-simulation descriptors. */
    { "Classic Chrome",         "富士 经典正片" },
    { "Classic Neg.",           "富士 经典负片" },
    { "Nostalgic Neg.",         "富士 怀旧负片" },
    { "Astia",                  "富士 柔和" },
    { "Velvia",                 "富士 鲜艳" },
    { "PRO Neg. Hi",            "富士 专业负片高反差" },
    { "PRO Neg. Std",           "富士 专业负片标准" },
    { "Provia",                 "富士 标准" },
    { "Reala Ace",              "富士 真实色彩" },
    { "Eterna",                 "富士 影院" },
    { "Eterna Bleach Bypass",   "富士 漂白效果" },
    { "Acros",                  "富士 黑白" },

    /* Leica (12) - M generation and compact line written in Chinese. */
    { "Leica M9 Standard",          "徕卡 九代标准" },
    { "Leica M9 Embedded",          "徕卡 九代内嵌" },
    { "Leica M10-R Standard",       "徕卡 十代高像素标准" },
    { "Leica M8 Standard",          "徕卡 八代标准" },
    { "D-Lux 7 Standard",           "徕卡 便携七型标准" },
    { "D-Lux 7 Natural",            "徕卡 便携七型自然" },
    { "D-Lux 7 Portrait",           "徕卡 便携七型人像" },
    { "D-Lux 7 Vivid",              "徕卡 便携七型鲜艳" },
    { "D-Lux 7 Scenery",            "徕卡 便携七型风景" },
    { "D-Lux 7 Monochrome",         "徕卡 便携七型黑白" },
    { "D-Lux 7 Monochrome HC",      "徕卡 便携七型高对比" },
    { "D-Lux 7 Monochrome HC+",     "徕卡 便携七型超高对比" },

    /* Panasonic Lumix S5M2 (5) */
    { "Lumix Standard",         "松下 标准" },
    { "Lumix L.Classic Neo",    "松下 经典怀旧" },
    { "Lumix Cinelike D2",      "松下 影院动态" },
    { "Lumix Cinelike V2",      "松下 影院鲜明" },
    { "Lumix Vivid",            "松下 鲜明" },

    /* Ricoh GR (6) */
    { "GR Positive Film",       "理光 正片" },
    { "GR Negative Film",       "理光 负片" },
    { "GR Standard",            "理光 标准" },
    { "GR Vivid",               "理光 鲜艳" },
    { "GR Monotone",            "理光 单色" },
    { "GR Soft Monotone",       "理光 柔和单色" },

    /* Sony ZV-1 II Creative Looks (10) - acronyms expanded in Chinese. */
    { "ZV-1 II ST",             "索尼 二代标准" },
    { "PT",                     "索尼 二代人像" },
    { "NT",                     "索尼 二代中性" },
    { "VV",                     "索尼 二代鲜明" },
    { "VV2",                    "索尼 二代鲜明二" },
    { "FL",                     "索尼 二代胶片" },
    { "IN",                     "索尼 二代哑光" },
    { "SH",                     "索尼 二代柔和高调" },
    { "FL2",                    "索尼 二代胶片二" },
    { "FL3",                    "索尼 二代胶片三" },
};

#endif /* A7R3_LUT_ZH_NAMES_H */
