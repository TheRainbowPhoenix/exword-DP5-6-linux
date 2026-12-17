/* SPDX-License-Identifier: MIT */
/* dp5ld: DATAPLUS 5(XD-A4850)用の照合付きローダ(アドイン .d01)。
   OS が動いている間(この C):
     1. 二重起動の防止(*arg == 1 なら何もせず -1。OS は戻り値を捨てる)
     2. 照合(dp5_gate.h)。1 つでも外れたら、何も書かずに -2(OS は -2 だけを「終了」と解釈する。-2 以外だと入口を呼び直して固まる。docs/spec/addin-environment.md 4.3 節)
     3. 画面に段階を出す(VRAM 0xAC200000 への描画と、LCD 転送。DP10 のローダの画面に、文字の大きさ・行の高さ・色・語をそろえた)
        v5: 転送は 0x2C だけを送る SDK 互換の列。幅・高さ・VRAM の番地は初期値を持つ変数(.data)から読む。描く前に VRAM の P1 の行を ocbp する
     4. zImage を OS のファイル API で空き帯(物理 0x0C254000〜)へ読む。大きさが収まらなければ、読む前に -2
     5. SR.IMASK=15、RAM 全体を ocbp、zImage の和を再計算して一致を確かめ、stub を P2 の別名で置いて飛ぶ。ここから先は戻らない(不一致なら IMASK を戻して -2)
   OS を止めた後(stub.S): 周辺の停止、MMU 停止、キャッシュ無効化、zImage の入口へ。画面は書かない。
   書く先はこのファイルの変数とスタック、VRAM、LCD ポート・PORTR・DMAC0 ch3(ここまで add-in だけ。stub は DMAC0 の CHCR3・DMAOR を止めるだけ)、空き帯(zImage・stub)、SR だけ。
   フラッシュ・内蔵ストレージには書かない。書込みの全数は scripts/audit_writes.py が、ビルド成果物から確かめる。 */
#include "dp5_gate.h"
#include "dp5_plan.h"
#include "dp5_screen.h"
#if defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
#include "dp5_hw_gate.h"
#endif

extern u32 arch_mask_irq(void);
extern void arch_set_sr(u32 sr);
extern void arch_ocbp_range(u32 addr, u32 nlines);
extern int arch_svc(int a, int b, int c, int n);
extern void arch_goto(u32 addr);
extern void arch_synco(void);
extern const u8 stub_blob_start[], stub_blob_end[];

/* OS のファイル API の番号(SDK libdataplus の file.c と同じ。XD-A4850 で動いた) */
#define N_OPEN 55
#define N_CLOSE 56
#define N_SIZE 58
#define N_READ 60
#define MODE_RD 1 /* FILE_RD。読み取り専用 */
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
/* Like Neptune: the firmware only sees a mapped add-in buffer. Copy to
 * physical staging RAM ourselves, independent of the ROM's pointer checks. */
#define CHUNK 4096
static u8 read_bounce[CHUNK] __attribute__((aligned(4)));
static char path_bounce[320] __attribute__((aligned(4)));
#else
#define CHUNK 0x10000
#endif

#define VRAM ((volatile u16 *)DP5_VRAM_P2)
/* 保持の 1 回分(hold)は約 2 秒。DP10 のローダと同じ時間にする。
   1 周 = 12 命令(jsr+arch_synco+rts+ループ本体)で、実機の動画で 1 周 0.4745 µs(約 22 サイクル)と測れた。
   2.0 s / 0.4745 µs = 4.215e6 周 → 4,200,000 周 = 1.99 秒。失敗で OS へ戻る経路は 4 回分(約 8 秒) */
#define HOLD_LOOPS 4200000u

static u32 rd32_hw(u32 a) { return *(volatile u32 *)a; }

/* ---- LCD の転送 ----
   LCD ポートへ送るコマンドは 0x2C だけ(窓 0x2A・0x2B は送らない)。画面の幅・高さ・VRAM の番地は、初期値を持つ変数(.data)から読む。
   順序: PORTR の bit4 を落とす、0x2C を LCD ポートへ、bit4 を戻す(各段の後に synco)、TCR3・SAR3・DAR3、DMAOR の DME を落とす、CHCR3、DMAOR の DME を立てる、TE を待つ。
   v5: 実機で、この順の転送と .data を持つ構成で画面が出た。窓の送出、IMASK、DMAOR の AE・NMIF 消し、保持中の描き直しは入れない */
static volatile u32 g_vram = DP5_VRAM_P2;
static volatile u16 g_w = DP5_SCREEN_W;
static volatile u16 g_h = DP5_SCREEN_H;

static void lcd_flush(void) {
    volatile u8 *portr = (volatile u8 *)0xA405013Cu;
    volatile u16 *lcd = (volatile u16 *)0xB4000000u;
    volatile u32 *dm = (volatile u32 *)0xFE008050u; /* +0 SAR3、+4 DAR3、+8 TCR3、+0xC CHCR3 */
    volatile u16 *dmaor = (volatile u16 *)0xFE008060u;
    u32 w;
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
    /* Neptune's full-screen LCD window, including EX-word's 40 hidden
     * panel rows. Keep the firmware from interleaving its own commands. */
    u32 irq_state = arch_mask_irq();
    const u16 bounds[2][4] = {{0, 0, 2, 15}, {0, 40, 1, 103}};
    for (unsigned axis = 0; axis < 2; axis++) {
        *portr &= 0xEFu;
        arch_synco();
        *lcd = (u16)(0x2Au + axis);
        arch_synco();
        *portr |= 0x10u;
        for (unsigned b = 0; b < 4; b++) {
            *lcd = bounds[axis][b];
            arch_synco();
        }
    }
#endif
    *portr = (u8)(*portr & 0xEFu);
    arch_synco();
    *lcd = 0x002Cu;
    arch_synco();
    *portr = (u8)(*portr | 0x10u);
    arch_synco();
    dm[2] = ((u32)g_w * (u32)g_h) >> 4;
    dm[0] = g_vram & 0x1FFFFFFFu;
    dm[1] = 0xB4000000u & 0x1FFFFFFFu;
    *dmaor = (u16)(*dmaor & 0xFFFEu);
    dm[3] = 0x40101401u;
    *dmaor = (u16)(*dmaor | 1u);
    for (w = 0x00400000u; w != 0u; w--) {
        if (dm[3] & 2u) break;
    }
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
    arch_set_sr(irq_state);
#endif
}

/* ---- 行バッファ ---- */
static int sl;
static char sb[SC_COLS + 1];
static int sn;

static void s_s(const char *t) {
    while (*t && sn < SC_COLS) sb[sn++] = *t++;
}
static void s_h(u32 v) {
    int i;
    for (i = 7; i >= 0 && sn < SC_COLS; i--) sb[sn++] = "0123456789ABCDEF"[(v >> (4 * i)) & 15u];
}
static void s_d(int v) {
    static const u32 p10[10] = {1000000000u, 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u, 1u};
    u32 u = (v < 0) ? (u32)(-v) : (u32)v;
    int i, started = 0;
    if (v < 0) s_s("-");
    for (i = 0; i < 10; i++) {
        char dgt = '0';
        while (u >= p10[i]) {
            u -= p10[i];
            dgt++;
        }
        if (dgt != '0' || started || i == 9) {
            started = 1;
            if (sn < SC_COLS) sb[sn++] = dgt;
        }
    }
}
static void s_emit(u16 col) {
    sb[sn] = 0;
    sc_line(VRAM, sl, col, sb);
    if (sl < SC_MAX_LINES - 1) sl++;
    sn = 0;
    lcd_flush();
}
static void hold(void) {
    volatile u32 n = HOLD_LOOPS;
    while (n--) arch_synco();
}
static void hold_long(void) {
    int i;
    for (i = 0; i < 4; i++) hold();
}

/* zImage 領域(P2)の 32 bit 語の和。大きさが 4 の倍数でないときの端数のバイトも足す */
static u32 zsum(u32 size) {
    volatile const u32 *w = (volatile const u32 *)DP5_ZIMG_P2;
    volatile const u8 *b = (volatile const u8 *)DP5_ZIMG_P2;
    u32 i, s = 0u, nw = size >> 2;
    for (i = 0u; i < nw; i++) s += w[i];
    for (i = nw << 2; i < size; i++) s += (u32)b[i];
    return s;
}

/* 読み込み先の候補(SD のルート、SD・内蔵の追加コンテンツ)。DP10 の実機で開けたのは SD のルートだけ(docs/linux/linux-kernel-load.md 9 節)。DP5 では、先頭の候補で開けた */
struct cand {
    const char *path;
    const char *name;
};
static const struct cand cands[] = {
#if defined(DP5_HW_D6600)
    {"\\\\crd0\\d66kern.bin", "D6600 SD root"},
    {"\\\\crd1\\d66kern.bin", "D6600 card1 root"},
#elif defined(DP5_HW_A8500)
    {"\\\\crd0\\a85kern.bin", "A8500 SD root"},
    {"\\\\crd1\\a85kern.bin", "A8500 card1 root"},
#else
#ifdef DP5_EXQLEM
    /* Internal add-in installation, both case variants and card roots. */
    {"\\\\drv0\\DP5LP\\_CONTENT\\dp5kern.bin", "drv0 DP5LP"},
    {"\\\\drv0\\DP5LP\\_CONTENT\\DP5KERN.BIN", "drv0 DP5LP UP"},
    {"\\\\drv0\\CASIO\\DP5LP\\_CONTENT\\dp5kern.bin", "drv0 CASIO"},
    {"\\\\crd1\\CASIO\\DP5LP\\_CONTENT\\dp5kern.bin", "crd1 CASIO"},
    {"\\\\crd1\\dp5kern.bin", "crd1 root"},
#endif
    {"\\\\crd0\\dp5kern.bin", "A crd0 root"},
    {"\\crd0\\dp5kern.bin", "B crd0 root1"},
    {"\\\\crd0\\casio\\dp5ld\\_content\\dp5kern.bin", "C crd0 cas"},
    {"\\\\crd0\\CASIO\\DP5LD\\_CONTENT\\DP5KERN.BIN", "D crd0 UP"},
    {"\\\\drv0\\casio\\dp5ld\\_content\\dp5kern.bin", "E drv0 cas"},
    {"\\\\drv0\\dp5ld\\_content\\dp5kern.bin", "F drv0 id"},
    {"\\\\drv0\\CASIO\\DP5LD\\_CONTENT\\DP5KERN.BIN", "G drv0 UP"},
    {"\\\\drv0\\DP5LD\\_CONTENT\\DP5KERN.BIN", "H drv0 id UP"},
    /* 配布の ID が DP5LP のとき、OS が置く _content の下は dp5lp になる(上の C〜H は ID が DP5LD のときの名前) */
    {"\\\\crd0\\casio\\dp5lp\\_content\\dp5kern.bin", "I crd0 lp"},
    {"\\\\crd0\\CASIO\\DP5LP\\_CONTENT\\DP5KERN.BIN", "J crd0 lp UP"},
    {"\\\\drv0\\casio\\dp5lp\\_content\\dp5kern.bin", "K drv0 lp"},
    {"\\\\drv0\\dp5lp\\_content\\dp5kern.bin", "L drv0 lp id"},
    {"\\\\drv0\\CASIO\\DP5LP\\_CONTENT\\DP5KERN.BIN", "M drv0 lp UP"},
    {"\\\\drv0\\DP5LP\\_CONTENT\\DP5KERN.BIN", "N drv0 lp id UP"},
#endif
};
#define NCAND ((int)(sizeof(cands) / sizeof(cands[0])))

/* -2: OS が「終了」と解釈する唯一の値。OS へ戻る全経路はこれを返す */
#define OS_RET(code) ((void)(code), -2)

int main(void *arg) {
    int fd = -1, k, size, total, got, want;
    u32 sum, sum2, old_sr, i, slen;
    volatile u32 *dst;
    const u32 *src;

    if (*(long *)arg == 1) return -1;
#ifdef DP5_EXQLEM
    /* No model, revision, or CPU-ID whitelist in the emulator build.
     * Keep only structural validation of the live syscall pointer. */
    if (!dp5_ptr16_ok(rd32_hw(DP5_GATE_PTR_ADDR))) return OS_RET(1);
#elif defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
    if (!dp5_hw_gate(rd32_hw)) return OS_RET(1);
    /* First hardware milestone is read-only identification. Do not stage
     * or take over until the candidate arena has been independently verified. */
#ifndef DP5_HW_STAGE_VERIFIED
    return OS_RET(1);
#endif
#else
    if (dp5_gate(rd32_hw) != DP5_GATE_OK) return OS_RET(1);
#endif
    slen = (u32)(stub_blob_end - stub_blob_start);
    if (slen == 0u || slen > DP5_STUB_MAX || (slen & 3u) != 0u) return OS_RET(2);

    arch_ocbp_range(DP5_VRAM_P1, DP5_VRAM_BYTES / 32u);
    sc_rect(VRAM, 0, 0, DP5_SCREEN_W, DP5_SCREEN_H, 0);
    sl = 0;
    sn = 0;
#ifdef DP5_EXQLEM
    s_s("DP5LD EXQLEM (generic DP5/6)");
    s_emit(SC_COL_TEXT);
    s_s("LIVE FIRMWARE DISPATCHER ");
    s_h(rd32_hw(DP5_GATE_PTR_ADDR));
    s_emit(SC_COL_OK);
#elif defined(DP5_HW_D6600)
    s_s("DP5LD D6600 CN experimental");
    s_emit(SC_COL_TEXT);
#elif defined(DP5_HW_A8500)
    s_s("DP5LD A8500 JP experimental");
    s_emit(SC_COL_TEXT);
#else
    s_s("DP5LD LOADER v5 (XD-A4850 only)");
    s_emit(SC_COL_TEXT);
    s_s("GATE OK (OS 02.01 2010/07/30)");
    s_emit(SC_COL_OK);
#endif

    /* 置き場のキャッシュ行を、OS が動いているうちに掃く(古い写しが読み込み後の内容を隠さないように) */
    arch_ocbp_range(DP5_ZIMG_P1, (DP5_STUB_PHYS + DP5_STUB_MAX - DP5_ZIMG_PHYS) / 32u);

    for (k = 0; k < NCAND; k++) {
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
        for (i = 0; i + 1 < sizeof(path_bounce) && cands[k].path[i]; i++)
            path_bounce[i] = cands[k].path[i];
        path_bounce[i] = 0;
        fd = arch_svc((int)path_bounce, MODE_RD, 0, N_OPEN);
#else
        fd = arch_svc((int)cands[k].path, MODE_RD, 0, N_OPEN);
#endif
        s_s("OPEN ");
        s_s(cands[k].name);
        s_s(" -> ");
        s_d(fd);
        s_emit(fd >= 0 ? SC_COL_OK : SC_COL_TEXT);
        if (fd >= 0) break;
    }
    if (fd < 0) {
        s_s("OPEN NG: no path opened");
        s_emit(SC_COL_NG);
        s_s("BACK TO OS");
        s_emit(SC_COL_TEXT);
        hold_long();
        return OS_RET(3);
    }
    size = arch_svc(fd, 0, 0, N_SIZE);
    s_s("SIZE ");
    s_d(size);
    s_emit(dp5_size_ok(size) ? SC_COL_OK : SC_COL_NG);
    if (!dp5_size_ok(size)) {
        arch_svc(fd, 0, 0, N_CLOSE);
        s_s("SIZE NG. BACK TO OS");
        s_emit(SC_COL_NG);
        hold_long();
        return OS_RET(4);
    }
    total = 0;
    while (total < size) {
        want = size - total;
        if (want > CHUNK) want = CHUNK;
#if defined(DP5_EXQLEM) || defined(DP5_HW_D6600) || defined(DP5_HW_A8500)
        got = arch_svc(fd, (int)read_bounce, want, N_READ);
        if (got > 0 && got <= want) {
            volatile u8 *dest = (volatile u8 *)(DP5_ZIMG_P2 + (u32)total);
            for (i = 0; i < (u32)got; i++) dest[i] = read_bounce[i];
        }
#else
        got = arch_svc(fd, (int)(DP5_ZIMG_P2 + (u32)total), want, N_READ);
#endif
        if (got <= 0 || got > want) {
            arch_svc(fd, 0, 0, N_CLOSE);
            s_s("READ NG ret ");
            s_d(got);
            s_s(" at ");
            s_d(total);
            s_emit(SC_COL_NG);
            s_s("BACK TO OS");
            s_emit(SC_COL_TEXT);
            hold_long();
            return OS_RET(5);
        }
        total += got;
        /* 512 KiB を越えるごと、と最後に進み具合を出す(DP10 のローダと同じ条件) */
        if ((total & 0x7FFFF) < got || total == size) {
            s_s("READ ");
            s_d(total / 1024);
            s_s("/");
            s_d(size / 1024);
            s_s(" KiB");
            s_emit(SC_COL_TEXT);
        }
    }
    got = arch_svc(fd, 0, 0, N_CLOSE);
    s_s("CLOSE -> ");
    s_d(got);
    s_emit(SC_COL_TEXT);
    sum = zsum((u32)size);
    s_s("BYTES ");
    s_d(total);
    s_s(" SUM ");
    s_h(sum);
    s_emit(SC_COL_INFO);

    /* ここから OS を止める準備。判断(照合・大きさ・読込み)は済んでいる。引き継ぎ直前の行を保つ(DP10 のローダの成功経路と同じ) */
    s_s("ALL OK. JUMP TO KERNEL");
    s_emit(SC_COL_OK);
    s_s("UNCOMPRESSING KERNEL (ABOUT 8 S)");
    s_emit(SC_COL_INFO);
    hold();
    old_sr = arch_mask_irq();
    arch_ocbp_range(DP5_RAM_P1, DP5_RAM_BYTES / 32u);
    sum2 = zsum((u32)size);
    if (sum2 != sum) {
        arch_set_sr(old_sr);
        s_s("VERIFY NG ");
        s_h(sum2);
        s_s(". BACK TO OS");
        s_emit(SC_COL_NG);
        hold_long();
        return OS_RET(6);
    }
    dst = (volatile u32 *)DP5_STUB_P2;
    src = (const u32 *)stub_blob_start;
    for (i = 0u; i < slen / 4u; i++) dst[i] = src[i];
    for (i = 0u; i < slen / 4u; i++) {
        if (dst[i] != src[i]) {
            arch_set_sr(old_sr);
            s_s("STUB COPY NG. BACK TO OS");
            s_emit(SC_COL_NG);
            hold_long();
            return OS_RET(7);
        }
    }
    arch_goto(DP5_STUB_P2);
    return OS_RET(8); /* 到達しない */
}
