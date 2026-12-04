/* Module metadata for the read-only site scanner (3.0.27_nl-rt106+). */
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
    .asciz "lut_scan"
    .org 0xbc
    .word init_module
    .org 0x134
    .word cleanup_module
    .org 0x13c
    .size __this_module, 0x13c

    .section .note.GNU-stack,"",%progbits
