#ifndef A7R3_LCD60_PROBE_H
#define A7R3_LCD60_PROBE_H

/*
 * Phase-1 LCD60 diagnostic for A7R3A fw1.00.
 *
 * This is the read-only half of the upstream a7r3_rear_lcd60 module.  It
 * validates the A7R3A Bkup_Read GOT slot and logs a bounded number of
 * matching reads.  It never changes out_buf, never calls the EE-frame-rate
 * setter, and never touches VPH/MMIO.  There is intentionally no
 * enable/set API in this phase.
 */
int  a7r3_lcd60_probe_install(void);
void a7r3_lcd60_probe_remove(void);
int  a7r3_lcd60_probe_is_ready(void);

#endif /* A7R3_LCD60_PROBE_H */
