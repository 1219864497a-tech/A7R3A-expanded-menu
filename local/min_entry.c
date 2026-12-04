/* min_entry.c - the smallest possible module: log one line, exit.
 *
 * Used to bisect the post-dlopen crash:
 *   this survives  -> the loader + syscall layer are fine, the fault is in
 *                     preflight / tp_probe / module install
 *   this crashes   -> the problem is in the constructor or the syscall layer
 */

#include "a7r3_sys.h"

extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));

static void *min_worker(void *arg)
{
    (void)arg;
    a7r3_log_init("/tmp_bt/addon.log");
    a7r3_log_str("SDK_MIN_ALIVE\n");
    a7r3_nanosleep_ms(200u);
    a7r3_log_str("SDK_MIN_DONE\n");
    return (void *)0;
}

__attribute__((constructor)) static void min_ctor(void)
{
    unsigned long tid = 0;
    int (*volatile pc)(unsigned long *, const void *,
                       void *(*)(void *), void *) = pthread_create;

    a7r3_log_init("/tmp_bt/addon.log");
    a7r3_log_str("SDK_MIN_CTOR\n");

    if (!a7r3_comm_is_im())
        return;
    if (!a7r3_file_exists("/tmp_bt/addon_arm"))
        return;
    if (pc)
        pc(&tid, NULL, min_worker, NULL);
}
