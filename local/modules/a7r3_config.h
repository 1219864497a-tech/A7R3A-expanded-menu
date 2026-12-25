#ifndef A7R3_CONFIG_H
#define A7R3_CONFIG_H

/* V1.81 opt-in: /tmp_bt/addon_config. Loads A7R3EXT\CONFIG.CFG at start and
 * debounces snapshots of the currently implemented settings to SD. This
 * module only touches a config file on the SD card, never Flash or Backup. */
int  a7r3_config_install(void);
void a7r3_config_remove(void);
void a7r3_config_tick(void);

/* Always-on tiny preference store (only when addon_config is not enabled):
 * persists A7R3EXT\LUTNAME.CFG with lut.name_lang.  Uses the same SD-only
 * Fsys path as config and is ticked/removed through a7r3_config_tick/remove. */
int  a7r3_lutname_install(void);
void a7r3_lutname_tick(void);
void a7r3_lutname_remove(void);

#endif
