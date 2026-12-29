#include "a7r3_v33_compat.h"

/* Radial menu and in-camera double exposure are later, optional ports.  Until
 * then their browser/panel can never be open. */
int a7r3_radial_menu_is_open(void) { return 0; }
int a7r3_dexp_browser_is_open(void) { return 0; }

/* The native shooting UI has a left icon column.  The newer disp_state port
 * can replace this conservative answer with live observation later. */
int a7r3_disp_has_left_bar(void) { return 1; }
