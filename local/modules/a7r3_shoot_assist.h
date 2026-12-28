#ifndef A7R3_SHOOT_ASSIST_H
#define A7R3_SHOOT_ASSIST_H

/*
 * Platform glue + public API for the A7R3A shoot-assist features:
 *   - Focus bracketing (DOF stacking driver, returns to center)
 *   - Focus memory A / B
 *   - Timed BULB (single / HDR 3-frame / star-trail loop)
 *
 * Pure RAM only. Uses CmnViewProcessDataMgr stock get/set for Property Manager,
 * OSAL queue 0x007a0020 for BLE shutter codes and read-only in-memory ELF symbol
 * resolution for lens/shutter wrappers. All camera actions run on port_worker.
 */

#include <stdint.h>

int  a7r3_shoot_assist_install(void);
void a7r3_shoot_assist_tick(void);     /* call from port_worker loop (~15-25 ms) */
void a7r3_shoot_assist_remove(void);   /* call on worker BEFORE tab7_remove() */

int  a7r3_shoot_assist_ready_basic(void);
int  a7r3_shoot_assist_ready_lens(void);

/* Menu bridge (safe from UI thread). */
void a7r3_shoot_assist_menu_set(int item, int val);
int  a7r3_shoot_assist_menu_get(int item);
void a7r3_shoot_assist_menu_exec(int action);
int  a7r3_shoot_assist_item_grayout(int item);
void a7r3_shoot_assist_abort_all(void);

/* Live text for menu guides (UTF-8, static buffers). */
void a7r3_shoot_assist_dof_status(char *dst, unsigned cap);
void a7r3_shoot_assist_fmem_guide(int slot, char *dst, unsigned cap);
void a7r3_shoot_assist_tb_status(char *dst, unsigned cap);
const char *a7r3_shoot_assist_status_msg(void);


/* SA2 exports: symbol lookup shared with ev_dial, status & config helpers. */
uintptr_t a7r3_shoot_assist_find_symbol(const char *name);
int  a7r3_shoot_assist_is_installed(void);
int  a7r3_shoot_assist_is_busy(void);
void a7r3_shoot_assist_brk_status(char *dst, unsigned cap);
void a7r3_shoot_assist_ivl_status(char *dst, unsigned cap);
void a7r3_shoot_assist_reset_defaults(void);

#endif /* A7R3_SHOOT_ASSIST_H */
