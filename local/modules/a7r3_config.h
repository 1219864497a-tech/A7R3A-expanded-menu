#ifndef A7R3_CONFIG_H
#define A7R3_CONFIG_H

/*
 * SD-card parameter persistence (A7R3EXT\CONFIG.CFG).
 * Pure RAM resident module: reads/writes ONLY the SD card filesystem via
 * libInfraFsys / libInfraMediaCommon.  Never touches Backup_* or /dev/nflash.
 * Call install/tick/remove from the plugin worker thread only.
 */

/* Resolve FS functions and load CONFIG.CFG (if present & complete). */
int  a7r3_config_install(void);
void a7r3_config_tick(void);
/* Flush pending auto-saved changes once and detach (worker thread). */
void a7r3_config_remove(void);

/* UI-facing non-blocking controls (menu thread safe: no SD IO inside). */
int  a7r3_config_get_auto_save(void);
void a7r3_config_set_auto_save(int on);
void a7r3_config_request_save_now(void);
/* V2 modules call this after a setting change; local autosave is poll-based,
 * so this only brings the next live scan forward. */
void a7r3_config_mark_dirty(void);
void a7r3_config_guide(char *dst, unsigned cap);

#endif /* A7R3_CONFIG_H */
