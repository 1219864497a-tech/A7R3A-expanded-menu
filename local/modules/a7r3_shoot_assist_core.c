#include "a7r3_shoot_assist_core.h"

/* ---------------------------------------------------------------- constants */

/* DOF phase constants (100 ms base tick, ported from camera-verified A7R3 ds_*). */
#define DS_PHASE_IDLE        0u
#define DS_PHASE_WAIT_MENU   1u
#define DS_PHASE_SHOOT_S1    2u
#define DS_PHASE_SHOOT_S2    3u
#define DS_PHASE_SHOOT_REL   4u
#define DS_PHASE_LEG_DECIDE  5u
#define DS_PHASE_ARM_CENTER  7u
#define DS_PHASE_MOVE_POLL  10u
#define DS_PHASE_RETURN_POS 11u

#define DS_NEAR_ARG2         0
#define DS_FAR_ARG2          1
#define DS_DEADBAND          1
#define DS_POLL_MAX          12u      /* 1.2 s max settle wait per SWH call */
#define DS_OPENLOOP_TICKS    8u       /* fallback wait if dist readback < 0 */
#define DS_WALL_TICKS        6u       /* 0.6 s unchanged => at focus limit */
#define DS_WAIT2_TICKS       2u       /* post-settle margin before S1 */
#define DS_S1_TICKS          2u       /* S1 -> S2 lead time */
#define DS_S2_TICKS          5u       /* S2 hold window */

/* FMEM tuning */
#define FMEM_MAX_STEPS       25u

/* Timed BULB sub-states */
enum {
    TB_ST_IDLE = 0,
    TB_ST_EXIT_MENU = 1,
    TB_ST_PRE_FRAME = 2,
    TB_ST_TRIG_S2 = 3,
    TB_ST_EXPOSING = 4,
    TB_ST_S1_RELEASE = 5,
    TB_ST_POST_SHOT = 6,
    TB_ST_GAP = 7
};

/* Bracketing (EV / LUT) sub-states (native 20 ms tick). */
enum {
    BRK_ST_IDLE = 0,
    BRK_ST_EXIT_MENU = 1,
    BRK_ST_APPLY = 2,
    BRK_ST_SETTLE = 3,
    BRK_ST_TRIG_S2 = 4,
    BRK_ST_HOLD = 5,
    BRK_ST_S1_RELEASE = 6,
    BRK_ST_POST_SHOT = 7,
    BRK_ST_GAP = 8
};

/* Interval timer (timelapse) sub-states (native 20 ms tick). */
enum {
    IVL_ST_IDLE = 0,
    IVL_ST_EXIT_MENU = 1,
    IVL_ST_PRE = 2,
    IVL_ST_TRIG_S2 = 3,
    IVL_ST_EXP = 4,
    IVL_ST_S1_REL = 5,
    IVL_ST_POST_SHOT = 6,
    IVL_ST_GAP = 7
};

/* ---------------------------------------------------------------- helpers */

static void s_cat(char *dst, unsigned cap, unsigned *pos, const char *src)
{
    while (src && *src && *pos + 1u < cap)
        dst[(*pos)++] = *src++;
    if (cap)
        dst[*pos < cap ? *pos : cap - 1u] = '\0';
}

static void s_u32(char *dst, unsigned cap, unsigned *pos, unsigned v)
{
    char tmp[10];
    unsigned n = 0u, i;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 10u);
    for (i = 0u; i < n && *pos + 1u < cap; i++)
        dst[(*pos)++] = tmp[n - 1u - i];
    if (cap)
        dst[*pos < cap ? *pos : cap - 1u] = '\0';
}

static void msg_set(struct sa_core *c, const char *s)
{
    unsigned p = 0u;
    if (!c || !s)
        return;
    s_cat(c->msg, (unsigned)sizeof(c->msg), &p, s);
}

static void log_ev(struct sa_core *c, const char *tag, uint32_t a, uint32_t b, uint32_t d)
{
    if (c->ops.log_event)
        c->ops.log_event(c->ops.ctx, tag, a, b, d);
}

static int key_send(struct sa_core *c, uint32_t code, uint32_t st)
{
    if (!c->ops.send_key)
        return -1;
    return c->ops.send_key(c->ops.ctx, code, st);
}

static int cap_cs(struct sa_core *c)
{
    if (!c->ops.capture_status)
        return 0;
    return c->ops.capture_status(c->ops.ctx);
}

static int cur_dist(struct sa_core *c)
{
    if (!c->ops.focus_dist)
        return -1;
    return c->ops.focus_dist(c->ops.ctx);
}

static int exp_mode(struct sa_core *c)
{
    if (!c->ops.exposure_mode)
        return -1;
    return c->ops.exposure_mode(c->ops.ctx);
}

static void release_all_keys(struct sa_core *c)
{
    key_send(c, SA_KEY_BLE_S2, 0u);
    key_send(c, SA_KEY_BLE_S1, 0u);
}

/* Save focus mode (17) and MF-assist magnification (240), switch to MF + no zoom. */
static int pm_save_and_mf(struct sa_core *c, int *saved_flag, int *mf0, int *ma0)
{
    int v_mf = 0, v_ma = 0;
    if (*saved_flag)
        return 1;
    if (!c->ops.pm_get || !c->ops.pm_set)
        return 0;
    if (!c->ops.pm_get(c->ops.ctx, SA_PM_FOCUS_MODE, &v_mf))
        return 0;
    if (!c->ops.pm_get(c->ops.ctx, SA_PM_MF_ASSIST, &v_ma))
        return 0;
    *mf0 = v_mf;
    *ma0 = v_ma;
    *saved_flag = 1;
    c->ops.pm_set(c->ops.ctx, SA_PM_FOCUS_MODE, SA_PM_VALUE_MF);
    c->ops.pm_set(c->ops.ctx, SA_PM_MF_ASSIST, 0);
    return 1;
}

static void pm_restore_saved(struct sa_core *c, int *saved_flag, int mf0, int ma0)
{
    if (!*saved_flag)
        return;
    *saved_flag = 0;
    if (c->ops.pm_set) {
        c->ops.pm_set(c->ops.ctx, SA_PM_FOCUS_MODE, mf0);
        c->ops.pm_set(c->ops.ctx, SA_PM_MF_ASSIST, ma0);
    }
}

/* Dedicated MF lock for TB frames 2+ (separate slot from DOF / FMEM save). */
static void tb_mf_lock(struct sa_core *c)
{
    int v = 0;
    if (c->tb_mf_saved || !c->ops.pm_get || !c->ops.pm_set)
        return;
    if (c->ops.pm_get(c->ops.ctx, SA_PM_FOCUS_MODE, &v)) {
        c->tb_mf0 = v;
        c->tb_mf_saved = 1u;
        if (v != SA_PM_VALUE_MF)
            c->ops.pm_set(c->ops.ctx, SA_PM_FOCUS_MODE, SA_PM_VALUE_MF);
    }
}

static void tb_mf_unlock(struct sa_core *c)
{
    if (!c->tb_mf_saved)
        return;
    c->tb_mf_saved = 0u;
    if (c->ops.pm_set && c->tb_mf0 != SA_PM_VALUE_MF)
        c->ops.pm_set(c->ops.ctx, SA_PM_FOCUS_MODE, c->tb_mf0);
}

/* ---------------------------------------------------------------- tables */

unsigned sa_tb_preset_seconds(unsigned opt)
{
    static const unsigned p[TB_PRESET_COUNT] = {
        5u, 10u, 15u, 20u, 30u, 45u, 60u, 90u, 120u, 180u, 240u, 300u
    };
    if (opt < 1u || opt > TB_PRESET_COUNT)
        return 0u;
    return p[opt - 1u];
}

unsigned sa_tb_custom_seconds(unsigned idx)
{
    static const unsigned cs[TB_CUSTOM_COUNT] = {
        1u, 2u, 3u, 4u, 5u, 6u, 8u, 10u, 12u, 15u,
        20u, 25u, 30u, 35u, 40u, 45u, 50u, 60u, 75u, 90u,
        105u, 120u, 150u, 180u, 210u, 240u, 270u, 300u, 360u, 420u,
        480u, 540u, 600u
    };
    if (idx >= TB_CUSTOM_COUNT)
        return 0u;
    return cs[idx];
}

unsigned sa_tb_resolve_seconds(const struct sa_core *c, unsigned opt)
{
    if (opt == SA_TB_OPT_CUSTOM)
        return c ? sa_tb_custom_seconds(c->tb_custom_idx) : 0u;
    return sa_tb_preset_seconds(opt);
}

unsigned sa_tb_frame_seconds(unsigned base_sec, unsigned step)
{
    unsigned s = base_sec;
    if (step == 0u)
        s = (base_sec + 2u) / 4u;   /* T/4 rounded, same rule as reference */
    else if (step == 2u)
        s = base_sec * 4u;
    if (s < TB_CUSTOM_MIN)
        s = TB_CUSTOM_MIN;
    if (s > TB_CUSTOM_MAX)
        s = TB_CUSTOM_MAX;
    return s;
}

unsigned sa_brk_ev_count(unsigned opt)
{
    static const unsigned n[SA_BRK_EV_NUM_OPT_COUNT] = { 3u, 5u, 7u };
    return opt < SA_BRK_EV_NUM_OPT_COUNT ? n[opt] : 0u;
}

unsigned sa_brk_lut_count(unsigned opt)
{
    static const unsigned n[SA_BRK_LUT_NUM_OPT_COUNT] = { 2u, 3u, 4u, 6u };
    return opt < SA_BRK_LUT_NUM_OPT_COUNT ? n[opt] : 0u;
}

int sa_brk_ev_step_ticks(unsigned step_opt, int step_type)
{
    (void)step_type;   /* step counts are in native EV ticks (1/3 or 1/2 EV each) */
    if (step_opt >= SA_BRK_STEP_OPT_COUNT)
        return 1;
    return (int)(step_opt + 1u);
}

int sa_brk_ev_target(int ev0, unsigned shot_idx, unsigned count, int step_ticks, int lim)
{
    int r, off, t;
    if (lim <= 0)
        lim = 15;
    if (count == 0u)
        return ev0;
    if (step_ticks < 1)
        step_ticks = 1;
    r = (int)(count / 2u);
    off = (int)shot_idx - r;
    t = ev0 + off * step_ticks;
    if (t < -lim)
        t = -lim;
    else if (t > lim)
        t = lim;
    return t;
}

unsigned sa_ivl_count(unsigned opt)
{
    static const unsigned n[SA_IVL_COUNT_OPT_COUNT] = {
        10u, 30u, 60u, 100u, 200u, 300u, 500u
    };
    return opt < SA_IVL_COUNT_OPT_COUNT ? n[opt] : 0u;
}

unsigned sa_ivl_sec_value(unsigned opt)
{
    static const unsigned s[SA_IVL_SEC_OPT_COUNT] = {
        0u, 1u, 2u, 3u, 5u, 8u, 10u, 15u, 20u, 30u, 60u
    };
    return opt < SA_IVL_SEC_OPT_COUNT ? s[opt] : 0u;
}

unsigned sa_ivl_gap_ms(unsigned opt)
{
    static const unsigned g[SA_IVL_GAP_OPT_COUNT] = {
        1000u, 2000u, 3000u, 5000u, 10000u, 15000u, 30000u
    };
    return opt < SA_IVL_GAP_OPT_COUNT ? g[opt] : 2000u;
}

static int ev_lim_for(struct sa_core *c)
{
    if (!c->ops.ev_step_type)
        return 15;
    return c->ops.ev_step_type(c->ops.ctx) == 3 ? 10 : 15;
}

static unsigned ds_cur_arg1(const struct sa_core *c)
{
    if (c->step_opt == 0u)
        return 2u;
    if (c->step_opt == 2u)
        return 5u;
    return 3u;
}

/* =========================================================================
 * TIMED BULB (pure software BLE shutter hold + release; NO /dev/mem patching)
 * ========================================================================= */

static void tb_finish(struct sa_core *c, int code, const char *text)
{
    release_all_keys(c);
    tb_mf_unlock(c);
    if (c->pm_saved)
        pm_restore_saved(c, &c->pm_saved, c->pm_mf0, c->pm_ma0);
    c->job = SA_JOB_NONE;
    c->tb_state = TB_ST_IDLE;
    c->req_tb_abort = 0;
    c->last_result_code = code;
    if (text)
        msg_set(c, text);
    log_ev(c, "SATB_END", (uint32_t)code, c->tb_step, c->tb_cur_sec);
}

static int tb_start_request(struct sa_core *c, unsigned opt)
{
    unsigned base = sa_tb_resolve_seconds(c, opt);
    int em;
    if (!opt)
        return 1;
    if (c->removed || !c->ready_basic) {
        msg_set(c, "定时B门接口未就绪");
        c->last_result_code = SA_RES_NOT_READY;
        return 0;
    }
    if (c->job != SA_JOB_NONE || c->fmem_on) {
        msg_set(c, "有拍摄任务进行中，请先停止");
        c->last_result_code = SA_RES_BUSY;
        return 0;
    }
    if (c->ops.other_overlay_busy && c->ops.other_overlay_busy(c->ops.ctx)) {
        msg_set(c, "请先关闭 LUT 浮窗或校色视图");
        c->last_result_code = SA_RES_OTHER_OVERLAY;
        return 0;
    }
    if (!base) {
        msg_set(c, "无效的曝光秒数");
        c->last_result_code = SA_RES_BAD_MODE;
        return 0;
    }
    em = exp_mode(c);
    if (em >= 0 && em != 4) {
        msg_set(c, "请先将曝光模式设为 M 档、快门设为 BULB");
        c->last_result_code = SA_RES_BAD_MODE;
        log_ev(c, "SABADEM", (uint32_t)em, 0u, 0u);
        return 0;
    }
    c->job = SA_JOB_TB;
    c->job_t0 = c->last_now_ms;
    c->tb_state = TB_ST_EXIT_MENU;
    c->tb_base_sec = base;
    c->tb_step = 0u;
    c->tb_cur_sec = (c->tb_mode == TB_MODE_HDR3) ? sa_tb_frame_seconds(base, 0u) : base;
    c->tb_sec_opt = (int)opt;
    c->tb_idle_checks = 0u;
    c->tb_rel_retry_done = 0u;
    c->tb_busy_seen = 0u;
    c->req_tb_abort = 0;
    c->last_result_code = SA_RES_NONE;
    c->exit_sm_active = 0;
    if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx) && c->ops.menu_exit_begin) {
        c->ops.menu_exit_begin(c->ops.ctx);
        c->exit_sm_active = 1;
    }
    msg_set(c, "定时B门启动中...");
    log_ev(c, "SATB_GO", base, (uint32_t)c->tb_mode, c->tb_cur_sec);
    return 1;
}

static void tb_tick(struct sa_core *c, uint32_t now_ms)
{
    switch (c->tb_state) {
    case TB_ST_EXIT_MENU:
        if (c->req_tb_abort) {
            tb_finish(c, SA_RES_ABORT_USER, "已取消定时B门");
            return;
        }
        if (c->ops.menu_exit_step && c->exit_sm_active)
            (void)c->ops.menu_exit_step(c->ops.ctx, now_ms);
        if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx)) {
            if ((uint32_t)(now_ms - c->job_t0) >= 8000u)
                tb_finish(c, SA_RES_EXIT_MENU_FAIL, "退出菜单超时，已取消定时B门");
            return;
        }
        c->exit_sm_active = 0;
        c->job_t0 = now_ms;
        c->tb_state = TB_ST_PRE_FRAME;
        return;

    case TB_ST_PRE_FRAME: {
        int em = exp_mode(c);
        if (c->req_tb_abort) {
            tb_finish(c, SA_RES_ABORT_USER, "已停止定时B门");
            return;
        }
        if (em >= 0 && em != 4) {
            tb_finish(c, SA_RES_BAD_MODE, "已取消：请保持在 M 档 BULB");
            return;
        }
        c->tb_rel_retry_done = 0u;
        c->tb_busy_seen = 0u;
        c->tb_idle_checks = 0u;
        /* Frames 2/3 and star-trail lock focus in MF so AF-C cannot hunt. */
        if (c->tb_step > 0u || c->tb_mode == TB_MODE_STARTRAIL)
            tb_mf_lock(c);
        if (key_send(c, SA_KEY_BLE_S1, 1u) != 0) {
            tb_finish(c, SA_RES_DRIVE_ERR, "快门按键注入失败");
            return;
        }
        c->tb_phase_ms0 = now_ms;
        c->tb_state = TB_ST_TRIG_S2;
        return;
    }

    case TB_ST_TRIG_S2:
        if (c->req_tb_abort) {
            tb_finish(c, SA_RES_ABORT_USER, "已停止定时B门");
            return;
        }
        if ((uint32_t)(now_ms - c->tb_phase_ms0) >= 100u) {
            if (key_send(c, SA_KEY_BLE_S2, 1u) != 0) {
                tb_finish(c, SA_RES_DRIVE_ERR, "快门触发失败");
                return;
            }
            c->tb_start_ms = now_ms;
            c->tb_last_cs_check_ms = now_ms;
            c->tb_idle_checks = 0u;
            c->tb_phase_ms0 = now_ms;
            c->tb_state = TB_ST_EXPOSING;
            msg_set(c, "定时B门曝光中...");
            log_ev(c, "SATB_EXP", c->tb_cur_sec, c->tb_step, 0u);
        }
        return;

    case TB_ST_EXPOSING: {
        uint32_t held = (uint32_t)(now_ms - c->tb_start_ms);
        uint32_t target_ms = c->tb_cur_sec * 1000u;
        int abort_now = (c->req_tb_abort != 0) ||
                        (held > 900u && c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx));

        /* Hold S1+S2 down like a finger on the shutter button until target time. */
        if (held >= target_ms || abort_now) {
            if (abort_now)
                c->req_tb_abort = 1;   /* end sequence after this frame closes */
            key_send(c, SA_KEY_BLE_S2, 0u);
            c->tb_phase_ms0 = now_ms;
            c->tb_state = TB_ST_S1_RELEASE;
            if (abort_now)
                msg_set(c, "正在提前结束当前曝光...");
            return;
        }

        /* Non-BULB guard: poll captureStatus every 120 ms once shutter is open;
         * a true BULB frame never reports idle while held. 3 idle readings past
         * 1.2 s (consecutive or interleaved by burst shots) => shutter is NOT in
         * BULB (or auto-restarted in continuous drive); abort safely. */
        if (held >= 400u && (uint32_t)(now_ms - c->tb_last_cs_check_ms) >= 120u) {
            int cs;
            c->tb_last_cs_check_ms = now_ms;
            cs = cap_cs(c);
            if (cs != 0)
                c->tb_busy_seen = 1u;
            if (held >= 1200u && cs == 0) {
                c->tb_idle_checks++;
                if (c->tb_idle_checks >= 3u) {
                    log_ev(c, "SATB_NBULB", held, target_ms, 0u);
                    tb_finish(c, SA_RES_TB_NOT_BULB,
                              "曝光提前结束：请确认快门已设为 BULB");
                    return;
                }
            }
        }
        return;
    }

    case TB_ST_S1_RELEASE:
        if ((uint32_t)(now_ms - c->tb_phase_ms0) >= 60u) {
            key_send(c, SA_KEY_BLE_S1, 0u);
            c->tb_phase_ms0 = now_ms;
            c->tb_state = TB_ST_POST_SHOT;
        }
        return;

    case TB_ST_POST_SHOT: {
        uint32_t el = (uint32_t)(now_ms - c->tb_phase_ms0);
        uint32_t limit_ms = 3000u + c->tb_cur_sec * 1000u;
        int cs = cap_cs(c);
        int finished;
        if (cs != 0)
            c->tb_busy_seen = 1u;
        finished = c->tb_busy_seen ? (el >= 300u && cs == 0)
                                   : (el >= 1500u && cs == 0);
        if (finished) {
            if (c->req_tb_abort) {
                tb_finish(c, SA_RES_ABORT_USER, "已停止定时B门");
                return;
            }
            if (c->tb_mode == TB_MODE_SINGLE) {
                tb_finish(c, SA_RES_OK, "定时B门单张拍摄完成");
                return;
            }
            if (c->tb_mode == TB_MODE_HDR3) {
                c->tb_step++;
                if (c->tb_step >= 3u) {
                    tb_finish(c, SA_RES_OK, "HDR 3张完成 (T/4 / T / 4T)");
                    return;
                }
                c->tb_cur_sec = sa_tb_frame_seconds(c->tb_base_sec, c->tb_step);
                c->tb_gap_ms = 800u;
            } else {
                /* Star-trail: monotonic step index, 2 s interval gap. */
                c->tb_step++;
                c->tb_cur_sec = c->tb_base_sec;
                c->tb_gap_ms = 2000u;
            }
            c->job_t0 = now_ms;
            c->tb_phase_ms0 = now_ms;
            c->tb_state = TB_ST_GAP;
            return;
        }
        if (el >= limit_ms) {
            if (!c->tb_rel_retry_done) {
                c->tb_rel_retry_done = 1u;
                c->tb_stop_sent_ms = now_ms;
                if (c->ops.stop_capture)
                    c->ops.stop_capture(c->ops.ctx, 4);
                log_ev(c, "SATB_STOP", el, c->tb_cur_sec, 0u);
            } else if ((uint32_t)(now_ms - c->tb_stop_sent_ms) >= 8000u) {
                tb_finish(c, SA_RES_RELEASE_TIMEOUT, "快门释放超时，已停止序列");
            }
        }
        return;
    }

    case TB_ST_GAP:
        if (c->req_tb_abort || (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))) {
            tb_finish(c, SA_RES_ABORT_USER, "定时B门序列已停止");
            return;
        }
        if ((uint32_t)(now_ms - c->tb_phase_ms0) >= c->tb_gap_ms) {
            c->job_t0 = now_ms;
            c->tb_state = TB_ST_PRE_FRAME;
        }
        return;

    default:
        tb_finish(c, SA_RES_ABORT_USER, "状态复位");
        return;
    }
}

/* =========================================================================
 * DOF BRACKETING (closed-loop focus stepping + return to center)
 * ========================================================================= */

static void ds_finish(struct sa_core *c, unsigned why)
{
    unsigned total = c->ds_total;
    release_all_keys(c);
    if (c->ds_saved || c->pm_saved) {
        c->ds_saved = 0u;
        pm_restore_saved(c, &c->pm_saved, c->pm_mf0, c->pm_ma0);
    }
    c->ds_phase = DS_PHASE_IDLE;
    c->ds_t = 0u;
    if (c->job == SA_JOB_DOF)
        c->job = SA_JOB_NONE;

    if (why == 0u) {
        unsigned p = 0u;
        c->last_result_code = SA_RES_OK;
        c->msg[0] = '\0';
        s_cat(c->msg, (unsigned)sizeof(c->msg), &p, "景深完成：共 ");
        s_u32(c->msg, (unsigned)sizeof(c->msg), &p, c->ds_shots_done);
        s_cat(c->msg, (unsigned)sizeof(c->msg), &p, " 张，已回中心");
    } else {
        c->last_result_code = (why == 3u) ? SA_RES_ABORT_USER :
                              (why == 1u ? SA_RES_ABORT_MENU :
                               (why == 4u ? SA_RES_NOT_READY : SA_RES_TIMEOUT));
        msg_set(c, why == 4u ? "镜头/参数接口不可用，景深未执行" :
                 (why == 1u || why == 3u) ? "景深合成已中止并恢复原对焦设置" :
                 (why == 10u ? "等待中心帧超时（5分钟），已取消景深" :
                               "景深合成提前结束（写卡忙或步进异常）"));
    }
    log_ev(c, "SADS_END", why, total, c->ds_rem);
}

static void ds_start_move(struct sa_core *c, int dir, unsigned reps, unsigned shoot)
{
    c->ds_dir = dir;
    c->ds_rep = reps;
    c->ds_shoot = shoot;
    c->ds_t = 0u;
    c->ds_d0 = -1;
    c->ds_dprev = -1;
    c->ds_moved = 0u;
    c->ds_same = 0u;
    c->ds_wmiss = 0u;
    c->ds_phase = DS_PHASE_MOVE_POLL;
}

static int ds_start_request(struct sa_core *c, unsigned opt)
{
    static const unsigned ktab[SA_DOF_OPT_COUNT] = { 0u, 2u, 3u, 5u, 10u, 3u, 5u, 10u };
    unsigned k;
    if (opt == 0u) {
        if (c->job == SA_JOB_DOF)
            ds_finish(c, 3u);
        return 1;
    }
    if (opt >= SA_DOF_OPT_COUNT)
        return 0;
    if (c->removed || !c->ready_lens) {
        msg_set(c, "景深合成未就绪（需镜头距离回读与直驱符号）");
        c->last_result_code = SA_RES_NOT_READY;
        return 0;
    }
    if (c->job != SA_JOB_NONE || c->fmem_on) {
        msg_set(c, "有拍摄任务进行中，未启动景深合成");
        c->last_result_code = SA_RES_BUSY;
        return 0;
    }
    if (c->ops.other_overlay_busy && c->ops.other_overlay_busy(c->ops.ctx)) {
        msg_set(c, "请先关闭 LUT 浮窗或校色视图");
        c->last_result_code = SA_RES_OTHER_OVERLAY;
        return 0;
    }
    k = ktab[opt];
    c->ds_kk = k;
    c->ds_far_only = (opt >= 5u) ? 1u : 0u;
    c->ds_mode = (opt < 5u && c->dof_order != 0u) ? c->dof_order : 0u;
    c->ds_shots_done = 0u;
    c->ds_total = c->ds_rem = c->ds_far_only ? (k + 1u) : (2u * k + 1u);
    c->ds_phase = DS_PHASE_WAIT_MENU;
    c->ds_t = 0u;
    c->ds_seen_idle = c->ds_capture_seen = 0u;
    c->ds_leg = 0u;
    c->ds_k = 0u;
    c->ds_saved = 0u;
    c->pm_saved = 0;
    c->ds_center = -1;
    c->ds_near_wall = 0u;
    c->ds_stuck = 0u;
    c->ds_wmiss = 0u;
    c->ds_ret_n = c->ds_ret_max = 0u;
    c->ds_step_arg1 = ds_cur_arg1(c);
    c->ds_ds_reps = 2u;   /* 2 SWH calls per step (matches camera-verified DS_REPS=2) */
    c->job = SA_JOB_DOF;
    c->last_result_code = SA_RES_NONE;
    c->exit_sm_active = 0;
    msg_set(c, c->ds_mode ? "线性景深准备中：退出菜单后自动预移起点并连续拍摄"
                          : "景深准备中：退出菜单后请按一次快门拍中心帧");
    if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx) && c->ops.menu_exit_begin) {
        c->ops.menu_exit_begin(c->ops.ctx);
        c->exit_sm_active = 1;
    }
    log_ev(c, "SADS_GO", c->ds_total, c->ds_kk, c->ds_step_arg1);
    return 1;
}

/* Advance the 100 ms DOF sub-machine once. */
static void ds_step_100ms(struct sa_core *c, uint32_t now_ms)
{
    (void)now_ms;
    c->ds_t++;
    if (c->ds_phase != DS_PHASE_WAIT_MENU && c->ds_phase >= 2u &&
        c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx)) {
        ds_finish(c, 1u);   /* opening MENU aborts capture phases cleanly */
        return;
    }

    switch (c->ds_phase) {
    case DS_PHASE_WAIT_MENU:
        if (c->ops.menu_exit_step && c->exit_sm_active)
            (void)c->ops.menu_exit_step(c->ops.ctx, c->last_now_ms);
        if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx)) {
            if (c->ds_t > 80u) {   /* 8 s still unable to leave menu */
                c->exit_sm_active = 0;
                ds_finish(c, 1u);
            }
            return;
        }
        c->exit_sm_active = 0;
        if (c->ds_t < 5u)
            return;
        if (!pm_save_and_mf(c, &c->pm_saved, &c->pm_mf0, &c->pm_ma0)) {
            ds_finish(c, 4u);
            return;
        }
        c->ds_saved = 1u;
        c->ds_t = 0u;
        if (c->ds_mode != 0u) {
            /* Linear modes: no center pre-shot (keeps filenames strictly monotonic).
             * Preset non-shooting move from current position P0 to the starting
             * end (near side for order 1, far side for order 2), then shoot. */
            c->ds_center = cur_dist(c);
            c->ds_leg = 4u;
            c->ds_k = c->ds_kk;
            c->ds_stuck = 0u;
            c->ds_rem = c->ds_total;
            c->ds_phase = DS_PHASE_LEG_DECIDE;
            msg_set(c, "线性景深：正在预移到起始端...");
            log_ev(c, "SADSLIN", c->ds_mode, (uint32_t)c->ds_center, c->ds_kk);
            return;
        }
        c->ds_phase = DS_PHASE_ARM_CENTER;
        msg_set(c, "景深已布防：请按一次快门拍中心点");
        return;

    case DS_PHASE_ARM_CENTER: {
        int cs = cap_cs(c);
        if (!c->ds_seen_idle && cs == 0)
            c->ds_seen_idle = 1u;
        if (c->ds_seen_idle && (cs == 2 || cs == 3))
            c->ds_capture_seen = 1u;
        if (!cs && c->ds_capture_seen) {
            c->ds_shots_done++;
            if (c->ds_rem > 0u)
                c->ds_rem--;
            c->ds_leg = c->ds_far_only ? 2u : 0u;
            c->ds_k = c->ds_kk;
            c->ds_center = cur_dist(c);
            c->ds_phase = DS_PHASE_LEG_DECIDE;
            c->ds_t = 0u;
            msg_set(c, "中心帧完成：正在近端/远端步进...");
            log_ev(c, "SADS_CTR", (uint32_t)c->ds_center, c->ds_kk, c->ds_far_only);
            return;
        }
        if (c->ds_t >= 3000u)   /* 5 minutes (100 ms ticks) */
            ds_finish(c, 10u);
        return;
    }

    case DS_PHASE_LEG_DECIDE:
        /* Wait for previous JPEG flush; give up if busy > 30 s. */
        if (cap_cs(c) != 0) {
            if (c->ds_t >= 300u)
                ds_finish(c, 12u);
            return;
        }
        if (c->ds_leg == 4u) {
            /* Linear preset leg: non-shoot moves toward starting end. */
            if (c->ds_k && c->ds_stuck < 2u)
                ds_start_move(c, c->ds_mode == 2u ? DS_FAR_ARG2 : DS_NEAR_ARG2,
                              c->ds_ds_reps, 0u);
            else {
                c->ds_leg = 5u;      /* continuous linear shooting leg */
                c->ds_k = 2u * c->ds_kk + 1u;
                c->ds_t = 0u;
                c->ds_phase = DS_PHASE_SHOOT_S1;
                msg_set(c, c->ds_mode == 2u ? "线性远→近拍摄中..." : "线性近→远拍摄中...");
            }
        } else if (c->ds_leg == 5u) {
            /* One step toward far end was completed & shot; continue or return. */
            int dir_far = (c->ds_mode == 1u) ? DS_FAR_ARG2 : DS_NEAR_ARG2;
            if (c->ds_k) {
                ds_start_move(c, dir_far, c->ds_ds_reps, 1u);
            } else {
                /* Return to initial P0: leg 7 moves far-ward, leg 8 moves near-ward. */
                c->ds_leg = (c->ds_mode == 1u) ? 8u : 7u;
                c->ds_ret_max = 2u * c->ds_kk * c->ds_ds_reps + 8u;
                c->ds_ret_n = 0u;
                c->ds_stuck = 0u;
                c->ds_phase = DS_PHASE_RETURN_POS;
                c->ds_t = 0u;
            }
        } else if (c->ds_leg == 0u) {
            if (c->ds_k)
                ds_start_move(c, DS_NEAR_ARG2, c->ds_ds_reps, 1u);
            else {
                c->ds_leg = 1u;
                c->ds_ret_max = c->ds_kk * c->ds_ds_reps + 2u;
                c->ds_ret_n = 0u;
                c->ds_stuck = 0u;
                c->ds_phase = DS_PHASE_RETURN_POS;
                c->ds_t = 0u;
            }
        } else if (c->ds_leg == 2u) {
            if (c->ds_k)
                ds_start_move(c, DS_FAR_ARG2, c->ds_ds_reps, 1u);
            else {
                c->ds_leg = 3u;
                c->ds_ret_max = c->ds_kk * c->ds_ds_reps + 2u;
                c->ds_ret_n = 0u;
                c->ds_stuck = 0u;
                c->ds_phase = DS_PHASE_RETURN_POS;
                c->ds_t = 0u;
            }
        } else {
            ds_finish(c, 0u);
        }
        return;

    case DS_PHASE_MOVE_POLL: {
        int d;
        int done = 0;
        if (c->ds_t == 1u) {
            c->ds_d0 = cur_dist(c);
            c->ds_dprev = c->ds_d0;
            c->ds_moved = 0u;
            c->ds_same = 0u;
            if (c->ops.focus_swh)
                (void)c->ops.focus_swh(c->ops.ctx, (int)c->ds_step_arg1, c->ds_dir);
            return;
        }
        d = cur_dist(c);
        if (c->ds_d0 >= 0 && d >= 0) {
            if (d != c->ds_d0)
                c->ds_moved = 1u;
            if (c->ds_moved) {
                if (d == c->ds_dprev)
                    c->ds_same++;
                else
                    c->ds_same = 0u;
                if (c->ds_same >= 1u)
                    done = 1;
            }
            c->ds_dprev = d;
            if (c->ds_t >= DS_POLL_MAX)
                done = 1;
            if (!c->ds_moved && c->ds_t >= DS_WALL_TICKS)
                done = 1;
        } else {
            if (c->ds_t >= DS_OPENLOOP_TICKS)
                done = 1;
        }
        if (!done)
            return;

        if (!c->ds_shoot && c->ds_d0 >= 0 && d >= 0) {
            if (!c->ds_moved)
                c->ds_stuck++;
            else
                c->ds_stuck = 0u;
        }
        if (c->ds_shoot && c->ds_d0 >= 0 && d >= 0) {
            if (!c->ds_moved) {
                unsigned lim = (c->ds_leg == 2u && c->ds_near_wall) ? 5u : 1u;
                c->ds_wmiss++;
                if (c->ds_wmiss < lim) {
                    /* Near-limit deadband: retry up to 5 times to climb out. */
                    c->ds_t = 0u;
                    return;
                }
                if (c->ds_leg == 0u)
                    c->ds_near_wall = 1u;
                log_ev(c, "SADSWALL", c->ds_leg, (uint32_t)d, c->ds_k);
                c->ds_wmiss = 0u;
                c->ds_rem = (c->ds_rem >= c->ds_k) ? (c->ds_rem - c->ds_k) : 0u;
                c->ds_k = 0u;
                c->ds_phase = DS_PHASE_LEG_DECIDE;
                c->ds_t = 0u;
                return;
            }
            c->ds_wmiss = 0u;
            if (c->ds_leg == 2u)
                c->ds_near_wall = 0u;
        }
        if (c->ds_rep > 1u) {
            c->ds_rep--;
            c->ds_t = 0u;
            return;
        }
        if (c->ds_shoot) {
            c->ds_phase = DS_PHASE_SHOOT_S1;
            c->ds_t = 0u;
        } else if (c->ds_leg == 4u) {
            if (c->ds_k > 0u)
                c->ds_k--;
            c->ds_phase = DS_PHASE_LEG_DECIDE;
            c->ds_t = 0u;
        } else {
            /* Return-leg step finished: back to RETURN_POS to re-test center. */
            c->ds_phase = DS_PHASE_RETURN_POS;
            c->ds_t = 0u;
        }
        return;
    }

    case DS_PHASE_RETURN_POS: {
        int d = cur_dist(c);
        int at_center = 0;
        if (c->ds_center >= 0 && d >= 0) {
            if ((c->ds_leg == 1u || c->ds_leg == 7u) && d >= c->ds_center - DS_DEADBAND)
                at_center = 1;
            if ((c->ds_leg == 3u || c->ds_leg == 8u) && d <= c->ds_center + DS_DEADBAND)
                at_center = 1;
            if (c->ds_stuck >= 2u)
                at_center = 1;
            if (c->ds_ret_n >= c->ds_ret_max)
                at_center = 1;
        } else if (c->ds_ret_n >= c->ds_kk * c->ds_ds_reps) {
            at_center = 1;
        }
        if (at_center) {
            log_ev(c, "SADS_RET", c->ds_leg, (uint32_t)d, c->ds_ret_n);
            if (c->ds_leg == 1u) {
                c->ds_leg = 2u;
                c->ds_k = c->ds_kk;
                c->ds_phase = DS_PHASE_LEG_DECIDE;
                c->ds_t = 0u;
            } else {
                ds_finish(c, 0u);
            }
        } else {
            c->ds_ret_n++;
            /* ds_start_move switches to DS_PHASE_MOVE_POLL; MOVE_POLL runs one
             * non-shooting step and returns here to re-check center. */
            ds_start_move(c, (c->ds_leg == 1u || c->ds_leg == 7u) ? DS_FAR_ARG2 : DS_NEAR_ARG2, 1u, 0u);
        }
        return;
    }

    case DS_PHASE_SHOOT_S1:
        if (c->ds_t >= DS_WAIT2_TICKS) {
            if (key_send(c, SA_KEY_BLE_S1, 1u) != 0) {
                ds_finish(c, 5u);
                return;
            }
            c->ds_phase = DS_PHASE_SHOOT_S2;
            c->ds_t = 0u;
        }
        return;

    case DS_PHASE_SHOOT_S2:
        if (c->ds_t >= DS_S1_TICKS) {
            if (key_send(c, SA_KEY_BLE_S2, 1u) != 0) {
                ds_finish(c, 6u);
                return;
            }
            c->ds_phase = DS_PHASE_SHOOT_REL;
            c->ds_t = 0u;
        }
        return;

    case DS_PHASE_SHOOT_REL:
        if (c->ds_t >= DS_S2_TICKS) {
            key_send(c, SA_KEY_BLE_S2, 0u);
            key_send(c, SA_KEY_BLE_S1, 0u);
            c->ds_shots_done++;
            if (c->ds_rem > 0u)
                c->ds_rem--;
            if (c->ds_k > 0u)
                c->ds_k--;
            c->ds_phase = DS_PHASE_LEG_DECIDE;
            c->ds_t = 0u;
        }
        return;

    default:
        ds_finish(c, 8u);
        return;
    }
}

/* =========================================================================
 * FOCUS MEMORY A / B (closed-loop recall)
 * ========================================================================= */

static void fmem_stop(struct sa_core *c, int code, const char *pre)
{
    int cur = cur_dist(c);
    unsigned p = 0u;
    pm_restore_saved(c, &c->fmem_saved, c->fmem_mf0, c->fmem_ma0);
    c->fmem_on = 0u;
    c->last_result_code = code;
    if (pre) {
        c->msg[0] = '\0';
        s_cat(c->msg, (unsigned)sizeof(c->msg), &p, pre);
        if (cur >= 0) {
            s_cat(c->msg, (unsigned)sizeof(c->msg), &p, " (刻度 ");
            s_u32(c->msg, (unsigned)sizeof(c->msg), &p, (unsigned)cur);
            s_cat(c->msg, (unsigned)sizeof(c->msg), &p, ")");
        }
    }
}

static void fmem_start(struct sa_core *c, unsigned slot)
{
    if (c->removed || !c->ready_lens) {
        msg_set(c, "镜头焦点接口未就绪，无法回位");
        c->last_result_code = SA_RES_NOT_READY;
        return;
    }
    if (slot > 1u)
        return;
    if (c->job != SA_JOB_NONE || c->fmem_on) {
        msg_set(c, "任务进行中，请稍后再回位焦点");
        c->last_result_code = SA_RES_BUSY;
        return;
    }
    if (c->fmem_dist[slot] < 0) {
        msg_set(c, slot ? "请先记录焦点B" : "请先记录焦点A");
        c->last_result_code = SA_RES_NO_SAVED_SLOT;
        return;
    }
    if (!pm_save_and_mf(c, &c->fmem_saved, &c->fmem_mf0, &c->fmem_ma0)) {
        msg_set(c, "对焦参数读取失败，未执行焦点回位");
        c->last_result_code = SA_RES_DRIVE_ERR;
        return;
    }
    c->fmem_slot = slot;
    c->fmem_target = c->fmem_dist[slot];
    c->fmem_on = 1u;
    c->fmem_t = 0u;
    c->fmem_n = 0u;
    c->fmem_stuck = 0u;
    c->last_result_code = SA_RES_NONE;
    msg_set(c, slot ? "正在回到焦点B..." : "正在回到焦点A...");
    log_ev(c, "SAFM_GO", slot, (uint32_t)c->fmem_target, 0u);
}

static void fmem_step_100ms(struct sa_core *c)
{
    int cur, diff, done, d;
    unsigned ad, arg1;
    if (!c->fmem_on)
        return;
    if (c->job != SA_JOB_NONE || c->removed) {
        fmem_stop(c, SA_RES_ABORT_USER, "焦点回位已让位于拍摄任务");
        return;
    }
    c->fmem_t++;
    if (c->fmem_t == 1u) {
        cur = cur_dist(c);
        if (cur < 0) {
            fmem_stop(c, SA_RES_NO_LENS_DIST, "镜头距离回读失效，已停止回位");
            return;
        }
        diff = c->fmem_target - cur;
        if (diff >= -DS_DEADBAND && diff <= DS_DEADBAND) {
            fmem_stop(c, SA_RES_OK, c->fmem_slot ? "已回到焦点B" : "已回到焦点A");
            return;
        }
        if (c->fmem_n >= FMEM_MAX_STEPS || c->fmem_stuck >= 2u) {
            fmem_stop(c, SA_RES_OK,
                      c->fmem_slot ? "焦点B回位结束(接近目标)" : "焦点A回位结束(接近目标)");
            return;
        }
        ad = (unsigned)(diff < 0 ? -diff : diff);
        arg1 = (ad >= 28u) ? 4u : ((ad >= 8u) ? 2u : 1u);
        c->fmem_d0 = cur;
        c->fmem_dprev = cur;
        c->fmem_n++;
        if (c->ops.focus_swh)
            (void)c->ops.focus_swh(c->ops.ctx, (int)arg1, diff > 0 ? DS_FAR_ARG2 : DS_NEAR_ARG2);
        return;
    }
    d = cur_dist(c);
    done = 0;
    if (d >= 0) {
        if (d != c->fmem_d0 && d == c->fmem_dprev)
            done = 1;
        if (d == c->fmem_d0 && c->fmem_t >= DS_WALL_TICKS) {
            c->fmem_stuck++;
            done = 1;
        }
        c->fmem_dprev = d;
    }
    if (c->fmem_t >= DS_POLL_MAX)
        done = 1;
    if (done) {
        if (d != c->fmem_d0)
            c->fmem_stuck = 0u;
        c->fmem_t = 0u;
    }
}

/* =========================================================================
 * B: BRACKETING — exposure-bias bracket (3/5/7 frames) & LUT film bracket
 * Pure software sequencing; always restores original EV bias / LUT index.
 * ========================================================================= */

static void brk_finish(struct sa_core *c, int code, const char *text)
{
    release_all_keys(c);
    if (c->brk_saved) {
        if (c->brk_mode == 0u) {
            if (c->ops.ev_set)
                (void)c->ops.ev_set(c->ops.ctx, c->brk_ev0);
        } else {
            if (c->ops.lut_set)
                (void)c->ops.lut_set(c->ops.ctx, c->brk_lut0);
        }
        c->brk_saved = 0;
    }
    if (c->job == SA_JOB_BRK)
        c->job = SA_JOB_NONE;
    c->brk_state = BRK_ST_IDLE;
    c->req_brk_abort = 0;
    c->req_brk_start = 0;
    c->last_result_code = code;
    if (text)
        msg_set(c, text);
    log_ev(c, "SABRK_END", (uint32_t)code, c->brk_done, c->brk_total);
}

static void bracket_start_request(struct sa_core *c)
{
    int lc, lut0;
    if (c->removed || !c->ready_basic) {
        msg_set(c, "包围曝光接口未就绪");
        c->last_result_code = SA_RES_NOT_READY;
        return;
    }
    if (c->job != SA_JOB_NONE || c->fmem_on) {
        msg_set(c, "有拍摄任务进行中，未启动包围曝光");
        c->last_result_code = SA_RES_BUSY;
        return;
    }
    if (c->ops.other_overlay_busy && c->ops.other_overlay_busy(c->ops.ctx)) {
        msg_set(c, "请先关闭 LUT 浮窗或校色视图");
        c->last_result_code = SA_RES_OTHER_OVERLAY;
        return;
    }
    c->brk_saved = 0;
    c->brk_ev0 = 0;
    c->brk_lut0 = 0;
    if (c->brk_mode == 0u) {
        if (!c->ops.ev_get || !c->ops.ev_set || !c->ops.ev_step_type) {
            msg_set(c, "曝光补偿接口未就绪，无法执行 EV 包围");
            c->last_result_code = SA_RES_NOT_READY;
            return;
        }
        c->brk_ev0 = c->ops.ev_get(c->ops.ctx);
        c->brk_total = sa_brk_ev_count(c->brk_ev_num);
        if (!c->brk_total)
            c->brk_total = 3u;
    } else {
        if (!c->ops.lut_count || !c->ops.lut_get || !c->ops.lut_set) {
            msg_set(c, "LUT 接口未就绪，无法执行胶片包围");
            c->last_result_code = SA_RES_NOT_READY;
            return;
        }
        lc = c->ops.lut_count(c->ops.ctx);
        if (lc < 2) {
            msg_set(c, "未加载 LUT 滤镜：请先在 LUT 菜单加载至少 1 个滤镜");
            c->last_result_code = SA_RES_NOT_READY;
            return;
        }
        lut0 = c->ops.lut_get(c->ops.ctx);
        if (lut0 < 0 || lut0 >= lc)
            lut0 = 0;
        c->brk_lut0 = lut0;
        c->brk_total = sa_brk_lut_count(c->brk_lut_num);
        if (!c->brk_total)
            c->brk_total = 3u;
    }
    c->job = SA_JOB_BRK;
    c->job_t0 = c->last_now_ms;
    c->brk_state = BRK_ST_EXIT_MENU;
    c->brk_saved = 1;
    c->brk_idx = 0u;
    c->brk_done = 0u;
    c->brk_busy_seen = 0u;
    c->brk_rel_retry_done = 0u;
    c->req_brk_abort = 0;
    c->last_result_code = SA_RES_NONE;
    c->exit_sm_active = 0;
    if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx) && c->ops.menu_exit_begin) {
        c->ops.menu_exit_begin(c->ops.ctx);
        c->exit_sm_active = 1;
    }
    msg_set(c, c->brk_mode ? "胶片 LUT 包围启动中..." : "EV 包围启动中...");
    log_ev(c, "SABRK_GO", (uint32_t)c->brk_mode, c->brk_total, (uint32_t)(c->brk_ev0 & 0xff));
}

static void brk_apply_current(struct sa_core *c)
{
    if (c->brk_mode == 0u) {
        int st = c->ops.ev_step_type ? c->ops.ev_step_type(c->ops.ctx) : 1;
        int ticks = sa_brk_ev_step_ticks(c->brk_ev_step, st);
        int target = sa_brk_ev_target(c->brk_ev0, c->brk_idx, c->brk_total, ticks, ev_lim_for(c));
        if (c->ops.ev_set)
            (void)c->ops.ev_set(c->ops.ctx, target);
        c->brk_settle_ms = 180u;
        log_ev(c, "SABRK_EV", c->brk_idx, (uint32_t)(target & 0xff), (uint32_t)ticks);
    } else {
        int lc = c->ops.lut_count ? c->ops.lut_count(c->ops.ctx) : 0;
        int base, target_idx, cur;
        if (lc < 2) {
            brk_finish(c, SA_RES_DRIVE_ERR, "LUT 数量异常，已恢复原设置");
            return;
        }
        base = (c->brk_lut0 >= 1 && c->brk_lut0 < lc) ? c->brk_lut0 : 1;
        target_idx = 1 + (int)(((unsigned)(base - 1) + c->brk_idx) % (unsigned)(lc - 1));
        cur = c->ops.lut_get ? c->ops.lut_get(c->ops.ctx) : -1;
        if (cur != target_idx && c->ops.lut_set)
            (void)c->ops.lut_set(c->ops.ctx, target_idx);
        c->brk_settle_ms = 250u;
        log_ev(c, "SABRK_LUT", c->brk_idx, (uint32_t)target_idx, (uint32_t)lc);
    }
    c->brk_phase_ms0 = c->last_now_ms;
    c->brk_state = BRK_ST_SETTLE;
}

static void brk_tick(struct sa_core *c, uint32_t now_ms)
{
    switch (c->brk_state) {
    case BRK_ST_EXIT_MENU:
        if (c->req_brk_abort) {
            brk_finish(c, SA_RES_ABORT_USER, "已取消包围拍摄");
            return;
        }
        if (c->ops.menu_exit_step && c->exit_sm_active)
            (void)c->ops.menu_exit_step(c->ops.ctx, now_ms);
        if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx)) {
            if ((uint32_t)(now_ms - c->job_t0) >= 8000u)
                brk_finish(c, SA_RES_EXIT_MENU_FAIL, "退出菜单超时，已取消包围拍摄");
            return;
        }
        c->exit_sm_active = 0;
        brk_apply_current(c);
        return;

    case BRK_ST_APPLY:
        if (c->req_brk_abort || (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))) {
            int m = (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx));
            brk_finish(c, m ? SA_RES_ABORT_MENU : SA_RES_ABORT_USER,
                       "包围拍摄已中止，已恢复原参数");
            return;
        }
        brk_apply_current(c);
        return;

    case BRK_ST_SETTLE:
        if (c->req_brk_abort || (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))) {
            int m = (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx));
            brk_finish(c, m ? SA_RES_ABORT_MENU : SA_RES_ABORT_USER,
                       "包围拍摄已中止，已恢复原参数");
            return;
        }
        if ((uint32_t)(now_ms - c->brk_phase_ms0) >= c->brk_settle_ms) {
            c->brk_busy_seen = 0u;
            c->brk_rel_retry_done = 0u;
            if (key_send(c, SA_KEY_BLE_S1, 1u) != 0) {
                brk_finish(c, SA_RES_DRIVE_ERR, "快门按键注入失败，已恢复原参数");
                return;
            }
            c->brk_phase_ms0 = now_ms;
            c->brk_state = BRK_ST_TRIG_S2;
        }
        return;

    case BRK_ST_TRIG_S2:
        if (c->req_brk_abort) {
            brk_finish(c, SA_RES_ABORT_USER, "包围拍摄已中止，已恢复原参数");
            return;
        }
        if ((uint32_t)(now_ms - c->brk_phase_ms0) >= 100u) {
            if (key_send(c, SA_KEY_BLE_S2, 1u) != 0) {
                brk_finish(c, SA_RES_DRIVE_ERR, "快门触发失败，已恢复原参数");
                return;
            }
            c->brk_start_ms = now_ms;
            c->brk_phase_ms0 = now_ms;
            c->brk_state = BRK_ST_HOLD;
        }
        return;

    case BRK_ST_HOLD: {
        uint32_t held = (uint32_t)(now_ms - c->brk_start_ms);
        int abort_now = (c->req_brk_abort != 0) ||
                        (held > 60u && c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx));
        if (held >= 160u || abort_now) {
            if (abort_now)
                c->req_brk_abort = 1;
            key_send(c, SA_KEY_BLE_S2, 0u);
            c->brk_phase_ms0 = now_ms;
            c->brk_state = BRK_ST_S1_RELEASE;
        }
        return;
    }

    case BRK_ST_S1_RELEASE:
        if ((uint32_t)(now_ms - c->brk_phase_ms0) >= 60u) {
            key_send(c, SA_KEY_BLE_S1, 0u);
            c->brk_phase_ms0 = now_ms;
            c->brk_state = BRK_ST_POST_SHOT;
        }
        return;

    case BRK_ST_POST_SHOT: {
        uint32_t el = (uint32_t)(now_ms - c->brk_phase_ms0);
        int cs;
        if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))
            c->req_brk_abort = 1;
        cs = cap_cs(c);
        int finished;
        if (cs != 0)
            c->brk_busy_seen = 1u;
        finished = c->brk_busy_seen ? (el >= 300u && cs == 0)
                                    : (el >= 1500u && cs == 0);
        if (finished) {
            c->brk_done = c->brk_idx + 1u;
            c->brk_idx++;
            if (c->req_brk_abort) {
                brk_finish(c, SA_RES_ABORT_USER, "包围拍摄已停止，已恢复原参数");
                return;
            }
            if (c->brk_idx >= c->brk_total) {
                brk_finish(c, SA_RES_OK, c->brk_mode ? "胶片包围完成，已恢复原 LUT"
                                                    : "曝光包围完成，已恢复原补偿");
                return;
            }
            c->brk_gap_ms = 350u;
            c->brk_phase_ms0 = now_ms;
            c->brk_state = BRK_ST_GAP;
            return;
        }
        if (el >= 5000u) {
            if (!c->brk_rel_retry_done) {
                c->brk_rel_retry_done = 1u;
                c->brk_stop_sent_ms = now_ms;
                if (c->ops.stop_capture)
                    c->ops.stop_capture(c->ops.ctx, 4);
            } else if ((uint32_t)(now_ms - c->brk_stop_sent_ms) >= 8000u) {
                brk_finish(c, SA_RES_RELEASE_TIMEOUT, "快门释放超时，已恢复原参数");
            }
        }
        return;
    }

    case BRK_ST_GAP:
        if (c->req_brk_abort || (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))) {
            int m = (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx));
            brk_finish(c, m ? SA_RES_ABORT_MENU : SA_RES_ABORT_USER,
                       "包围拍摄已停止，已恢复原参数");
            return;
        }
        if ((uint32_t)(now_ms - c->brk_phase_ms0) >= c->brk_gap_ms) {
            c->brk_phase_ms0 = now_ms;
            c->brk_state = BRK_ST_APPLY;
        }
        return;

    default:
        brk_finish(c, SA_RES_ABORT_USER, "包围状态复位");
        return;
    }
}

/* =========================================================================
 * C: INTERVAL TIMER (timelapse) — camera-shutter click or timed BULB frames
 * ========================================================================= */

static void ivl_finish(struct sa_core *c, int code, const char *text)
{
    release_all_keys(c);
    tb_mf_unlock(c);
    if (c->job == SA_JOB_IVL)
        c->job = SA_JOB_NONE;
    c->ivl_state = IVL_ST_IDLE;
    c->req_ivl_abort = 0;
    c->req_ivl_start = 0;
    c->last_result_code = code;
    if (text)
        msg_set(c, text);
    log_ev(c, "SAIVL_END", (uint32_t)code, c->ivl_done, c->ivl_total);
}

static void ivl_start_request(struct sa_core *c)
{
    int em;
    if (c->removed || !c->ready_basic) {
        msg_set(c, "延时摄影接口未就绪");
        c->last_result_code = SA_RES_NOT_READY;
        return;
    }
    if (c->job != SA_JOB_NONE || c->fmem_on) {
        msg_set(c, "有拍摄任务进行中，未启动延时摄影");
        c->last_result_code = SA_RES_BUSY;
        return;
    }
    if (c->ops.other_overlay_busy && c->ops.other_overlay_busy(c->ops.ctx)) {
        msg_set(c, "请先关闭 LUT 浮窗或校色视图");
        c->last_result_code = SA_RES_OTHER_OVERLAY;
        return;
    }
    c->ivl_cur_sec = sa_ivl_sec_value(c->ivl_sec_opt);
    if (c->ivl_cur_sec > 0u) {
        em = exp_mode(c);
        if (em >= 0 && em != 4) {
            msg_set(c, "BULB 秒数延时请先将曝光模式设为 M 档、快门设为 BULB");
            c->last_result_code = SA_RES_BAD_MODE;
            log_ev(c, "SAIVLBAD", (uint32_t)em, c->ivl_cur_sec, 0u);
            return;
        }
    }
    c->ivl_total = sa_ivl_count(c->ivl_count_opt);
    if (!c->ivl_total)
        c->ivl_total = 10u;
    c->ivl_done = 0u;
    c->job = SA_JOB_IVL;
    c->job_t0 = c->last_now_ms;
    c->ivl_state = IVL_ST_EXIT_MENU;
    c->req_ivl_abort = 0;
    c->last_result_code = SA_RES_NONE;
    c->exit_sm_active = 0;
    if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx) && c->ops.menu_exit_begin) {
        c->ops.menu_exit_begin(c->ops.ctx);
        c->exit_sm_active = 1;
    }
    msg_set(c, "延时摄影启动中...");
    log_ev(c, "SAIVL_GO", c->ivl_total, c->ivl_cur_sec, sa_ivl_gap_ms(c->ivl_gap_opt) / 1000u);
}

static void ivl_tick(struct sa_core *c, uint32_t now_ms)
{
    switch (c->ivl_state) {
    case IVL_ST_EXIT_MENU:
        if (c->req_ivl_abort) {
            ivl_finish(c, SA_RES_ABORT_USER, "已取消延时摄影");
            return;
        }
        if (c->ops.menu_exit_step && c->exit_sm_active)
            (void)c->ops.menu_exit_step(c->ops.ctx, now_ms);
        if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx)) {
            if ((uint32_t)(now_ms - c->job_t0) >= 8000u)
                ivl_finish(c, SA_RES_EXIT_MENU_FAIL, "退出菜单超时，已取消延时摄影");
            return;
        }
        c->exit_sm_active = 0;
        c->ivl_phase_ms0 = now_ms;
        c->ivl_state = IVL_ST_PRE;
        return;

    case IVL_ST_PRE: {
        int em = exp_mode(c);
        if (c->req_ivl_abort) {
            ivl_finish(c, SA_RES_ABORT_USER, "延时摄影已停止");
            return;
        }
        if (c->ivl_cur_sec > 0u && em >= 0 && em != 4) {
            ivl_finish(c, SA_RES_BAD_MODE, "已停止：曝光模式不再是 M 档");
            return;
        }
        if ((uint32_t)(now_ms - c->ivl_phase_ms0) < 200u)
            return;
        c->ivl_rel_retry_done = 0u;
        c->ivl_busy_seen = 0u;
        c->ivl_idle_checks = 0u;
        if (c->ivl_mf_lock)
            tb_mf_lock(c);
        if (key_send(c, SA_KEY_BLE_S1, 1u) != 0) {
            ivl_finish(c, SA_RES_DRIVE_ERR, "快门按键注入失败");
            return;
        }
        c->ivl_phase_ms0 = now_ms;
        c->ivl_state = IVL_ST_TRIG_S2;
        return;
    }

    case IVL_ST_TRIG_S2:
        if (c->req_ivl_abort) {
            ivl_finish(c, SA_RES_ABORT_USER, "延时摄影已停止");
            return;
        }
        if ((uint32_t)(now_ms - c->ivl_phase_ms0) >= 100u) {
            if (key_send(c, SA_KEY_BLE_S2, 1u) != 0) {
                ivl_finish(c, SA_RES_DRIVE_ERR, "快门触发失败");
                return;
            }
            c->ivl_start_ms = now_ms;
            c->ivl_last_cs_check_ms = now_ms;
            c->ivl_phase_ms0 = now_ms;
            c->ivl_state = IVL_ST_EXP;
            msg_set(c, "延时摄影曝光中...");
        }
        return;

    case IVL_ST_EXP: {
        uint32_t held = (uint32_t)(now_ms - c->ivl_start_ms);
        uint32_t target_ms = (c->ivl_cur_sec > 0u) ? (c->ivl_cur_sec * 1000u) : 160u;
        int abort_now = (c->req_ivl_abort != 0) ||
                        (held > 900u && c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx));
        if (held >= target_ms || abort_now) {
            if (abort_now)
                c->req_ivl_abort = 1;
            key_send(c, SA_KEY_BLE_S2, 0u);
            c->ivl_phase_ms0 = now_ms;
            c->ivl_state = IVL_ST_S1_REL;
            return;
        }
        if (c->ivl_cur_sec > 0u && held >= 400u &&
            (uint32_t)(now_ms - c->ivl_last_cs_check_ms) >= 120u) {
            int cs;
            c->ivl_last_cs_check_ms = now_ms;
            cs = cap_cs(c);
            if (cs != 0)
                c->ivl_busy_seen = 1u;
            if (held >= 1200u && cs == 0) {
                c->ivl_idle_checks++;
                if (c->ivl_idle_checks >= 3u) {
                    ivl_finish(c, SA_RES_TB_NOT_BULB,
                               "曝光提前结束：BULB 延时请确认快门已设为 BULB");
                    return;
                }
            }
        }
        return;
    }

    case IVL_ST_S1_REL:
        if ((uint32_t)(now_ms - c->ivl_phase_ms0) >= 60u) {
            key_send(c, SA_KEY_BLE_S1, 0u);
            c->ivl_phase_ms0 = now_ms;
            c->ivl_state = IVL_ST_POST_SHOT;
        }
        return;

    case IVL_ST_POST_SHOT: {
        uint32_t el = (uint32_t)(now_ms - c->ivl_phase_ms0);
        uint32_t limit_ms = 3000u + c->ivl_cur_sec * 1000u;
        int cs;
        if (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))
            c->req_ivl_abort = 1;
        cs = cap_cs(c);
        int finished;
        if (cs != 0)
            c->ivl_busy_seen = 1u;
        finished = c->ivl_busy_seen ? (el >= 300u && cs == 0)
                                    : (el >= 1500u && cs == 0);
        if (finished) {
            c->ivl_done++;
            if (c->req_ivl_abort) {
                ivl_finish(c, SA_RES_ABORT_USER, "延时摄影已停止");
                return;
            }
            if (c->ivl_done >= c->ivl_total) {
                ivl_finish(c, SA_RES_OK, "延时摄影全部完成，对焦设置已恢复");
                return;
            }
            c->ivl_gap_ms = sa_ivl_gap_ms(c->ivl_gap_opt);
            c->ivl_phase_ms0 = now_ms;
            c->ivl_state = IVL_ST_GAP;
            return;
        }
        if (el >= limit_ms) {
            if (!c->ivl_rel_retry_done) {
                c->ivl_rel_retry_done = 1u;
                c->ivl_stop_sent_ms = now_ms;
                if (c->ops.stop_capture)
                    c->ops.stop_capture(c->ops.ctx, 4);
            } else if ((uint32_t)(now_ms - c->ivl_stop_sent_ms) >= 8000u) {
                ivl_finish(c, SA_RES_RELEASE_TIMEOUT, "快门释放超时，延时已停止");
            }
        }
        return;
    }

    case IVL_ST_GAP:
        if (c->req_ivl_abort || (c->ops.menu_is_open && c->ops.menu_is_open(c->ops.ctx))) {
            ivl_finish(c, SA_RES_ABORT_USER, "延时摄影序列已停止");
            return;
        }
        if ((uint32_t)(now_ms - c->ivl_phase_ms0) >= c->ivl_gap_ms) {
            c->ivl_phase_ms0 = now_ms;
            c->ivl_state = IVL_ST_PRE;
        }
        return;

    default:
        ivl_finish(c, SA_RES_ABORT_USER, "延时状态复位");
        return;
    }
}

/* =========================================================================
 * PUBLIC LIFECYCLE & SCHEDULER
 * ========================================================================= */

void sa_core_init(struct sa_core *c, const struct sa_ops *ops,
                  int ready_basic, int ready_lens)
{
    unsigned i;
    uint8_t *p = (uint8_t *)c;
    for (i = 0u; i < (unsigned)sizeof(*c); i++)
        p[i] = 0u;
    if (ops)
        c->ops = *ops;
    c->ready_basic = ready_basic ? 1 : 0;
    c->ready_lens = (ready_basic && ready_lens) ? 1 : 0;
    c->step_opt = 1u;
    c->tb_custom_idx = 17u;       /* default custom = 60 s */
    c->tb_mode = TB_MODE_SINGLE;
    c->progress_osd = 1u;
    c->dof_order = 0u;
    c->brk_mode = 0u;
    c->brk_ev_step = 0u;
    c->brk_ev_num = 0u;
    c->brk_lut_num = 1u;
    c->ivl_count_opt = 2u;
    c->ivl_sec_opt = 0u;
    c->ivl_gap_opt = 1u;
    c->ivl_mf_lock = 1u;
    c->fmem_dist[0] = -1;
    c->fmem_dist[1] = -1;
    c->req_tb_opt = -1;
    c->ds_last_tick_ms = 0xffffffffu;
    msg_set(c, "就绪");
}

void sa_core_tick(struct sa_core *c, uint32_t now_ms)
{
    int v;
    if (!c || c->removed)
        return;
    c->last_now_ms = now_ms;

    /* 1. Consume UI requests (worker thread only). */
    v = c->req_tb_opt;
    if (v != -1) {
        c->req_tb_opt = -1;
        if (v == 0) {
            if (c->job == SA_JOB_TB)
                c->req_tb_abort = 1;
        } else if (v > 0 && v < SA_TB_OPT_COUNT) {
            (void)tb_start_request(c, (unsigned)v);
        }
    }
    v = c->req_dof_opt;
    if (v) {
        c->req_dof_opt = 0;
        (void)ds_start_request(c, (unsigned)v);
    }
    if (c->req_dof_cancel) {
        c->req_dof_cancel = 0;
        if (c->job == SA_JOB_DOF)
            ds_finish(c, 3u);
    }
    if (c->req_fmem_abort) {
        c->req_fmem_abort = 0;
        if (c->fmem_on)
            fmem_stop(c, SA_RES_ABORT_USER, "焦点回位已停止");
    }
    v = c->req_fmem_go;
    if (v) {
        c->req_fmem_go = 0;
        if (v == 1 || v == 2)
            fmem_start(c, (unsigned)(v - 1));
    }

    v = c->req_brk_start;
    if (v) {
        c->req_brk_start = 0;
        bracket_start_request(c);
    }
    v = c->req_ivl_start;
    if (v) {
        c->req_ivl_start = 0;
        ivl_start_request(c);
    }

    /* 2. Timed BULB runs on the native worker tick (~20 ms).  req_tb_abort is
     * cleared by tb_finish(), never mid-release, so the abort result code is
     * preserved all the way through S1_RELEASE -> POST_SHOT. */
    if (c->job == SA_JOB_TB)
        tb_tick(c, now_ms);
    else if (c->req_tb_abort)
        c->req_tb_abort = 0;

    if (c->job == SA_JOB_BRK)
        brk_tick(c, now_ms);
    else if (c->req_brk_abort)
        c->req_brk_abort = 0;

    if (c->job == SA_JOB_IVL)
        ivl_tick(c, now_ms);
    else if (c->req_ivl_abort)
        c->req_ivl_abort = 0;

    /* 3. DOF + FMEM run on a 100 ms divider. */
    if (c->ds_last_tick_ms == 0xffffffffu)
        c->ds_last_tick_ms = now_ms;
    if ((uint32_t)(now_ms - c->ds_last_tick_ms) >= 100u) {
        c->ds_last_tick_ms = now_ms;
        if (c->job == SA_JOB_DOF && c->ds_phase != DS_PHASE_IDLE)
            ds_step_100ms(c, now_ms);
        if (c->fmem_on)
            fmem_step_100ms(c);
    }
}

void sa_core_remove(struct sa_core *c)
{
    if (!c)
        return;
    c->removed = 1;
    release_all_keys(c);
    tb_mf_unlock(c);
    pm_restore_saved(c, &c->pm_saved, c->pm_mf0, c->pm_ma0);
    pm_restore_saved(c, &c->fmem_saved, c->fmem_mf0, c->fmem_ma0);
    if (c->brk_saved) {
        if (c->brk_mode == 0u) {
            if (c->ops.ev_set)
                (void)c->ops.ev_set(c->ops.ctx, c->brk_ev0);
        } else {
            if (c->ops.lut_set)
                (void)c->ops.lut_set(c->ops.ctx, c->brk_lut0);
        }
        c->brk_saved = 0;
    }
    c->job = SA_JOB_NONE;
    c->brk_state = BRK_ST_IDLE;
    c->ivl_state = IVL_ST_IDLE;
    c->req_brk_start = 0;
    c->req_brk_abort = 0;
    c->req_ivl_start = 0;
    c->req_ivl_abort = 0;
    c->ds_phase = DS_PHASE_IDLE;
    c->tb_state = TB_ST_IDLE;
    c->fmem_on = 0u;
    c->req_dof_opt = 0;
    c->req_dof_cancel = 0;
    c->req_fmem_go = 0;
    c->req_fmem_abort = 0;
    c->req_tb_opt = -1;
    c->req_tb_abort = 0;
}

/* =========================================================================
 * UI REQUEST / STATUS INTERFACE (non-blocking)
 * ========================================================================= */

void sa_core_menu_set(struct sa_core *c, int item, int val)
{
    if (!c || c->removed)
        return;
    switch (item) {
    case SA_ITEM_DOF_OPT:
        if (val == 0)
            c->req_dof_cancel = 1;
        else if (val > 0 && val < SA_DOF_OPT_COUNT)
            c->req_dof_opt = val;
        break;
    case SA_ITEM_STEP_OPT:
        if (val >= 0 && val < SA_STEP_OPT_COUNT)
            c->step_opt = (unsigned)val;
        break;
    case SA_ITEM_TB_SEC_OPT:
        if (val >= 0 && val < SA_TB_OPT_COUNT)
            c->req_tb_opt = val;
        break;
    case SA_ITEM_TB_CUSTOM_IDX:
        if (val >= 0 && val < TB_CUSTOM_COUNT)
            c->tb_custom_idx = (unsigned)val;
        break;
    case SA_ITEM_TB_MODE:
        if (val >= 0 && val < TB_MODE_COUNT)
            c->tb_mode = (unsigned)val;
        break;
    case SA_ITEM_DOF_ORDER:
        if (val >= 0 && val < SA_DOF_ORDER_COUNT)
            c->dof_order = (unsigned)val;
        break;
    case SA_ITEM_PROGRESS_OSD:
        if (val == 0 || val == 1)
            c->progress_osd = (unsigned)val;
        break;
    case SA_ITEM_BRK_MODE:
        if (val >= 0 && val < SA_BRK_MODE_COUNT)
            c->brk_mode = (unsigned)val;
        break;
    case SA_ITEM_BRK_EV_STEP:
        if (val >= 0 && val < SA_BRK_STEP_OPT_COUNT)
            c->brk_ev_step = (unsigned)val;
        break;
    case SA_ITEM_BRK_EV_NUM:
        if (val >= 0 && val < SA_BRK_EV_NUM_OPT_COUNT)
            c->brk_ev_num = (unsigned)val;
        break;
    case SA_ITEM_BRK_LUT_NUM:
        if (val >= 0 && val < SA_BRK_LUT_NUM_OPT_COUNT)
            c->brk_lut_num = (unsigned)val;
        break;
    case SA_ITEM_BRK_START:
        if (val == 1)
            c->req_brk_start = 1;
        else if (val == 0 && c->job == SA_JOB_BRK)
            c->req_brk_abort = 1;
        break;
    case SA_ITEM_IVL_COUNT_OPT:
        if (val >= 0 && val < SA_IVL_COUNT_OPT_COUNT)
            c->ivl_count_opt = (unsigned)val;
        break;
    case SA_ITEM_IVL_SEC_OPT:
        if (val >= 0 && val < SA_IVL_SEC_OPT_COUNT)
            c->ivl_sec_opt = (unsigned)val;
        break;
    case SA_ITEM_IVL_GAP_OPT:
        if (val >= 0 && val < SA_IVL_GAP_OPT_COUNT)
            c->ivl_gap_opt = (unsigned)val;
        break;
    case SA_ITEM_IVL_MF_LOCK:
        if (val == 0 || val == 1)
            c->ivl_mf_lock = (unsigned)val;
        break;
    case SA_ITEM_IVL_START:
        if (val == 1)
            c->req_ivl_start = 1;
        else if (val == 0 && c->job == SA_JOB_IVL)
            c->req_ivl_abort = 1;
        break;
    default:
        break;
    }
}

int sa_core_menu_get(const struct sa_core *c, int item)
{
    if (!c)
        return 0;
    switch (item) {
    case SA_ITEM_DOF_OPT:
    case SA_ITEM_TB_SEC_OPT:
        return 0;   /* one-shot selectors display option 0 ("关闭 / 停止") */
    case SA_ITEM_STEP_OPT:
        return (int)c->step_opt;
    case SA_ITEM_TB_CUSTOM_IDX:
        return (int)c->tb_custom_idx;
    case SA_ITEM_TB_MODE:
        return (int)c->tb_mode;
    case SA_ITEM_DOF_ORDER:
        return (int)c->dof_order;
    case SA_ITEM_PROGRESS_OSD:
        return (int)c->progress_osd;
    case SA_ITEM_BRK_MODE:
        return (int)c->brk_mode;
    case SA_ITEM_BRK_EV_STEP:
        return (int)c->brk_ev_step;
    case SA_ITEM_BRK_EV_NUM:
        return (int)c->brk_ev_num;
    case SA_ITEM_BRK_LUT_NUM:
        return (int)c->brk_lut_num;
    case SA_ITEM_IVL_COUNT_OPT:
        return (int)c->ivl_count_opt;
    case SA_ITEM_IVL_SEC_OPT:
        return (int)c->ivl_sec_opt;
    case SA_ITEM_IVL_GAP_OPT:
        return (int)c->ivl_gap_opt;
    case SA_ITEM_IVL_MF_LOCK:
        return (int)c->ivl_mf_lock;
    case SA_ITEM_BRK_START:
    case SA_ITEM_IVL_START:
    default:
        return 0;
    }
}

void sa_core_menu_exec(struct sa_core *c, int action)
{
    int cur, slot;
    unsigned p;
    if (!c || c->removed)
        return;
    switch (action) {
    case SA_EXEC_FMEM_SAVE_A:
    case SA_EXEC_FMEM_SAVE_B:
        slot = (action == SA_EXEC_FMEM_SAVE_A) ? 0 : 1;
        if (!c->ready_lens) {
            msg_set(c, "镜头距离接口未就绪");
            c->last_result_code = SA_RES_NOT_READY;
            return;
        }
        cur = cur_dist(c);
        if (cur < 0) {
            msg_set(c, "未检测到支持距离回读的镜头");
            c->last_result_code = SA_RES_NO_LENS_DIST;
            return;
        }
        c->fmem_dist[slot] = cur;
        c->last_result_code = SA_RES_OK;
        p = 0u;
        c->msg[0] = '\0';
        s_cat(c->msg, (unsigned)sizeof(c->msg), &p, slot ? "已记录焦点B (刻度 " : "已记录焦点A (刻度 ");
        s_u32(c->msg, (unsigned)sizeof(c->msg), &p, (unsigned)cur);
        s_cat(c->msg, (unsigned)sizeof(c->msg), &p, ")");
        log_ev(c, "SAFM_SV", (uint32_t)slot, (uint32_t)cur, 0u);
        break;
    case SA_EXEC_FMEM_GO_A:
        c->req_fmem_go = 1;
        break;
    case SA_EXEC_FMEM_GO_B:
        c->req_fmem_go = 2;
        break;
    case SA_EXEC_STOP_ALL:
        c->req_dof_cancel = 1;
        c->req_tb_abort = 1;
        c->req_tb_opt = -1;
        c->req_fmem_abort = 1;
        c->req_brk_abort = 1;
        c->req_ivl_abort = 1;
        c->req_brk_start = 0;
        c->req_ivl_start = 0;
        if (c->job == SA_JOB_NONE && !c->fmem_on) {
            release_all_keys(c);
            msg_set(c, "当前无进行中的拍摄任务");
        }
        break;
    default:
        break;
    }
}

int sa_core_item_grayout(const struct sa_core *c, int item)
{
    if (!c || c->removed)
        return 1;
    switch (item) {
    case SA_ITEM_DOF_OPT:
    case SA_ITEM_STEP_OPT:
        return !c->ready_lens || (c->job != SA_JOB_NONE && c->job != SA_JOB_DOF);
    case SA_ITEM_DOF_ORDER:
        return !c->ready_lens || c->job == SA_JOB_DOF;
    case SA_ITEM_PROGRESS_OSD:
        return 0;
    case SA_ITEM_TB_SEC_OPT:
        return !c->ready_basic || (c->job != SA_JOB_NONE && c->job != SA_JOB_TB);
    case SA_ITEM_TB_CUSTOM_IDX:
    case SA_ITEM_TB_MODE:
        return !c->ready_basic || c->job != SA_JOB_NONE;
    case SA_ITEM_BRK_MODE:
        return !c->ready_basic || c->job != SA_JOB_NONE;
    case SA_ITEM_BRK_EV_STEP:
    case SA_ITEM_BRK_EV_NUM:
        return !c->ready_basic || c->job != SA_JOB_NONE || c->brk_mode != 0u;
    case SA_ITEM_BRK_LUT_NUM:
        return !c->ready_basic || c->job != SA_JOB_NONE || c->brk_mode != 1u;
    case SA_ITEM_BRK_START:
        return !c->ready_basic || (c->job != SA_JOB_NONE && c->job != SA_JOB_BRK);
    case SA_ITEM_IVL_COUNT_OPT:
    case SA_ITEM_IVL_SEC_OPT:
    case SA_ITEM_IVL_GAP_OPT:
    case SA_ITEM_IVL_MF_LOCK:
        return !c->ready_basic || c->job != SA_JOB_NONE;
    case SA_ITEM_IVL_START:
        return !c->ready_basic || (c->job != SA_JOB_NONE && c->job != SA_JOB_IVL);
    default:
        return 0;
    }
}

const char *sa_core_status_msg(const struct sa_core *c)
{
    return c ? c->msg : "";
}

void sa_core_dof_status_line(const struct sa_core *c, char *dst, unsigned cap)
{
    unsigned p = 0u;
    if (!dst || !cap)
        return;
    dst[0] = '\0';
    if (!c) {
        s_cat(dst, cap, &p, "");
        return;
    }
    if (c->job == SA_JOB_DOF) {
        if (c->ds_mode != 0u) {
            s_cat(dst, cap, &p, c->ds_mode == 1u ? "线性近→远：" : "线性远→近：");
            s_cat(dst, cap, &p, "已完成 ");
            s_u32(dst, cap, &p, c->ds_shots_done);
            s_cat(dst, cap, &p, " / 目标 ");
            s_u32(dst, cap, &p, c->ds_total);
            s_cat(dst, cap, &p, " 张");
            return;
        }
        if (c->ds_phase == DS_PHASE_ARM_CENTER || c->ds_phase == DS_PHASE_WAIT_MENU) {
            s_cat(dst, cap, &p, "景深布防中：请按一次快门拍中心帧");
            return;
        }
        s_cat(dst, cap, &p, "景深步进中：剩余 ");
        s_u32(dst, cap, &p, c->ds_rem);
        s_cat(dst, cap, &p, " / 共 ");
        s_u32(dst, cap, &p, c->ds_total);
        s_cat(dst, cap, &p, " 张（开菜单可停）");
        return;
    }
    s_cat(dst, cap, &p, c->msg[0] ? c->msg : "选档位后自动退菜单，先拍中心帧再双向步进");
}

void sa_core_fmem_guide(const struct sa_core *c, int slot, char *dst, unsigned cap)
{
    unsigned p = 0u;
    if (!dst || !cap)
        return;
    dst[0] = '\0';
    if (!c || (slot != 0 && slot != 1)) {
        s_cat(dst, cap, &p, "");
        return;
    }
    if (c->fmem_on && (int)c->fmem_slot == slot) {
        s_cat(dst, cap, &p, "正在回位中... 目标刻度 ");
        s_u32(dst, cap, &p, (unsigned)c->fmem_target);
        return;
    }
    if (c->fmem_dist[slot] >= 0) {
        s_cat(dst, cap, &p, "已存刻度 ");
        s_u32(dst, cap, &p, (unsigned)c->fmem_dist[slot]);
        s_cat(dst, cap, &p, "（当前 ");
        {
            int cur = c->ops.focus_dist ? c->ops.focus_dist(c->ops.ctx) : -1;
            if (cur >= 0)
                s_u32(dst, cap, &p, (unsigned)cur);
            else
                s_cat(dst, cap, &p, "?");
        }
        s_cat(dst, cap, &p, "）");
        return;
    }
    s_cat(dst, cap, &p, "未记录：手动对焦到目标位置后点击记录");
}

void sa_core_tb_status_line(const struct sa_core *c, char *dst, unsigned cap)
{
    unsigned p = 0u;
    if (!dst || !cap)
        return;
    dst[0] = '\0';
    if (!c) {
        s_cat(dst, cap, &p, "");
        return;
    }
    if (c->job == SA_JOB_TB) {
        if (c->tb_state == TB_ST_EXPOSING) {
            uint32_t held_ms = c->last_now_ms - c->tb_start_ms;
            unsigned held_s = (held_ms < 0xffffffffu) ? (held_ms / 1000u) : 0u;
            s_cat(dst, cap, &p, "曝光中：约 ");
            s_u32(dst, cap, &p, held_s);
            s_cat(dst, cap, &p, "s / 目标 ");
            s_u32(dst, cap, &p, c->tb_cur_sec);
            s_cat(dst, cap, &p, "s（开菜单提前关门）");
            return;
        }
        if (c->tb_state == TB_ST_GAP) {
            s_cat(dst, cap, &p, "张间间隔中（已完成第 ");
            s_u32(dst, cap, &p, c->tb_mode == TB_MODE_HDR3 ? c->tb_step : c->tb_step);
            s_cat(dst, cap, &p, " 张；开菜单可停序列）");
            return;
        }
        s_cat(dst, cap, &p, "定时B门启动中（保持 M 档 + BULB）...");
        return;
    }
    s_cat(dst, cap, &p, c->msg[0] ? c->msg : "选曝光秒数即开始；需 M 档 + BULB，HDR 自动锁焦");
}

void sa_core_brk_status_line(const struct sa_core *c, char *dst, unsigned cap)
{
    unsigned p = 0u;
    if (!dst || !cap)
        return;
    dst[0] = '\0';
    if (!c) {
        s_cat(dst, cap, &p, "");
        return;
    }
    if (c->job == SA_JOB_BRK) {
        s_cat(dst, cap, &p, c->brk_mode ? "胶片包围中：已完成 " : "EV 包围中：已完成 ");
        s_u32(dst, cap, &p, c->brk_done);
        s_cat(dst, cap, &p, " / ");
        s_u32(dst, cap, &p, c->brk_total);
        s_cat(dst, cap, &p, " 张（结束自动恢复原参数）");
        return;
    }
    s_cat(dst, cap, &p, c->msg[0] ? c->msg :
          (c->brk_mode ? "胶片包围：逐张切换不同 LUT，拍完恢复原滤镜"
                       : "EV 包围：按 -步长→0→+步长 拍 3/5/7 张并恢复原 EV"));
}

void sa_core_ivl_status_line(const struct sa_core *c, char *dst, unsigned cap)
{
    unsigned p = 0u;
    if (!dst || !cap)
        return;
    dst[0] = '\0';
    if (!c) {
        s_cat(dst, cap, &p, "");
        return;
    }
    if (c->job == SA_JOB_IVL) {
        if (c->ivl_state == IVL_ST_EXP) {
            s_cat(dst, cap, &p, "延时曝光中：第 ");
            s_u32(dst, cap, &p, c->ivl_done + 1u);
            s_cat(dst, cap, &p, " / ");
            s_u32(dst, cap, &p, c->ivl_total);
            s_cat(dst, cap, &p, " 张");
            return;
        }
        s_cat(dst, cap, &p, "延时进行中：已完成 ");
        s_u32(dst, cap, &p, c->ivl_done);
        s_cat(dst, cap, &p, " / ");
        s_u32(dst, cap, &p, c->ivl_total);
        s_cat(dst, cap, &p, " 张（开菜单可安全停止）");
        return;
    }
    s_cat(dst, cap, &p, c->msg[0] ? c->msg :
          "设好张数/曝光/间隔后选立即开始；0秒档用相机当前快门");
}

int sa_core_progress_info(const struct sa_core *c, unsigned *done, unsigned *total, unsigned *kind)
{
    if (!c || c->removed || !c->progress_osd)
        return 0;
    if (done)
        *done = 0u;
    if (total)
        *total = 0u;
    if (kind)
        *kind = 0u;
    if (c->job == SA_JOB_DOF) {
        if (done)
            *done = c->ds_shots_done;
        if (total)
            *total = (c->ds_phase == DS_PHASE_ARM_CENTER || c->ds_phase == DS_PHASE_WAIT_MENU)
                     ? 0u : c->ds_total;
        if (kind)
            *kind = 1u;
        return 1;
    }
    if (c->job == SA_JOB_TB) {
        if (done)
            *done = c->tb_step;
        if (total)
            *total = (c->tb_mode == TB_MODE_HDR3) ? 3u : ((c->tb_mode == TB_MODE_SINGLE) ? 1u : 0u);
        if (kind)
            *kind = 2u;
        return 1;
    }
    if (c->job == SA_JOB_BRK) {
        if (done)
            *done = c->brk_done;
        if (total)
            *total = c->brk_total;
        if (kind)
            *kind = 3u;
        return 1;
    }
    if (c->job == SA_JOB_IVL) {
        if (done)
            *done = c->ivl_done;
        if (total)
            *total = c->ivl_total;
        if (kind)
            *kind = 4u;
        return 1;
    }
    return 0;
}
