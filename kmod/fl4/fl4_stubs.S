/* A7R3A FL4 trampolines (ARM mode, matches the proven-on-device probe modules).
 *
 * Each entry is installed by overwriting the first bytes of the target Thumb
 * code with "movw r12,#lo; movt r12,#hi; bx/blx r12".  bx/blx to an even ARM
 * address interworks back into this ARM module; the entry replays the code it
 * replaced, calls the C hook body, then jumps back into the Thumb av-cam code
 * at an address decoded from the A7R3A image.
 */
    .syntax unified
    .arm
    .text

/* av-cam.bin (base 0x635C6000) continuation points, Thumb bit added */
    .equ COORD_HELPER,  0x63AD770D      /* bl target at the coord site      */
    .equ COORD_TAIL,    0x63D8FE05      /* publish block after the site     */
    .equ PGAMMA_RESUME, 0x63DBACE5      /* after blx memcpy                 */
    .equ PHOTOA_RESUME, 0x63B7ABF3      /* after blx memcpy                 */
    .equ PHOTOB_RESUME, 0x63B7D007      /* after blx memcpy                 */

/* ---- coord site 0x63D8FBDE (12 bytes) --------------------------------
 * original Thumb: bl 0x63AD770C ; mov r0,r5 ; mov r1,r4 ; pop.w {r4,r5,r6,lr}
 *                 b.w 0x63D8FE04
 */
    .global fl4_entry_coord
    .type fl4_entry_coord, %function
fl4_entry_coord:
    stmdb   sp!, {r0-r3, r12, lr}
    movw    r12, #:lower16:(COORD_HELPER)
    movt    r12, #:upper16:(COORD_HELPER)
    blx     r12                         /* the helper the original bl reached */
    mov     r0, r5
    mov     r1, r4
    bl      fl4_coord_apply
    ldmia   sp!, {r0-r3, r12, lr}
    mov     r0, r5
    mov     r1, r4
    ldmia   sp!, {r4, r5, r6, lr}       /* the pop.w the site replaced */
    movw    r12, #:lower16:(COORD_TAIL)
    movt    r12, #:upper16:(COORD_TAIL)
    bx      r12
    .size fl4_entry_coord, . - fl4_entry_coord

/* ---- preview gamma site 0x63DBACD2 (14 bytes) ------------------------
 * original Thumb: mov r1,r4 ; mov.w r2,#0x180 ; str.w r0,[r7,#0x420]
 *                 add.w r0,r7,#0x278 ; blx memcpy
 */
    .global fl4_entry_pgamma
    .type fl4_entry_pgamma, %function
fl4_entry_pgamma:
    str     r0, [r7, #0x420]
    stmdb   sp!, {r0-r3, r12, lr}
    add     r0, r7, #0x278
    mov     r1, r4
    bl      fl4_gamma_preview
    ldmia   sp!, {r0-r3, r12, lr}
    movw    r12, #:lower16:(PGAMMA_RESUME)
    movt    r12, #:upper16:(PGAMMA_RESUME)
    bx      r12
    .size fl4_entry_pgamma, . - fl4_entry_pgamma

/* ---- photo gamma copy A 0x63B7ABE2 (12 bytes) ------------------------
 * original Thumb: add.w r0,r4,#0x1d40 ; mov r1,r6 ; mov.w r2,#0x180 ;
 *                 adds r0,#0x3c ; blx memcpy
 */
    .global fl4_entry_photoa
    .type fl4_entry_photoa, %function
fl4_entry_photoa:
    stmdb   sp!, {r0-r3, r12, lr}
    add     r0, r4, #0x1d40
    add     r0, r0, #0x3c
    mov     r1, r6
    bl      fl4_gamma_photo_a
    ldmia   sp!, {r0-r3, r12, lr}
    movw    r12, #:lower16:(PHOTOA_RESUME)
    movt    r12, #:upper16:(PHOTOA_RESUME)
    bx      r12
    .size fl4_entry_photoa, . - fl4_entry_photoa

/* ---- photo gamma copy B 0x63B7CFF6 (12 bytes) ------------------------ */
    .global fl4_entry_photob
    .type fl4_entry_photob, %function
fl4_entry_photob:
    stmdb   sp!, {r0-r3, r12, lr}
    add     r0, r7, #0x1d40
    add     r0, r0, #0x3c
    mov     r1, r4
    bl      fl4_gamma_photo_b
    ldmia   sp!, {r0-r3, r12, lr}
    movw    r12, #:lower16:(PHOTOB_RESUME)
    movt    r12, #:upper16:(PHOTOB_RESUME)
    bx      r12
    .size fl4_entry_photob, . - fl4_entry_photob

/* ---- video encoder entry (V1.80) -------------------------------------
 * Site 0x639F04B8 (A7R3A; A7R3 was 0x639E1A4C).  The 12 bytes replaced are
 *   push {r4,r5,r6,r7,r8,lr} ; mov r5,r0 ; ldrb.w r3,[r0,#0x804] ;
 *   sub sp,#0x20
 * The site is patched with "movw/movt r12 ; bx r12" (no blx, so LR still holds
 * the original caller).  This body replays those 12 bytes and continues at
 * site+12, so the callee's own epilogue returns straight to our C wrapper.
 */
    .equ VID_ENC_RESUME, 0x639F04C5      /* 0x639F04B8 + 12, Thumb bit */

    .global fl4_entry_videnc_body
    .type fl4_entry_videnc_body, %function
fl4_entry_videnc_body:
    push    {r4, r5, r6, r7, r8, lr}
    mov     r5, r0
    ldrb    r3, [r0, #0x804]
    sub     sp, sp, #0x20
    movw    r12, #:lower16:(VID_ENC_RESUME)
    movt    r12, #:upper16:(VID_ENC_RESUME)
    bx      r12
    .size fl4_entry_videnc_body, . - fl4_entry_videnc_body

    .section .note.GNU-stack,"",%progbits
