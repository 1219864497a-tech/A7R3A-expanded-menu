/* Module metadata for A7R3A (Sony CE Linux 3.0.27_nl-rt106+, ARMv7 SMP PREEMPT RT).
 * Layout matches the read-only probes that already load on this camera.
 */
    .section .modinfo,"a",%progbits
    .asciz "license=GPL"
    .asciz "depends="
    .asciz "vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 "

    .section .gnu.linkonce.this_module,"aw",%progbits
    .balign 16
    .global __this_module
    .type __this_module, %object
__this_module:
    .space 0x0c
#ifdef FL4_PROBE
    .asciz "a7r3_fl4_prb"
#else
    .asciz "a7r3_fl4"
#endif
    .org 0xbc
    .word init_module
    .org 0x134
    .word 0            /* no exit: patches must not be removed at runtime */
    .org 0x13c
    .size __this_module, 0x13c

    .section .note.GNU-stack,"",%progbits
