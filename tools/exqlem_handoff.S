/* SPDX-License-Identifier: MIT
 * Diagnostic loaded through the same D01 file path as zImage. No firmware
 * callbacks or stack. Report CPU state only after the actual jump. */
    .section .text,"ax"
    .balign 4
    .global _start
_start:
    mov.l .Lresult, r1
    stc sr, r0
    mov.l r0, @(4,r1)
    mov.l .Lmmucr, r2
    mov.l @r2, r0
    mov.l r0, @(8,r1)
    mov.l .Lccr, r2
    mov.l @r2, r0
    mov.l r0, @(12,r1)
    synco
    mov.l .Lmagic, r0
    mov.l r0, @r1
    synco
1:  bra 1b
    nop
    .balign 4
.Lresult: .long 0xac9fe000
.Lmmucr:  .long 0xff000010
.Lccr:    .long 0xff00001c
.Lmagic:  .long 0x44503548
    .org 0x1000
