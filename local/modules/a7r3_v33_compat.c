#include "a7r3_v33_compat.h"

/* The native shooting UI has a left icon column.  The newer disp_state port
 * can replace this conservative answer with live observation later. */
int a7r3_disp_has_left_bar(void) { return 1; }
