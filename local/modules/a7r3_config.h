#ifndef A7R3_CONFIG_H
#define A7R3_CONFIG_H

/* V1.81 opt-in: /tmp_bt/addon_config. Loads A7R3EXT\CONFIG.CFG at start and
 * debounces snapshots of the currently implemented settings to SD. This
 * module only touches a config file on the SD card, never Flash or Backup. */
int  a7r3_config_install(void);
void a7r3_config_remove(void);
void a7r3_config_tick(void);

#endif
