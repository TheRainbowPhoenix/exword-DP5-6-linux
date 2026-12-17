/* SPDX-License-Identifier: MIT */
/* dp5ld の置き場と大きさの検査。OS を止める前の判断(zImage が空き帯に収まるか)だけを持つ純粋な定義で、ホスト試験から直接 include する。
   空き帯は、OS が使っていない RAM の帯を静的に調べて決めた推定で、zImage の置き場として実機で動いた。
   VRAM は 0x0C200000(OS の画面。528 x 320 x 2 バイト)。zImage は物理 0x0C254000(入口は P1 0x8C254000)に置く。 */
#ifndef DP5_PLAN_H
#define DP5_PLAN_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define DP5_RAM_PHYS 0x0C000000u
#if defined(DP5_EXQLEM) && (defined(DP5_HW_D6600) || defined(DP5_HW_A8500))
#error physical and emulator profiles are mutually exclusive
#endif
#if defined(DP5_HW_D6600) && defined(DP5_HW_A8500)
#error select exactly one physical profile
#endif
#ifdef DP5_HW_D6600
#define DP5_RAM_BYTES 0x01000000u
#elif defined(DP5_EXQLEM)
/* ExQlem exposes 16 MiB. The kernel expands below the staging area before reclaiming it. */
#define DP5_RAM_BYTES 0x01000000u
#else
#define DP5_RAM_BYTES 0x00800000u /* 8 MiB */
#endif
#define DP5_RAM_P1 0x8C000000u
#define DP5_RAM_P2 0xAC000000u

#define DP5_VRAM_PHYS 0x0C200000u
#define DP5_VRAM_P1 0x8C200000u
#define DP5_VRAM_P2 0xAC200000u
#define DP5_VRAM_BYTES 0x00052800u /* 528 x 320 x 2 */
#define DP5_SCREEN_W 528
#define DP5_SCREEN_H 320

/* 空き帯(静的な推定): 物理 0x0C253C24 〜 0x0C3A0000。zImage は 4 KiB 境界の 0x0C254000 から置く。 */
#ifdef DP5_HW_D6600
/* Candidate arena from Neptune d01.c, not a hardware-verified reservation. */
#define DP5_BAND_LIMIT_PHYS 0x0CB00000u
#define DP5_ZIMG_PHYS 0x0C800000u
#define DP5_ZIMG_P1 0x8C800000u
#define DP5_ZIMG_P2 0xAC800000u
#define DP5_STUB_PHYS 0x0CAFF000u
#define DP5_STUB_P2 0xACAFF000u
#elif defined(DP5_HW_A8500)
/* Only the part of Neptune's reported arena below the 8 MiB limit. */
#define DP5_BAND_LIMIT_PHYS 0x0C800000u
#define DP5_ZIMG_PHYS 0x0C700000u
#define DP5_ZIMG_P1 0x8C700000u
#define DP5_ZIMG_P2 0xAC700000u
#define DP5_STUB_PHYS 0x0C7FF000u
#define DP5_STUB_P2 0xAC7FF000u
#elif defined(DP5_EXQLEM)
#define DP5_BAND_LIMIT_PHYS 0x0CC00000u
#define DP5_ZIMG_PHYS 0x0C800000u
#define DP5_ZIMG_P1 0x8C800000u
#define DP5_ZIMG_P2 0xAC800000u
#define DP5_STUB_PHYS 0x0CBFF000u
#define DP5_STUB_P2 0xACBFF000u
#else
#define DP5_BAND_LIMIT_PHYS 0x0C3A0000u
#define DP5_ZIMG_PHYS 0x0C254000u
#define DP5_ZIMG_P1 0x8C254000u
#define DP5_ZIMG_P2 0xAC254000u
#define DP5_STUB_PHYS 0x0C39F000u
#define DP5_STUB_P2 0xAC39F000u
#endif
#define DP5_STUB_MAX 0x1000u
/* zImage のファイルの終わりから、展開スタブの bss・ヒープの終わりまでの余裕(バイト)。ビルド(zImage 794,656 バイト)の実測は 0x155F0(87,536)で、
   余裕を見て 0x20000(128 KiB)とする。実ビルドが上回らないことは scripts/check_layout.py がビルドごとに確かめる。 */
#define DP5_ZIMG_TAIL 0x00020000u
#define DP5_ZIMG_MIN 0x00001000u
#define DP5_ZIMG_MAX (DP5_STUB_PHYS - DP5_ZIMG_PHYS - DP5_ZIMG_TAIL)

typedef char dp5_chk_physical_ram[(DP5_BAND_LIMIT_PHYS <= DP5_RAM_PHYS + DP5_RAM_BYTES) ? 1 : -1];
typedef char dp5_chk_stub_in_band[(DP5_STUB_PHYS + DP5_STUB_MAX <= DP5_BAND_LIMIT_PHYS) ? 1 : -1];
typedef char dp5_chk_zimg_after_vram[(DP5_ZIMG_PHYS >= DP5_VRAM_PHYS + DP5_VRAM_BYTES) ? 1 : -1];
typedef char dp5_chk_zimg_pos[(DP5_ZIMG_P1 == (DP5_ZIMG_PHYS | 0x80000000u) && DP5_ZIMG_P2 == (DP5_ZIMG_PHYS | 0xA0000000u)) ? 1 : -1];
typedef char dp5_chk_vram_pos[(DP5_VRAM_P1 == (DP5_VRAM_PHYS | 0x80000000u) && DP5_VRAM_P2 == (DP5_VRAM_PHYS | 0xA0000000u)) ? 1 : -1];
typedef char dp5_chk_stub_pos[(DP5_STUB_P2 == (DP5_STUB_PHYS | 0xA0000000u)) ? 1 : -1];

/* zImage の大きさ(OS のファイル API が返す値)を受け入れるか。1 = 受け入れる。負・小さすぎ・MAX 超過は 0。OS を止める前に呼ぶ。 */
static inline int dp5_size_ok(int size) {
    if (size < 0) return 0;
    if ((u32)size < DP5_ZIMG_MIN) return 0;
    if ((u32)size > DP5_ZIMG_MAX) return 0;
    return 1;
}

#endif
