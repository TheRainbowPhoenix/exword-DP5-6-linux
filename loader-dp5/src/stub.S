/* SPDX-License-Identifier: MIT */
/* dp5ld の stub。OS を止めた後に動く小さな位置独立のコード。ローダ(dp5ld.c)が P2 の別名で空き帯(物理 0x0C39F000)へ写し、P2 から実行する。
   P2(キャッシュなし・MMU を通らない)で動くので、MMUCR・CCR を変える途中でも命令の取得が壊れない。位置独立: 自分の番地は bsr で得て、表は相対で引く。
   入口の状態: SR.MD=1、SR.IMASK=15(ローダが設定)、BL=0、MMU は AT=1(OS の TLB のまま)、P2 で実行。r4 以降は使わない。ローダの TLB 窓には戻らない。
   画面は書かない。手順:
     1. SR = 0x500000F0 (MD=1、BL=1、IMASK=15)。VBR = 自分の中の自己ループ表。RAM 8 MiB を ocbp(OS のダーティなキャッシュ行を書戻して無効化)。
     2. TMU0 の TSTR=0、WDT の WTCSR=0xA507(上位 0xA5 は書込みの鍵、TME=0)、INTC の IMR0〜12 に 0xFF(全要因をマスク)。
     3. MMUCR = (MMUCR & ~AT) | TI(変換を止め TLB を全無効化)。CCR |= ICI|OCI(命令・データキャッシュの全無効化)。
     4. DMAC0 ch3 の DE を 0、DMAOR = 0(DME=0 で DMAC0 の全チャネルが止まる)。レジスタを 0 にして zImage の入口(P1 0x8C254000)へ飛ぶ。
   書く先の全数は scripts/audit_writes.py が、ビルド成果物から確かめる。 */
    .text
    .align 2
    .global _stub_start
_stub_start:
    bsr     .Lself
    nop
.Lself:
    sts     pr, r13              /* r13 = .Lself の実行時の番地 */
    /* 1. SR・VBR */
    mov.l   .Lsr, r0
    ldc     r0, sr
    mov.l   .Lvoff, r1           /* _vecs - .Lself */
    add     r13, r1
    ldc     r1, vbr
    /* 1b. RAM 全体を ocbp。P1 の別名 0x8C000000〜0x8C7FFFFF の全ラインを書戻して無効化する */
    mov.l   .Lram, r1
    mov.l   .Lramn, r2
.Locbp:
    ocbp    @r1
    dt      r2
    bf/s    .Locbp
    add     #32, r1
    synco
    /* 2. TMU0 の TSTR(0xA4490004、8 bit)= 0 */
    mov.l   .Ltstr, r1
    mov     #0, r0
    mov.b   r0, @r1
    /* RWDT の WTCSR(0xA4520004、16 bit)= 0xA507 */
    mov.l   .Lwdt, r1
    mov.l   .Lwdtv, r0
    mov.w   r0, @r1
    /* INTC の IMR0〜12(0xA4080080 + 4k、8 bit)= 0xFF */
    mov.l   .Limr, r1
    mov     #-1, r0
    mov     #13, r3
.Limrl:
    mov.b   r0, @r1
    add     #4, r1
    dt      r3
    bf      .Limrl
    /* 3. MMUCR(0xFF000010)= (MMUCR & ~AT) | TI */
    mov.l   .Lmmucr, r1
    mov.l   @r1, r0
    mov     #-2, r2
    and     r2, r0
    or      #4, r0
    mov.l   r0, @r1
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    mov.l   .Lp2base, r2
    icbi    @r2
    /* CCR(0xFF00001C)|= ICI(bit11)|OCI(bit3)。P2 から書く。RAM は 1b で書戻し済みなので、残りの写しは捨ててよい */
    mov.l   .Lccr, r1
    mov.l   @r1, r0
    mov.l   .Lcci, r2
    or      r2, r0
    mov.l   r0, @r1
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    synco
    /* 4. DMAC を止める */
    mov.l   .Lchcr3, r1          /* CHCR3(0xFE00805C)&= ~DE */
    mov.l   @r1, r0
    mov     #-2, r2
    and     r2, r0
    mov.l   r0, @r1
    mov.l   .Ldmaor, r1          /* DMAOR(0xFE008060、16 bit)= 0 */
    mov     #0, r0
    mov.w   r0, @r1
    synco
    /* zImage の入口へ。レジスタは 0。SR は 0x500000F0 のまま */
    mov.l   .Lentry, r1
    mov     #0, r0
    lds     r0, pr
    ldc     r0, gbr
    mov     #0, r2
    mov     #0, r3
    mov     #0, r4
    mov     #0, r5
    mov     #0, r6
    mov     #0, r7
    mov     #0, r8
    mov     #0, r9
    mov     #0, r10
    mov     #0, r11
    mov     #0, r12
    mov     #0, r13
    mov     #0, r14
    mov     #0, r15
    jmp     @r1
    nop

    .align 2
.Lsr:      .long 0x500000F0
.Lvoff:    .long _vecs - .Lself
.Lram:     .long 0x8C000000
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600)
.Lramn:    .long 0x01000000 / 32
#else
.Lramn:    .long 0x00800000 / 32
#endif
.Ltstr:    .long 0xA4490004
.Lwdt:     .long 0xA4520004
.Lwdtv:    .long 0xA507
.Limr:     .long 0xA4080080
.Lmmucr:   .long 0xFF000010
.Lp2base:  .long 0xA0000000
.Lccr:     .long 0xFF00001C
.Lcci:     .long 0x00000808
.Lchcr3:   .long 0xFE00805C
.Ldmaor:   .long 0xFE008060
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600)
.Lentry:   .long 0x8C800000
#elif defined(DP5_HW_A8500)
.Lentry:   .long 0x8C700000
#else
.Lentry:   .long 0x8C254000
#endif

/* VBR 用の自己ループ表。VBR = _vecs。例外は BL=1 では受け付けないが、万一の例外・割込みの飛び先を自分の中の自己ループにしておく */
    .org 0x300
_vecs:
    .org 0x300 + 0x100
    .word 0xAFFE, 0x0009
    .org 0x300 + 0x400
    .word 0xAFFE, 0x0009
    .org 0x300 + 0x600
    .word 0xAFFE, 0x0009
    .global _stub_end
_stub_end:
