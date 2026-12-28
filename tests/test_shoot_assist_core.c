/*
 * Host-side simulation tests for a7r3_shoot_assist_core.c.
 *
 * Build & run on PC:
 *   python -m ziglang cc -O2 -Wall -Wextra -Werror \
 *       local/modules/a7r3_shoot_assist_core.c tests/test_shoot_assist_core.c \
 *       -o build/test_shoot_assist_core.exe
 */

#include "../local/modules/a7r3_shoot_assist_core.h"
#include "../local/modules/a7r3_config_parse.h"

#ifdef SA_HOST_WIN32_SHIM
#include "host_win32_shim.h"
#else
#include <stdio.h>
#include <string.h>
#endif

static int g_checks = 0;
static int g_failures = 0;
static int g_tests = 0;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            g_failures++;                                                    \
            printf("  [FAIL] line %d: ", __LINE__);                           \
            printf(__VA_ARGS__);                                             \
            printf("\n");                                                    \
        }                                                                    \
    } while (0)

typedef struct {
    uint32_t now_ms;
    int menu_open;
    int menu_exit_broken;
    uint32_t exit_due_ms;
    int overlay_busy;

    int pm_focus_mode;       /* PM 17: default AF-C=2 */
    int pm_mf_assist;        /* PM 240: default 1 */
    int exposure_mode;       /* 4 = M */
    int exp_bulb;            /* 1 = BULB, 0 = non-BULB */
    uint32_t exp_nonbulb_ms;   /* shutter open ms when exp_bulb==0 (default 1500) */

    int pos;                 /* current focus scale */
    int near_lim, far_lim;   /* mechanical focus limits (scale units) */
    int motor_target;
    int dist_supported;

    int key_s1, key_s2;
    int phys_s2;
    uint32_t phys_release_ms;

    int exp_active;
    int curtain_open;
    int exp_is_bulb;
    uint32_t exp_start_ms;
    uint32_t exp_close_ms;
    int exp_start_pos;
    int exp_start_pm;
    uint32_t post_busy_until;
    uint32_t cooldown_until;

    int shots_count;
    uint32_t shot_dur_ms[128];
    int shot_pos[128];
    int shot_pm_focus[128];
    int shot_ev[128];
    int shot_lut[128];

    int ev_bias;        /* native ticks */
    int ev_step_type;   /* 3 => 1/2 EV, else 1/3 EV */
    int ev_calls;
    int lut_sel;        /* visible index: 0 = off, 1..lut_max-1 = looks */
    int lut_max;        /* visible count (1 => only off) */
    int lut_calls;

    int stop_capture_calls;
    int swh_calls;
    int exit_begin_calls;
} Sim;

static int iabs(int v) { return v < 0 ? -v : v; }

static int sim_s2_down(const Sim *s) { return s->key_s2 || s->phys_s2; }

static void sim_refresh_exposure(Sim *s)
{
    if (!s->exp_active && sim_s2_down(s) && s->now_ms >= s->cooldown_until) {
        s->exp_active = 1;
        s->curtain_open = 1;
        s->exp_is_bulb = s->exp_bulb;
        s->exp_start_ms = s->now_ms;
        s->exp_start_pos = s->pos;
        s->exp_start_pm = s->pm_focus_mode;
    }
    if (s->exp_active) {
        if (s->curtain_open) {
            int open_more = s->exp_is_bulb ? sim_s2_down(s)
                                           : ((s->now_ms - s->exp_start_ms) < s->exp_nonbulb_ms);
            if (!open_more) {
                s->curtain_open = 0;
                s->exp_close_ms = s->now_ms;
                s->post_busy_until = s->now_ms + 150u;
                s->cooldown_until = s->now_ms + 300u;
            }
        } else if (s->now_ms >= s->post_busy_until) {
            int idx = s->shots_count < 128 ? s->shots_count : 127;
            s->shot_dur_ms[idx] = s->exp_close_ms - s->exp_start_ms;
            s->shot_pos[idx] = s->exp_start_pos;
            s->shot_pm_focus[idx] = s->exp_start_pm;
            s->shot_ev[idx] = s->ev_bias;
            s->shot_lut[idx] = s->lut_sel;
            if (s->shots_count < 128)
                s->shots_count++;
            s->exp_active = 0;
        }
    }
}

static void sim_motor_step(Sim *s)
{
    int step = 2;   /* scale units per 20 ms tick */
    if (s->pos < s->motor_target) {
        s->pos += step;
        if (s->pos > s->motor_target)
            s->pos = s->motor_target;
    } else if (s->pos > s->motor_target) {
        s->pos -= step;
        if (s->pos < s->motor_target)
            s->pos = s->motor_target;
    }
}

static int sim_pm_get(void *ctx, int proc, int *out)
{
    Sim *s = (Sim *)ctx;
    if (proc == SA_PM_FOCUS_MODE) {
        *out = s->pm_focus_mode;
        return 1;
    }
    if (proc == SA_PM_MF_ASSIST) {
        *out = s->pm_mf_assist;
        return 1;
    }
    return 0;
}

static void sim_pm_set(void *ctx, int proc, int val)
{
    Sim *s = (Sim *)ctx;
    if (proc == SA_PM_FOCUS_MODE)
        s->pm_focus_mode = val;
    else if (proc == SA_PM_MF_ASSIST)
        s->pm_mf_assist = val;
}

static int sim_focus_dist(void *ctx)
{
    Sim *s = (Sim *)ctx;
    return s->dist_supported ? s->pos : -1;
}

static int sim_focus_swh(void *ctx, int arg1, int dir)
{
    Sim *s = (Sim *)ctx;
    int d = 1, t;
    s->swh_calls++;
    if (arg1 == 2) d = 2;
    else if (arg1 == 3) d = 3;
    else if (arg1 == 4) d = 6;
    else if (arg1 >= 5) d = 9;
    t = s->pos + (dir == 1 ? d : -d);
    if (t < s->near_lim) t = s->near_lim;
    if (t > s->far_lim) t = s->far_lim;
    s->motor_target = t;
    return 0;
}

static int sim_capture_status(void *ctx)
{
    Sim *s = (Sim *)ctx;
    if (!s->exp_active)
        return 0;
    return s->curtain_open ? 2 : 3;
}

static int sim_exposure_mode(void *ctx)
{
    return ((Sim *)ctx)->exposure_mode;
}

static void sim_stop_capture(void *ctx, int mode)
{
    (void)mode;
    ((Sim *)ctx)->stop_capture_calls++;
}

static int sim_send_key(void *ctx, uint32_t code, uint32_t state)
{
    Sim *s = (Sim *)ctx;
    if (code == SA_KEY_BLE_S1)
        s->key_s1 = (int)state;
    else if (code == SA_KEY_BLE_S2)
        s->key_s2 = (int)state;
    sim_refresh_exposure(s);
    return 0;
}

static int sim_menu_is_open(void *ctx)
{
    return ((Sim *)ctx)->menu_open;
}

static void sim_menu_exit_begin(void *ctx)
{
    Sim *s = (Sim *)ctx;
    s->exit_begin_calls++;
    s->exit_due_ms = s->now_ms + 60u;
}

static int sim_menu_exit_step(void *ctx, uint32_t now_ms)
{
    Sim *s = (Sim *)ctx;
    if (!s->menu_exit_broken && s->exit_due_ms && now_ms >= s->exit_due_ms) {
        s->menu_open = 0;
        s->exit_due_ms = 0;
    }
    return !s->menu_open;
}

static int sim_overlay_busy(void *ctx)
{
    return ((Sim *)ctx)->overlay_busy;
}

static int sim_ev_get(void *ctx) { return ((Sim *)ctx)->ev_bias; }
static int sim_ev_set(void *ctx, int val) { Sim *s = (Sim *)ctx; s->ev_bias = val; s->ev_calls++; return 0; }
static int sim_ev_step_type(void *ctx) { return ((Sim *)ctx)->ev_step_type; }
static int sim_lut_count(void *ctx) { return ((Sim *)ctx)->lut_max; }
static int sim_lut_get(void *ctx) { return ((Sim *)ctx)->lut_sel; }
static int sim_lut_set(void *ctx, int idx) { Sim *s = (Sim *)ctx; s->lut_sel = idx; s->lut_calls++; return 0; }

static void sim_init(Sim *s)
{
    memset(s, 0, sizeof(*s));
    s->pm_focus_mode = 2;    /* AF-C */
    s->pm_mf_assist = 1;     /* MF assist on */
    s->exposure_mode = 4;    /* M */
    s->exp_bulb = 1;
    s->exp_nonbulb_ms = 1500u;
    s->pos = 200;
    s->motor_target = 200;
    s->near_lim = 50;
    s->far_lim = 400;
    s->dist_supported = 1;
    s->menu_open = 1;
    s->ev_bias = 0;
    s->ev_step_type = 1;
    s->lut_sel = 0;
    s->lut_max = 5;
}

static void sim_core_init(struct sa_core *c, Sim *s, int r_basic, int r_lens)
{
    struct sa_ops ops;
    memset(&ops, 0, sizeof(ops));
    ops.ctx = s;
    ops.pm_get = sim_pm_get;
    ops.pm_set = sim_pm_set;
    ops.focus_dist = sim_focus_dist;
    ops.focus_swh = sim_focus_swh;
    ops.capture_status = sim_capture_status;
    ops.exposure_mode = sim_exposure_mode;
    ops.stop_capture = sim_stop_capture;
    ops.send_key = sim_send_key;
    ops.menu_is_open = sim_menu_is_open;
    ops.menu_exit_begin = sim_menu_exit_begin;
    ops.menu_exit_step = sim_menu_exit_step;
    ops.other_overlay_busy = sim_overlay_busy;
    ops.ev_get = sim_ev_get;
    ops.ev_set = sim_ev_set;
    ops.ev_step_type = sim_ev_step_type;
    ops.lut_count = sim_lut_count;
    ops.lut_get = sim_lut_get;
    ops.lut_set = sim_lut_set;
    sa_core_init(c, &ops, r_basic, r_lens);
}

static void run_ms(Sim *s, struct sa_core *c, uint32_t duration_ms)
{
    uint32_t end = s->now_ms + duration_ms;
    while (s->now_ms < end) {
        s->now_ms += 20u;
        if (s->phys_s2 && s->now_ms >= s->phys_release_ms)
            s->phys_s2 = 0;
        sa_core_tick(c, s->now_ms);
        sim_motor_step(s);
        sim_refresh_exposure(s);
    }
}

static int run_until_idle(Sim *s, struct sa_core *c, uint32_t max_ms)
{
    uint32_t spent = 300u;
    run_ms(s, c, 300u);   /* allow worker queue requests to start the job first */
    while (spent < max_ms) {
        if (c->job == SA_JOB_NONE && !c->fmem_on) {
            run_ms(s, c, 200u);
            return 1;
        }
        run_ms(s, c, 20u);
        spent += 20u;
    }
    return (c->job == SA_JOB_NONE && !c->fmem_on);
}

static void phys_center_shot(Sim *s, struct sa_core *c)
{
    /* Wait until armed & idle seen, then press physical shutter for 160 ms. */
    uint32_t guard = 0u;
    while (c->ds_phase != 7u && guard < 10000u) {
        run_ms(s, c, 100u);
        guard += 100u;
    }
    run_ms(s, c, 200u);
    s->phys_s2 = 1;
    s->phys_release_ms = s->now_ms + 160u;
    sim_refresh_exposure(s);
}

static void test_tables(void)
{
    struct sa_core c;
    Sim s;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    g_tests++;
    CHECK(sa_tb_preset_seconds(1) == 5u, "preset 1 = 5s");
    CHECK(sa_tb_preset_seconds(12) == 300u, "preset 12 = 300s");
    CHECK(sa_tb_preset_seconds(0) == 0u, "preset 0 invalid");
    CHECK(sa_tb_custom_seconds(0) == 1u, "custom 0 = 1s");
    CHECK(sa_tb_custom_seconds(10) == 20u, "custom 10 = 20s");
    CHECK(sa_tb_custom_seconds(32) == 600u, "custom 32 = 600s");
    CHECK(sa_tb_frame_seconds(5u, 0u) == 1u, "T/4 of 5 clamped to 1");
    CHECK(sa_tb_frame_seconds(20u, 0u) == 5u, "T/4 of 20 = 5");
    CHECK(sa_tb_frame_seconds(20u, 2u) == 80u, "4T of 20 = 80");
    CHECK(sa_tb_frame_seconds(300u, 2u) == 600u, "4T of 300 clamped to 600");
    CHECK(sa_core_menu_get(&c, SA_ITEM_STEP_OPT) == 1, "default step_opt = 1");
}

static void test_dof_two_way(void)
{
    struct sa_core c;
    Sim s;
    uint32_t center;
    int i;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    g_tests++;
    CHECK(sa_core_item_grayout(&c, SA_ITEM_DOF_OPT) == 0, "DOF available");

    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 2); /* k=3 -> 7 frames */
    run_ms(&s, &c, 15000u);   /* menu closes + auto arms; user has not pressed yet */
    CHECK(c.job == SA_JOB_DOF, "DOF armed waiting center frame");
    CHECK(s.pm_focus_mode == SA_PM_VALUE_MF, "switched to MF while armed");
    CHECK(s.pm_mf_assist == 0, "MF assist off while armed");

    phys_center_shot(&s, &c);
    CHECK(run_until_idle(&s, &c, 180000u), "DOF finished within time budget");
    CHECK(c.last_result_code == SA_RES_OK, "DOF result OK, got %d msg=%s", c.last_result_code, c.msg);
    CHECK(s.shots_count == 7, "expected 7 shots (center+3near+3far), got %d", s.shots_count);
    center = (uint32_t)s.shot_pos[0];
    for (i = 1; i <= 3; i++)
        CHECK(s.shot_pos[i] < s.shot_pos[i - 1], "near leg monotonic at %d: %d vs %d", i, s.shot_pos[i], s.shot_pos[i - 1]);
    for (i = 4; i < 7; i++) {
        if (i == 4)
            CHECK(s.shot_pos[i] > (int)center + 4, "far leg starts past center: %d vs %u", s.shot_pos[i], center);
        else
            CHECK(s.shot_pos[i] > s.shot_pos[i - 1], "far leg monotonic at %d", i);
    }
    CHECK(iabs(s.pos - (int)center) <= 2, "returned to center: pos=%d center=%u", s.pos, center);
    CHECK(s.pm_focus_mode == 2, "AF-C restored, got %d", s.pm_focus_mode);
    CHECK(s.pm_mf_assist == 1, "MF assist restored, got %d", s.pm_mf_assist);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "shutter keys released");
}

static void test_dof_far_only_and_wall(void)
{
    struct sa_core c;
    Sim s;
    int i;
    /* Far-only preset opt 5 (k=3 -> 4 shots), coarse step */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    g_tests++;
    sa_core_menu_set(&c, SA_ITEM_STEP_OPT, 2); /* large step arg1=5 */
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 5);
    phys_center_shot(&s, &c);
    CHECK(run_until_idle(&s, &c, 120000u), "far-only DOF finished");
    CHECK(c.last_result_code == SA_RES_OK, "far-only OK, msg=%s", c.msg);
    CHECK(s.shots_count == 4, "far-only expected 4 shots, got %d", s.shots_count);
    for (i = 1; i < 4; i++)
        CHECK(s.shot_pos[i] > s.shot_pos[i - 1], "far-only increasing at %d", i);
    CHECK(iabs(s.pos - s.shot_pos[0]) <= 2, "far-only returned near center");

    /* Near-wall early stop: start 6 units above near limit so near frame 1 lands
     * exactly on limit 50 and near frame 2 hits the wall (0 movement). */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.pos = 56;
    s.motor_target = 56;
    s.near_lim = 50;
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 2); /* k=2, nominal 5 shots */
    phys_center_shot(&s, &c);
    CHECK(run_until_idle(&s, &c, 120000u), "wall-hit DOF finished cleanly");
    CHECK(c.last_result_code == SA_RES_OK, "wall-hit DOF result OK, msg=%s", c.msg);
    /* opt 2 => k=3 (nominal 7); near wall skips remaining 2 near frames, far 3 kept. */
    CHECK(s.shots_count == 5, "wall-hit skipped 2 near frames: expected 5 shots, got %d", s.shots_count);
    CHECK(s.shot_pos[1] == 50, "near shot reached near limit 50, got %d", s.shot_pos[1]);
    CHECK(s.shot_pos[2] > 56 && s.shot_pos[4] > s.shot_pos[2], "far leg intact after near wall");
    CHECK(iabs(s.pos - 56) <= 2, "wall-hit returned to center 56, got %d", s.pos);
    CHECK(s.pm_focus_mode == 2 && s.pm_mf_assist == 1, "wall-hit PM restored");
}

static void test_dof_aborts(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;
    /* Center frame wait timeout (3000 * 100 ms = 300 s) */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 1);
    run_ms(&s, &c, 306000u);
    CHECK(c.job == SA_JOB_NONE, "center timeout clears job");
    CHECK(c.last_result_code == SA_RES_TIMEOUT, "center timeout code %d", c.last_result_code);
    CHECK(s.pm_focus_mode == 2 && s.pm_mf_assist == 1, "timeout PM restored");

    /* Menu open mid-run aborts DOF */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 4); /* k=10, 21 frames */
    phys_center_shot(&s, &c);
    run_ms(&s, &c, 20000u);
    CHECK(s.shots_count >= 2, "DOF in progress, shots=%d", s.shots_count);
    s.menu_open = 1;
    run_ms(&s, &c, 500u);
    CHECK(c.job == SA_JOB_NONE, "menu open aborted DOF");
    CHECK(c.last_result_code == SA_RES_ABORT_MENU, "abort code = ABORT_MENU, got %d", c.last_result_code);
    CHECK(s.pm_focus_mode == 2 && s.key_s1 == 0 && s.key_s2 == 0, "abort restored PM & released keys");

    /* Lens symbol not available -> greyed out & rejected */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 0);
    CHECK(sa_core_item_grayout(&c, SA_ITEM_DOF_OPT) == 1, "DOF greyed when lens unsupported");
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 1);
    run_ms(&s, &c, 200u);
    CHECK(c.job == SA_JOB_NONE && c.last_result_code == SA_RES_NOT_READY, "DOF not-ready rejected");
}

static void test_fmem(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);

    /* Recall before save -> error */
    sa_core_menu_exec(&c, SA_EXEC_FMEM_GO_A);
    run_ms(&s, &c, 100u);
    CHECK(c.last_result_code == SA_RES_NO_SAVED_SLOT, "unset slot A rejected");
    CHECK(!c.fmem_on, "FMEM not running");

    /* Save A=150, B=230 */
    s.pos = 150;
    s.motor_target = 150;
    sa_core_menu_exec(&c, SA_EXEC_FMEM_SAVE_A);
    s.pos = 230;
    s.motor_target = 230;
    sa_core_menu_exec(&c, SA_EXEC_FMEM_SAVE_B);
    CHECK(c.fmem_dist[0] == 150 && c.fmem_dist[1] == 230, "slots saved A=%d B=%d", c.fmem_dist[0], c.fmem_dist[1]);

    /* Recall A from 90 */
    s.pos = 90;
    s.motor_target = 90;
    sa_core_menu_exec(&c, SA_EXEC_FMEM_GO_A);
    run_ms(&s, &c, 20u);
    CHECK(c.fmem_on == 1, "FMEM recall started");
    CHECK(s.pm_focus_mode == SA_PM_VALUE_MF, "FMEM locked MF");
    CHECK(run_until_idle(&s, &c, 60000u), "FMEM A recall finished");
    CHECK(iabs(s.pos - 150) <= 1, "recalled A within deadband: pos=%d", s.pos);
    CHECK(c.last_result_code == SA_RES_OK, "FMEM A result OK");
    CHECK(s.pm_focus_mode == 2 && s.pm_mf_assist == 1, "FMEM restored AF-C and MF-assist");

    /* Recall B from 320 */
    s.pos = 320;
    s.motor_target = 320;
    sa_core_menu_exec(&c, SA_EXEC_FMEM_GO_B);
    CHECK(run_until_idle(&s, &c, 60000u), "FMEM B recall finished");
    CHECK(iabs(s.pos - 230) <= 1, "recalled B within deadband: pos=%d", s.pos);
    CHECK(s.pm_focus_mode == 2, "FMEM B restored focus mode");

    /* Unsupported readback */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 0);
    sa_core_menu_exec(&c, SA_EXEC_FMEM_SAVE_A);
    CHECK(c.last_result_code == SA_RES_NOT_READY, "save on unsupported lens rejected");

    /* FMEM abort via STOP_ALL */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.pos = 150;
    sa_core_menu_exec(&c, SA_EXEC_FMEM_SAVE_A);
    s.pos = 320;
    s.motor_target = 320;
    sa_core_menu_exec(&c, SA_EXEC_FMEM_GO_A);
    run_ms(&s, &c, 300u);
    sa_core_menu_exec(&c, SA_EXEC_STOP_ALL);
    run_ms(&s, &c, 200u);
    CHECK(!c.fmem_on, "STOP_ALL aborted FMEM recall");
    CHECK(s.pm_focus_mode == 2, "FMEM abort restored focus mode");
}

static void test_tb_single(void)
{
    struct sa_core c;
    Sim s;
    char line[128];
    g_tests++;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_TB_MODE, TB_MODE_SINGLE);
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 5); /* preset 5 = 30 s? preset table: 1=5,2=10,3=15,4=20,5=30 */
    run_ms(&s, &c, 2000u);
    CHECK(!s.menu_open, "TB exited menu");
    CHECK(c.tb_state == 4u, "TB in EXPOSING state, state=%u", c.tb_state);
    sa_core_tb_status_line(&c, line, sizeof(line));
    CHECK(strstr(line, "曝光中") != NULL, "TB live status shows exposure: %s", line);
    CHECK(run_until_idle(&s, &c, 60000u), "TB single finished");
    CHECK(c.last_result_code == SA_RES_OK, "TB single result OK: %s", c.msg);
    CHECK(s.shots_count == 1, "TB single 1 shot, got %d", s.shots_count);
    CHECK(s.shot_dur_ms[0] >= 30000u && s.shot_dur_ms[0] <= 30150u,
          "TB single held S2 for ~30000ms, got %u", s.shot_dur_ms[0]);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "TB single released all keys");
}

static void test_tb_hdr3(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.pm_focus_mode = 2; /* AF-C: must lock MF on frames 2 & 3, restore after */
    sa_core_menu_set(&c, SA_ITEM_TB_MODE, TB_MODE_HDR3);
    sa_core_menu_set(&c, SA_ITEM_TB_CUSTOM_IDX, 10); /* 20 s */
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, SA_TB_OPT_CUSTOM);

    CHECK(run_until_idle(&s, &c, 200000u), "HDR3 sequence completed");
    CHECK(c.last_result_code == SA_RES_OK, "HDR3 OK, msg=%s", c.msg);
    CHECK(s.shots_count == 3, "HDR3 3 shots, got %d", s.shots_count);
    CHECK(s.shot_dur_ms[0] >= 5000u && s.shot_dur_ms[0] <= 5150u, "HDR1 T/4=5s got %u", s.shot_dur_ms[0]);
    CHECK(s.shot_dur_ms[1] >= 20000u && s.shot_dur_ms[1] <= 20150u, "HDR2 T=20s got %u", s.shot_dur_ms[1]);
    CHECK(s.shot_dur_ms[2] >= 80000u && s.shot_dur_ms[2] <= 80150u, "HDR3 4T=80s got %u", s.shot_dur_ms[2]);
    CHECK(s.shot_pm_focus[0] == 2, "frame 1 started before MF lock (AF-C), got %d", s.shot_pm_focus[0]);
    CHECK(s.shot_pm_focus[1] == SA_PM_VALUE_MF, "frame 2 locked in MF, got %d", s.shot_pm_focus[1]);
    CHECK(s.shot_pm_focus[2] == SA_PM_VALUE_MF, "frame 3 locked in MF, got %d", s.shot_pm_focus[2]);
    CHECK(s.pm_focus_mode == 2, "HDR3 restored original AF-C, got %d", s.pm_focus_mode);
    CHECK(c.tb_mf_saved == 0, "MF lock flag cleared");
}

static void test_tb_startrail_and_abort(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_TB_MODE, TB_MODE_STARTRAIL);
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 2); /* 10 s */
    run_ms(&s, &c, 12500u);  /* first 10 s frame + processing done, in 2 s gap */
    CHECK(c.job == SA_JOB_TB, "star-trail still looping after frame 1");
    CHECK(s.shots_count == 1, "star-trail 1 frame done, got %d", s.shots_count);
    s.menu_open = 1;         /* opening MENU during interval stops safely */
    run_ms(&s, &c, 300u);
    CHECK(c.job == SA_JOB_NONE, "menu open stopped star-trail");
    CHECK(c.last_result_code == SA_RES_ABORT_USER, "star-trail abort code %d", c.last_result_code);
    CHECK(s.pm_focus_mode == 2, "star-trail MF lock restored AF-C");
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "star-trail keys released");
}

static void test_tb_non_bulb_guard(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;   /* shutter NOT set to BULB: auto closes after 1.5 s */
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 7); /* 60 s */
    CHECK(run_until_idle(&s, &c, 15000u), "non-BULB guard stopped early without hanging");
    CHECK(c.last_result_code == SA_RES_TB_NOT_BULB, "expected TB_NOT_BULB code, got %d (%s)", c.last_result_code, c.msg);
    CHECK(s.shot_dur_ms[0] < 10000u, "frame did not run for full 60s (%u ms)", s.shot_dur_ms[0]);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "non-BULB guard released keys");
}

static void test_tb_rejects_and_safety(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;
    /* Wrong exposure mode (A mode = 0) */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exposure_mode = 0;
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 1);
    run_ms(&s, &c, 200u);
    CHECK(c.job == SA_JOB_NONE && c.last_result_code == SA_RES_BAD_MODE, "non-M mode rejected");
    CHECK(!s.key_s1 && !s.key_s2, "no shutter pressed on bad mode");

    /* Overlay busy rejects start */
    s.exposure_mode = 4;
    s.overlay_busy = 1;
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 1);
    run_ms(&s, &c, 200u);
    CHECK(c.last_result_code == SA_RES_OTHER_OVERLAY, "overlay busy rejected");

    /* Menu exit failure times out cleanly */
    s.overlay_busy = 0;
    s.menu_open = 1;
    s.menu_exit_broken = 1;
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 1);
    run_ms(&s, &c, 10000u);
    CHECK(c.job == SA_JOB_NONE && c.last_result_code == SA_RES_EXIT_MENU_FAIL,
          "menu exit failure aborted TB, code=%d", c.last_result_code);

    /* Busy mutex: TB running -> DOF and FMEM rejected; STOP_ALL aborts TB */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 8); /* 90 s */
    run_ms(&s, &c, 4000u);
    CHECK(c.job == SA_JOB_TB, "TB active before mutex tests");
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 1);
    run_ms(&s, &c, 200u);
    CHECK(c.last_result_code == SA_RES_BUSY && c.job == SA_JOB_TB, "DOF blocked while TB busy");
    sa_core_menu_exec(&c, SA_EXEC_STOP_ALL);
    run_ms(&s, &c, 500u);
    CHECK(c.job == SA_JOB_NONE, "STOP_ALL stopped TB");
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "STOP_ALL released shutter keys");

    /* Module unload mid-exposure restores keys & settings */
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 7);
    run_ms(&s, &c, 4000u);
    CHECK(c.job == SA_JOB_TB && s.key_s1 == 1, "second TB exposing before remove");
    /* Opening MENU mid-exposure must close shutter AND end the sequence */
    s.menu_open = 1;
    run_ms(&s, &c, 1500u);
    CHECK(c.job == SA_JOB_NONE, "menu open during exposure ends TB sequence");
    CHECK(c.last_result_code == SA_RES_ABORT_USER, "menu-open TB abort code %d", c.last_result_code);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "menu-open early close released keys");

    /* Final remove test from a fresh in-progress exposure */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 7);
    run_ms(&s, &c, 4000u);
    CHECK(c.job == SA_JOB_TB && s.key_s1 == 1, "fresh TB exposing before remove");
    sa_core_remove(&c);
    CHECK(c.removed == 1 && s.key_s1 == 0 && s.key_s2 == 0, "remove released shutter");
    CHECK(c.pm_saved == 0, "remove restored saved PM params");
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 5);
    run_ms(&s, &c, 200u);
    CHECK(c.job == SA_JOB_NONE, "removed module ignores new requests");
}


static void test_dof_linear_orders(void)
{
    struct sa_core c;
    Sim s;
    unsigned done = 0u, total = 0u, kind = 0u;
    int i;
    g_tests++;

    /* Order 1: linear near -> far, no center pre-shot, strictly increasing. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_DOF_ORDER, 1);
    CHECK(sa_core_menu_get(&c, SA_ITEM_DOF_ORDER) == 1, "dof_order persisted 1");
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 2);   /* k=3 -> 7 shots */
    run_ms(&s, &c, 4000u);
    CHECK(sa_core_progress_info(&c, &done, &total, &kind) == 1, "DOF progress info active");
    CHECK(kind == 1u && total == 7u, "linear DOF total known immediately: kind=%u total=%u", kind, total);
    CHECK(run_until_idle(&s, &c, 150000u), "linear near->far finished");
    CHECK(c.last_result_code == SA_RES_OK, "linear near->far OK: %s", c.msg);
    CHECK(s.shots_count == 7, "linear near->far expected 7 shots, got %d", s.shots_count);
    for (i = 1; i < s.shots_count; i++)
        CHECK(s.shot_pos[i] > s.shot_pos[i - 1], "monotonic near->far at %d: %d vs %d", i, s.shot_pos[i], s.shot_pos[i - 1]);
    CHECK(s.shot_pos[0] < 200, "first linear shot below P0: %d", s.shot_pos[0]);
    CHECK(iabs(s.pos - 200) <= 3, "linear returned to initial P0=200, got %d", s.pos);
    CHECK(s.pm_focus_mode == 2 && s.pm_mf_assist == 1, "linear restored AF-C and MF assist");

    /* Order 2: linear far -> near, strictly decreasing. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_DOF_ORDER, 2);
    sa_core_menu_set(&c, SA_ITEM_DOF_OPT, 2);
    CHECK(run_until_idle(&s, &c, 150000u), "linear far->near finished");
    CHECK(c.last_result_code == SA_RES_OK, "linear far->near OK: %s", c.msg);
    CHECK(s.shots_count == 7, "linear far->near expected 7 shots, got %d", s.shots_count);
    for (i = 1; i < s.shots_count; i++)
        CHECK(s.shot_pos[i] < s.shot_pos[i - 1], "monotonic far->near at %d: %d vs %d", i, s.shot_pos[i], s.shot_pos[i - 1]);
    CHECK(iabs(s.pos - 200) <= 3, "far->near returned to initial P0=200, got %d", s.pos);

    /* Progress window off suppresses OSD info. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    sa_core_menu_set(&c, SA_ITEM_PROGRESS_OSD, 0);
    sa_core_menu_set(&c, SA_ITEM_TB_SEC_OPT, 1);
    run_ms(&s, &c, 1500u);
    CHECK(c.job == SA_JOB_TB && sa_core_progress_info(&c, &done, &total, &kind) == 0,
          "progress_osd=0 hides overlay info while TB running");
    sa_core_menu_exec(&c, SA_EXEC_STOP_ALL);
    run_ms(&s, &c, 500u);
}

static void test_brk_ev(void)
{
    struct sa_core c;
    Sim s;
    g_tests++;

    /* A-mode 5-frame bracket with 2 native ticks step around ev0=+3. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exposure_mode = 0;   /* A mode (non-M must be accepted for EV bracket) */
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.ev_bias = 3;
    s.ev_step_type = 1;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 0);
    sa_core_menu_set(&c, SA_ITEM_BRK_EV_STEP, 1);
    sa_core_menu_set(&c, SA_ITEM_BRK_EV_NUM, 1);
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    CHECK(run_until_idle(&s, &c, 90000u), "EV bracket 5 frames completed");
    CHECK(c.last_result_code == SA_RES_OK, "EV bracket OK: %s", c.msg);
    CHECK(s.shots_count == 5, "EV bracket expected 5 shots, got %d", s.shots_count);
    {
        const int expect[5] = { -1, 1, 3, 5, 7 };
        int i;
        for (i = 0; i < 5; i++)
            CHECK(s.shot_ev[i] == expect[i], "EV shot %d expected %d got %d", i, expect[i], s.shot_ev[i]);
    }
    CHECK(s.ev_bias == 3, "EV bias restored to original 3, got %d", s.ev_bias);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "EV bracket keys released");

    /* 1/2 EV camera (step_type=3 => lim=10 ticks) upper clamp. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.ev_step_type = 3;
    s.ev_bias = 9;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 0);
    sa_core_menu_set(&c, SA_ITEM_BRK_EV_STEP, 2);  /* 3 ticks per step */
    sa_core_menu_set(&c, SA_ITEM_BRK_EV_NUM, 0);   /* 3 shots */
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    CHECK(run_until_idle(&s, &c, 60000u), "half-EV bracket completed");
    CHECK(s.shots_count == 3, "half-EV 3 shots got %d", s.shots_count);
    CHECK(s.shot_ev[0] == 6 && s.shot_ev[1] == 9 && s.shot_ev[2] == 10,
          "half-EV clamp sequence 6,9,10 got %d,%d,%d", s.shot_ev[0], s.shot_ev[1], s.shot_ev[2]);
    CHECK(s.ev_bias == 9, "half-EV original EV restored");

    /* Pure target helper unit checks. */
    CHECK(sa_brk_ev_target(0, 0, 3, 1, 15) == -1, "target helper idx0");
    CHECK(sa_brk_ev_target(0, 2, 3, 1, 15) == 1, "target helper idx2");
    CHECK(sa_brk_ev_step_ticks(2, 3) == 3, "step ticks opt2 = 3");
    CHECK(sa_brk_ev_count(2) == 7 && sa_brk_lut_count(3) == 6, "count tables");
    CHECK(sa_ivl_count(0) == 10 && sa_ivl_sec_value(0) == 0u && sa_ivl_gap_ms(1) == 2000u,
          "ivl tables basic");
}

static void test_brk_lut_and_abort(void)
{
    struct sa_core c;
    Sim s;
    int i;
    g_tests++;

    /* LUT cycle over 4 looks (indices 1..4) starting from saved lut0=2. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.lut_max = 5;   /* visible 0..4 (off + 4 looks) */
    s.lut_sel = 2;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 1);
    sa_core_menu_set(&c, SA_ITEM_BRK_LUT_NUM, 3);   /* 6 frames */
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    CHECK(run_until_idle(&s, &c, 90000u), "LUT bracket completed");
    CHECK(c.last_result_code == SA_RES_OK, "LUT bracket OK: %s", c.msg);
    CHECK(s.shots_count == 6, "LUT bracket 6 shots got %d", s.shots_count);
    {
        const int expect[6] = { 2, 3, 4, 1, 2, 3 };
        for (i = 0; i < 6; i++)
            CHECK(s.shot_lut[i] == expect[i], "LUT shot %d expected %d got %d", i, expect[i], s.shot_lut[i]);
    }
    CHECK(s.lut_sel == 2, "original LUT index 2 restored, got %d", s.lut_sel);

    /* LUT mode with only 'off' loaded -> rejected cleanly. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.lut_max = 1;
    s.lut_sel = 0;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 1);
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    run_ms(&s, &c, 300u);
    CHECK(c.job == SA_JOB_NONE && c.last_result_code == SA_RES_NOT_READY, "empty LUT rejected");
    CHECK(s.shots_count == 0, "empty LUT did not shoot");

    /* MENU open mid-EV-bracket restores original EV immediately. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.ev_bias = -5;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 0);
    sa_core_menu_set(&c, SA_ITEM_BRK_EV_NUM, 2);  /* 7 shots */
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    run_ms(&s, &c, 3500u);
    CHECK(c.job == SA_JOB_BRK && s.ev_bias != -5, "EV bracket modified EV during run: %d", s.ev_bias);
    s.menu_open = 1;
    run_ms(&s, &c, 500u);
    CHECK(c.job == SA_JOB_NONE, "MENU stopped EV bracket");
    CHECK(s.ev_bias == -5, "MENU abort restored original EV -5, got %d", s.ev_bias);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "MENU abort released shutter keys");

    /* STOP_ALL mid-LUT-bracket restores LUT. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.lut_sel = 3;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 1);
    sa_core_menu_set(&c, SA_ITEM_BRK_LUT_NUM, 3);
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    run_ms(&s, &c, 2200u);
    CHECK(c.job == SA_JOB_BRK && s.lut_sel != 3, "LUT bracket switched LUT during run: %d", s.lut_sel);
    sa_core_menu_exec(&c, SA_EXEC_STOP_ALL);
    run_ms(&s, &c, 500u);
    CHECK(c.job == SA_JOB_NONE && s.lut_sel == 3, "STOP_ALL restored original LUT 3, got %d", s.lut_sel);

    /* remove() mid-bracket also restores EV. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.ev_bias = 2;
    sa_core_menu_set(&c, SA_ITEM_BRK_MODE, 0);
    sa_core_menu_set(&c, SA_ITEM_BRK_START, 1);
    run_ms(&s, &c, 2000u);
    sa_core_remove(&c);
    CHECK(s.ev_bias == 2 && s.key_s1 == 0 && s.key_s2 == 0, "remove mid-bracket restored EV & keys");
}

static void test_interval_timer(void)
{
    struct sa_core c;
    Sim s;
    int i;
    g_tests++;

    /* Camera current shutter mode (0s option) works in A mode & non-BULB. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exposure_mode = 0;   /* A mode */
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 160u;
    s.pm_focus_mode = 2;
    sa_core_menu_set(&c, SA_ITEM_IVL_COUNT_OPT, 0);  /* 10 shots */
    sa_core_menu_set(&c, SA_ITEM_IVL_SEC_OPT, 0);    /* camera current shutter */
    sa_core_menu_set(&c, SA_ITEM_IVL_GAP_OPT, 0);    /* 1 s gap */
    sa_core_menu_set(&c, SA_ITEM_IVL_MF_LOCK, 1);
    sa_core_menu_set(&c, SA_ITEM_IVL_START, 1);
    CHECK(run_until_idle(&s, &c, 120000u), "auto-shutter interval 10 shots completed");
    CHECK(c.last_result_code == SA_RES_OK, "IVL auto-shutter OK: %s", c.msg);
    CHECK(s.shots_count == 10, "IVL expected 10 shots, got %d", s.shots_count);
    for (i = 0; i < s.shots_count; i++) {
        CHECK(s.shot_dur_ms[i] >= 140u && s.shot_dur_ms[i] <= 240u, "IVL click duration %u at %d", s.shot_dur_ms[i], i);
        CHECK(s.shot_pm_focus[i] == SA_PM_VALUE_MF, "IVL locked MF during shot %d", i);
    }
    CHECK(s.pm_focus_mode == 2, "IVL restored original AF-C, got %d", s.pm_focus_mode);
    CHECK(s.key_s1 == 0 && s.key_s2 == 0, "IVL released shutter keys");

    /* Timed BULB mode: 2 s per frame, 10 frames. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exposure_mode = 4;
    s.exp_bulb = 1;
    sa_core_menu_set(&c, SA_ITEM_IVL_COUNT_OPT, 0);  /* 10 */
    sa_core_menu_set(&c, SA_ITEM_IVL_SEC_OPT, 2);    /* table idx 2 = 2s */
    CHECK(sa_core_menu_get(&c, SA_ITEM_IVL_SEC_OPT) == 2, "ivl sec opt persisted");
    sa_core_menu_set(&c, SA_ITEM_IVL_GAP_OPT, 0);    /* 1 s */
    sa_core_menu_set(&c, SA_ITEM_IVL_START, 1);
    CHECK(run_until_idle(&s, &c, 120000u), "BULB interval 10x2s completed");
    CHECK(c.last_result_code == SA_RES_OK, "IVL BULB OK: %s", c.msg);
    CHECK(s.shots_count == 10, "IVL BULB 10 shots got %d", s.shots_count);
    for (i = 0; i < s.shots_count; i++)
        CHECK(s.shot_dur_ms[i] >= 2000u && s.shot_dur_ms[i] <= 2120u, "IVL BULB dur %u", s.shot_dur_ms[i]);
    CHECK(s.pm_focus_mode == 2, "IVL BULB restored PM17");

    /* Non-BULB guard in timed IVL. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exposure_mode = 4;
    s.exp_bulb = 0;
    sa_core_menu_set(&c, SA_ITEM_IVL_SEC_OPT, 6);    /* 10 s */
    sa_core_menu_set(&c, SA_ITEM_IVL_START, 1);
    CHECK(run_until_idle(&s, &c, 30000u), "non-BULB IVL stopped early");
    CHECK(c.last_result_code == SA_RES_TB_NOT_BULB, "IVL non-BULB code %d", c.last_result_code);
    CHECK(s.pm_focus_mode == 2 && s.key_s1 == 0 && s.key_s2 == 0, "IVL non-BULB cleanup");

    /* Wrong exposure mode for BULB IVL rejected at start. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exposure_mode = 0;
    sa_core_menu_set(&c, SA_ITEM_IVL_SEC_OPT, 1);
    sa_core_menu_set(&c, SA_ITEM_IVL_START, 1);
    run_ms(&s, &c, 300u);
    CHECK(c.job == SA_JOB_NONE && c.last_result_code == SA_RES_BAD_MODE, "BULB IVL in A mode rejected");
    CHECK(s.shots_count == 0, "no shots on wrong mode");

    /* MENU open during interval gap stops cleanly. */
    sim_init(&s);
    sim_core_init(&c, &s, 1, 1);
    s.exp_bulb = 0;
    s.exp_nonbulb_ms = 120u;
    s.exposure_mode = 0;
    sa_core_menu_set(&c, SA_ITEM_IVL_SEC_OPT, 0);
    sa_core_menu_set(&c, SA_ITEM_IVL_GAP_OPT, 3);    /* 5 s gap */
    sa_core_menu_set(&c, SA_ITEM_IVL_START, 1);
    run_ms(&s, &c, 4000u);
    CHECK(c.job == SA_JOB_IVL && s.shots_count == 1, "IVL finished frame 1 and in gap: shots=%d", s.shots_count);
    s.menu_open = 1;
    run_ms(&s, &c, 400u);
    CHECK(c.job == SA_JOB_NONE && c.last_result_code == SA_RES_ABORT_USER, "MENU stopped IVL in gap");
    CHECK(s.pm_focus_mode == 2, "MENU-stopped IVL restored focus mode");
}

static void test_config_codec(void)
{
    struct sa_cfg_kv kvs[4] = { {"sa.step_opt"}, {"sa.dof_order"}, {"ev.hold_key"}, {"lut.contrast"} };
    int minv[4] = { 0, 0, 0, -6 };
    int maxv[4] = { 2, 2, 8, 12 };
    int vals[4] = { 2, 1, 6, -3 };
    int out[4] = { 0, 0, 0, 0 };
    char buf[512];
    unsigned n;
    g_tests++;

    n = sa_cfg_format(kvs, 4u, vals, buf, sizeof(buf));
    CHECK(n > 0u, "format produced text");
    CHECK(sa_cfg_parse(buf, (int)n, kvs, 4u, out, minv, maxv, 1) == 4, "parse round-trip 4 items");
    CHECK(out[0] == 2 && out[1] == 1 && out[2] == 6 && out[3] == -3, "round-trip values match");

    /* Out-of-range clamping + malformed lines skipped + unknown keys ignored. */
    {
        const char *txt = "version=1\nsa.step_opt=99\nsa.dof_order=-5\nev.hold_key=abc\nfoo.bar=7\nend=1\n";
        int vals2[4] = { 1, 1, 3, 4 };
        int r = sa_cfg_parse(txt, (int)strlen(txt), kvs, 4u, vals2, minv, maxv, 1);
        CHECK(r == 2, "only valid known keys counted, got %d", r);
        CHECK(vals2[0] == 2 && vals2[1] == 0, "clamped min/max applied (%d,%d)", vals2[0], vals2[1]);
        CHECK(vals2[2] == 3 && vals2[3] == 4, "unmatched/malformed entries left unchanged");
    }

    /* Truncated file (power loss before end=1) rejected without touching vals. */
    {
        int vals3[4] = { 1, 1, 1, 1 };
        int r = sa_cfg_parse("version=1\nsa.step_opt=0\n", 24, kvs, 4u, vals3, minv, maxv, 1);
        CHECK(r == -1 && vals3[0] == 1 && vals3[1] == 1, "truncated config rejected atomically");
    }
}

int main(void)
{
    test_tables();
    test_dof_two_way();
    test_dof_far_only_and_wall();
    test_dof_aborts();
    test_fmem();
    test_tb_single();
    test_tb_hdr3();
    test_tb_startrail_and_abort();
    test_tb_non_bulb_guard();
    test_tb_rejects_and_safety();
    test_dof_linear_orders();
    test_brk_ev();
    test_brk_lut_and_abort();
    test_interval_timer();
    test_config_codec();
    printf("=======================================\n");
    printf("Test groups: %d | checks: %d | failures: %d\n", g_tests, g_checks, g_failures);
    printf("=======================================\n");
    return g_failures ? 1 : 0;
}
