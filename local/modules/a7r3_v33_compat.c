#include "a7r3_v33_compat.h"

/* Radial menu is still a later, optional port; until then it can never be
 * open.  In-camera double exposure is now provided by a7r3_double_exp.c. */
int a7r3_radial_menu_is_open(void) { return 0; }

/* The native shooting UI has a left icon column.  The newer disp_state port
 * can replace this conservative answer with live observation later. */
int a7r3_disp_has_left_bar(void) { return 1; }
