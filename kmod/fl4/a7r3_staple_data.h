/*
 * A7R3A (ILCE-7RM3A fw1.00) BT -> STAPLE tracking AF, pure-RAM.
 *
 * 由 Kevin2651486613/a7r3-ram-extension-menu 分支 feat/native-tab7-a1
 * 的 src/kmod/a7r3_staple_data.h 移植：只把 A7R3 v3.10 地址换算成
 * A7R3A 地址（代码区 +0xEF54，逐字节验证），逻辑与安全设计保持原样。
 * 上游本体为 GPL-3.0；本文件按 GPL-3.0 使用。
 *
 * 生成文件，勿手改。重新生成：python offline/gen_header.py
 */
#ifndef A7R3_STAPLE_DATA_H
#define A7R3_STAPLE_DATA_H

#include <stdint.h>

/* ---- 代码/常量地址（R3A）---- */
#define A7R3_STAPLE_FEAT_VA            0x63b12b24u /* 功能钩子入口（16B） */
#define A7R3_STAPLE_FEAT_LEN           16u
#define A7R3_STAPLE_FEAT_RET_VA        0x63b12b35u /* Thumb: 钩子口+0x10|1 */

/* ---- 宿主对象（= 固件自己的静态对象，不是 scratch）---- */
/* 这组地址由固件自身代码交叉验证得到，与 Kevin 的 R3 布局逐项同构：
 *   guard  = 从 ldr r7,[pc,#0xec]; add r7,pc (0x63B1278E/0x63B12798) 解出
 *   face   = 0x643C8820 - 0x28 = guard + 0x28（BT 路径 ctor 参数与绑定目标一致）
 *   animal = 0x643C882C（STAPLE 路径绑定目标，与 face 间距 0x0C）
 * R3: guard/face/animal = 0x643AEE28/50/5C，间距同样是 0x28 与 0x0C。 */
#define A7R3_STAPLE_FACE_FEAT_GUARD_VA 0x643c87f8u
#define A7R3_STAPLE_FACE_FEAT_OBJ_VA   0x643c8820u
#define A7R3_STAPLE_FACE_FEAT_CTOR_VA  0x63b125f9u /* FeatureMonObjForFace ctor, Thumb */
#define A7R3_STAPLE_ANIM_FEAT_OBJ_VA   0x643c882cu
#define A7R3_STAPLE_HOST_SPAN          0x38u

/* 宿主身份常量：ctor 写入的是 GOT[vtable]+8。
 *   FeatureMonObjForAnimal vtable = 0x646B4480  ->  vptr = 0x646B4488
 *   FeatureMonObjForFace   vtable = 0x646B4490  ->  vptr = 0x646B4498 */
#define A7R3_STAPLE_ANIM_VPTR_EXPECT   0x646B4488u
#define A7R3_STAPLE_FACE_VPTR_EXPECT   0x646B4498u

/* 写入通道：模块在 init 时把 probe_kernel_write 指进来；为空则退回直接写。 */
extern long (*a7r3_staple_pw)(void *, const void *, unsigned long);

/* 站点 11-13：尚未启用（待研究，站点表只含已确认的 10 处）。
 */
#define A7R3_STAPLE_SITE_COUNT         10u

typedef struct {
    uint32_t addr;
    uint8_t  len;
    uint8_t  orig[8];
    uint8_t  patch[8];
} A7r3StapleSite;

static const unsigned char A7R3_STAPLE_FEAT_ORIG[A7R3_STAPLE_FEAT_LEN] = {
    0x27, 0x4B, 0x68, 0x46, 0xB5, 0xF8, 0xEE, 0x20, 0x7B, 0x44, 0xC4, 0xF8, 0x44, 0x31, 0x9A, 0x80
};

static const A7r3StapleSite A7R3_STAPLE_SITES[A7R3_STAPLE_SITE_COUNT] = {
    /* 1. StartMonObject_BT dispatch bl->STAPLE */
    { 0x63b13858u, 4u, { 0xFE, 0xF7, 0xDE, 0xFE },
                  { 0xFF, 0xF7, 0x2C, 0xF8 } },
    /* 2. ExecApiStartTrackInit_BT prologue -> b STAPLE */
    { 0x63b16060u, 2u, { 0xF0, 0xB5 },
                  { 0x8E, 0xE7 } },
    /* 3. CancelTracking ev=7/#234 -> ev=10/#236 */
    { 0x63b157b2u, 8u, { 0x07, 0x33, 0x43, 0x70, 0xB4, 0xF8, 0xEA, 0x40 },
                  { 0x0A, 0x33, 0x43, 0x70, 0xB4, 0xF8, 0xEC, 0x40 } },
    /* 4. ExecApiTouch [r5,#234] -> #236 */
    { 0x63b16288u, 4u, { 0xB5, 0xF8, 0xEA, 0x20 },
                  { 0xB5, 0xF8, 0xEC, 0x20 } },
    /* 5. FeatureTouch s1 movs r2,#4 -> #6 */
    { 0x63b1bd6cu, 2u, { 0x04, 0x22 },
                  { 0x06, 0x22 } },
    /* 6. FeatureTouch s2 adds r3,#5 -> #7 */
    { 0x63b1bdceu, 2u, { 0x05, 0x33 },
                  { 0x07, 0x33 } },
    /* 7. StartMonFace [r5,#234] -> #236 */
    { 0x63b1346eu, 4u, { 0xB5, 0xF8, 0xEA, 0x20 },
                  { 0xB5, 0xF8, 0xEC, 0x20 } },
    /* 8. FeatureMonFace s1 movs r3,#6 -> #8 */
    { 0x63b1b662u, 2u, { 0x06, 0x23 },
                  { 0x08, 0x23 } },
    /* 9. ExecApiReInit [r5,#234] -> #236 */
    { 0x63b1660au, 4u, { 0xB5, 0xF8, 0xEA, 0x20 },
                  { 0xB5, 0xF8, 0xEC, 0x20 } },
    /* 10. FeatureReInit s2 adds r3,#4 -> #6 */
    { 0x63b1c688u, 2u, { 0x04, 0x33 },
                  { 0x06, 0x33 } },
};

/* 站点 2 是「改 BT 派发函数序言」而不是改 API 表：
 * 表在 .data，休眠恢复时会被固件重新初始化，改表会退回 BT 造成混合态。
 * 站点 2 的 b 目标是 StartMonObject_STAPLE 派发入口，站点 1 的 BL 目标是
 * StartMonObject_STAPLE 本体，两者供参考/断言。 */
#define A7R3_STAPLE_START_OBJ_BT       0x63b12618u
#define A7R3_STAPLE_START_OBJ_STAPLE   0x63b128b4u

static inline int a7r3_staple_bytes_eq(const unsigned char *a,
                                       const unsigned char *b,
                                       unsigned int n)
{
    unsigned int i;
    for (i = 0u; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static inline int a7r3_staple_write_bytes(uint32_t addr, const unsigned char *src, unsigned int n)
{
    /* Never fall back to a raw store after probe_kernel_write refused a
     * page: that turns a safe failure into a possible kernel oops. */
    if (a7r3_staple_pw == 0)
        return -1;
    return (int)a7r3_staple_pw((void *)(uintptr_t)addr, src, (unsigned long)n);
}

static inline void a7r3_staple_build_feat_patch(unsigned char out[A7R3_STAPLE_FEAT_LEN],
                                                uint32_t target)
{
    uint16_t lo = (uint16_t)target;
    uint16_t hi = (uint16_t)(target >> 16);
    unsigned imm4, i, imm3, imm8;
    uint16_t mw1, mw2, mt1, mt2;

    imm4 = (lo >> 12) & 0xfu; i = (lo >> 11) & 1u; imm3 = (lo >> 8) & 7u; imm8 = lo & 0xffu;
    mw1 = (uint16_t)(0xf240u | (i << 10) | imm4);
    mw2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    imm4 = (hi >> 12) & 0xfu; i = (hi >> 11) & 1u; imm3 = (hi >> 8) & 7u; imm8 = hi & 0xffu;
    mt1 = (uint16_t)(0xf2c0u | (i << 10) | imm4);
    mt2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);

    out[0]  = (unsigned char)mw1; out[1]  = (unsigned char)(mw1 >> 8);
    out[2]  = (unsigned char)mw2; out[3]  = (unsigned char)(mw2 >> 8);
    out[4]  = (unsigned char)mt1; out[5]  = (unsigned char)(mt1 >> 8);
    out[6]  = (unsigned char)mt2; out[7]  = (unsigned char)(mt2 >> 8);
    out[8]  = 0x60u; out[9]  = 0x47u; /* bx r12 */
    out[10] = 0x00u; out[11] = 0xbfu; /* nop */
    out[12] = 0x00u; out[13] = 0xbfu; /* nop */
    out[14] = 0x00u; out[15] = 0xbfu; /* nop */
}

static inline void a7r3_staple_flush_caches(void)
{
    unsigned int i;
    unsigned long a0, a1;

    for (i = 0u; i < A7R3_STAPLE_SITE_COUNT; i++) {
        a0 = (unsigned long)A7R3_STAPLE_SITES[i].addr & ~31ul;
        a1 = (unsigned long)(A7R3_STAPLE_SITES[i].addr + A7R3_STAPLE_SITES[i].len - 1u) & ~31ul;
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a0) : "memory");
        if (a1 != a0)
            __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a1) : "memory");
    }
    /* 站点 2 现在是代码（改序言），不再有单独的 .data 行需要冲洗 */
    a0 = (unsigned long)A7R3_STAPLE_FEAT_VA & ~31ul;
    a1 = (unsigned long)(A7R3_STAPLE_FEAT_VA + A7R3_STAPLE_FEAT_LEN - 1u) & ~31ul;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a0) : "memory");
    if (a1 != a0)
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a1) : "memory");

    __asm__ volatile(".inst 0xf57ff04f" ::: "memory"); /* dsb */
    __asm__ volatile("mcr p15, 0, %0, c7, c1, 0" :: "r"(0) : "memory"); /* ICIALLUIS */
    __asm__ volatile(".inst 0xf57ff04f\n\t.inst 0xf57ff06f" ::: "memory"); /* dsb; isb */
}

/* 与上游一致：**不做**"宿主是否就绪"的前置判断。
 * guard 只在功能钩子里用于人脸对象的惰性构造；animal 对象的 vptr 冷启动后可能
 * 还是 0（等固件初始化动物特性时才构造），把它当切换前置条件会让 STAPLE 开不了。 */

static inline int a7r3_staple_probe_live(const unsigned char feat_patch[A7R3_STAPLE_FEAT_LEN])
{
    unsigned int i;
    int all_orig = 1;
    int all_patch = 1;

    for (i = 0u; i < A7R3_STAPLE_SITE_COUNT; i++) {
        const unsigned char *live = (const unsigned char *)(uintptr_t)A7R3_STAPLE_SITES[i].addr;
        if (!a7r3_staple_bytes_eq(live, A7R3_STAPLE_SITES[i].orig, A7R3_STAPLE_SITES[i].len))
            all_orig = 0;
        if (!a7r3_staple_bytes_eq(live, A7R3_STAPLE_SITES[i].patch, A7R3_STAPLE_SITES[i].len))
            all_patch = 0;
    }
    {
        const unsigned char *feat_live = (const unsigned char *)(uintptr_t)A7R3_STAPLE_FEAT_VA;
        if (!a7r3_staple_bytes_eq(feat_live, A7R3_STAPLE_FEAT_ORIG, A7R3_STAPLE_FEAT_LEN))
            all_orig = 0;
        if (!a7r3_staple_bytes_eq(feat_live, feat_patch, A7R3_STAPLE_FEAT_LEN))
            all_patch = 0;
    }

    if (all_orig)
        return 0;
    if (all_patch)
        return 1;
    return -22;
}

static inline int a7r3_staple_write_all_raw(const unsigned char feat_patch[A7R3_STAPLE_FEAT_LEN],
                                            int enable)
{
    unsigned int i;
    int failed = 0;
    for (i = 0u; i < A7R3_STAPLE_SITE_COUNT; i++) {
        const unsigned char *src = enable ? A7R3_STAPLE_SITES[i].patch : A7R3_STAPLE_SITES[i].orig;
        if (a7r3_staple_write_bytes(A7R3_STAPLE_SITES[i].addr, src, A7R3_STAPLE_SITES[i].len) != 0)
            failed = -5;
    }
    if (a7r3_staple_write_bytes(A7R3_STAPLE_FEAT_VA,
                                enable ? feat_patch : A7R3_STAPLE_FEAT_ORIG,
                                A7R3_STAPLE_FEAT_LEN) != 0)
        failed = -5;
    return failed;
}

/* 与上游同名同义：只看 10 个代码站点 + 16B 钩子是否同处一个已知状态。 */
static inline int a7r3_staple_probe_all(const unsigned char feat_patch[A7R3_STAPLE_FEAT_LEN])
{
    return a7r3_staple_probe_live(feat_patch);
}

/*
 * True when every byte of every code site and the feature hook is one of the
 * two known bytes at that exact offset (original or patched).  A probe write
 * can fail after copying only a prefix of a multi-byte site, so comparing
 * whole sites would classify that recoverable state as a foreign image.
 * Any third byte value still makes the image unknown and stay refused.
 */
static inline int a7r3_staple_all_known(const unsigned char feat_patch[A7R3_STAPLE_FEAT_LEN])
{
    unsigned int i, j;

    for (i = 0u; i < A7R3_STAPLE_SITE_COUNT; i++) {
        const unsigned char *live = (const unsigned char *)(uintptr_t)A7R3_STAPLE_SITES[i].addr;
        for (j = 0u; j < A7R3_STAPLE_SITES[i].len; j++) {
            unsigned char v = live[j];
            if (v != A7R3_STAPLE_SITES[i].orig[j] &&
                v != A7R3_STAPLE_SITES[i].patch[j])
                return 0;
        }
    }
    {
        const unsigned char *feat_live = (const unsigned char *)(uintptr_t)A7R3_STAPLE_FEAT_VA;
        for (j = 0u; j < A7R3_STAPLE_FEAT_LEN; j++) {
            unsigned char v = feat_live[j];
            if (v != A7R3_STAPLE_FEAT_ORIG[j] && v != feat_patch[j])
                return 0;
        }
    }
    return 1;
}

static inline int a7r3_staple_apply_all(const unsigned char feat_patch[A7R3_STAPLE_FEAT_LEN],
                                        int enable)
{
    int cur = a7r3_staple_probe_all(feat_patch);
    int want = enable ? 1 : 0;

    if (cur < 0)
        return cur;
    if (cur == want)
        return 0;

    if (a7r3_staple_write_all_raw(feat_patch, want) != 0) {
        a7r3_staple_write_all_raw(feat_patch, cur);
        a7r3_staple_flush_caches();
        return -5;
    }
    a7r3_staple_flush_caches();
    if (a7r3_staple_probe_all(feat_patch) != want) {
        a7r3_staple_write_all_raw(feat_patch, cur);
        a7r3_staple_flush_caches();
        return -5;
    }
    return 0;
}

static inline void a7r3_staple_bind_feature_c(uint32_t fc_top,
                                              uint32_t msg,
                                              volatile uint32_t *human_hits,
                                              volatile uint32_t *animal_hits)
{
    uint8_t is_animal = *(const volatile uint8_t *)(uintptr_t)(fc_top + 258u);
    if (is_animal == 0u) {
        uint32_t guard = *(const volatile uint32_t *)(uintptr_t)A7R3_STAPLE_FACE_FEAT_GUARD_VA;
        if ((guard & 1u) == 0u) {
            ((void (*)(uint32_t))(uintptr_t)A7R3_STAPLE_FACE_FEAT_CTOR_VA)(A7R3_STAPLE_FACE_FEAT_OBJ_VA);
            *(volatile uint32_t *)(uintptr_t)A7R3_STAPLE_FACE_FEAT_GUARD_VA = 1u;
        }
        *(volatile uint16_t *)(uintptr_t)(A7R3_STAPLE_FACE_FEAT_OBJ_VA + 4u) =
            *(const volatile uint16_t *)(uintptr_t)(fc_top + 232u);
        *(volatile uint32_t *)(uintptr_t)(A7R3_STAPLE_FACE_FEAT_OBJ_VA + 8u) =
            *(const volatile uint32_t *)(uintptr_t)(fc_top + 628u);
        *(volatile uint32_t *)(uintptr_t)(msg + 324u) = A7R3_STAPLE_FACE_FEAT_OBJ_VA;
        (*human_hits)++;
    } else {
        *(volatile uint16_t *)(uintptr_t)(A7R3_STAPLE_ANIM_FEAT_OBJ_VA + 4u) =
            *(const volatile uint16_t *)(uintptr_t)(fc_top + 238u);
        *(volatile uint32_t *)(uintptr_t)(msg + 324u) = A7R3_STAPLE_ANIM_FEAT_OBJ_VA;
        (*animal_hits)++;
    }
}

#endif /* A7R3_STAPLE_DATA_H */
