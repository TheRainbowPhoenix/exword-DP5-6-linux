/* SPDX-License-Identifier: MIT */
/* アドインの入口。OS から C の関数として呼ばれる(r4 = 引数、戻り値は r0)。
   bss を 0 にし、.data を初期値から RAM へ写してから、引数をそのまま main へ渡す。
   OS との約束は docs/spec/addin-environment.md 4 節。
   退避が要るのは戻り先(PR)だけである。初期化は呼び出し側保存でないレジスタ(r1〜r3、r5、r6)だけで行い、
   r4(引数)と r8〜r14 には触れない。exit を呼ばないので、終了用のレジスタ退避領域には書かない。 */
    .section .text.start,"ax"
    .align 2
    .global _start
_start:
#ifdef DP5_EXQLEM
    /* Mode 1 is not a launch. Do not initialize add-in data on that call. */
    mov.l   @r4, r0
    cmp/eq  #1, r0
    bf      1f
    rts
    mov     #-1, r0
1:
#endif
    sts.l   pr, @-r15

    mov.l   .Lbss_start, r1
    mov.l   .Lbss_end, r2
    mov     #0, r3
.Lzero_bss:
    cmp/hs  r2, r1
    bt      .Lcopy_data
    mov.l   r3, @r1
    bra     .Lzero_bss
    add     #4, r1

.Lcopy_data:
    mov.l   .Ldata_start, r1
    mov.l   .Ldata_end, r2
    mov.l   .Ldata_load, r5
.Lcopy_word:
    cmp/hs  r2, r1
    bt      .Lcall_main
    mov.l   @r5+, r6
    mov.l   r6, @r1
    bra     .Lcopy_word
    add     #4, r1

.Lcall_main:
    mov.l   .Lmain, r1
    jsr     @r1
    nop
    lds.l   @r15+, pr
    rts
    nop

    .align 2
.Lbss_start:  .long _bss_start
.Lbss_end:    .long _bss_end
.Ldata_start: .long _data_start
.Ldata_end:   .long _data_end
.Ldata_load:  .long _data_load
.Lmain:       .long _main
