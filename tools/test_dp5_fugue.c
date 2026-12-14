/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../linux/overlay/arch/sh/boards/mach-dp5/fugue_map.h"

static unsigned char image[2 * FG_SECTOR];
static unsigned short loc[2 * FG_SLOTS];
static int read_image(void *ctx, unsigned off, void *dst, unsigned len)
{
    if (off > sizeof(image) || len > sizeof(image) - off)
        return -1;
    memcpy(dst, (unsigned char *)ctx + off, len);
    return 0;
}

static unsigned char *record(unsigned slot, unsigned lc, unsigned version)
{
    unsigned char *m = image + fg_meta_offset(slot);
    unsigned char *p = image + (slot / 32) * FG_SECTOR + (slot % 32) * FG_PAGE;
    m[0] = 0x11; m[1] = 0x0f;
    m[2] = version >> 24; m[3] = version >> 16;
    m[4] = version >> 8; m[5] = version;
    m[6] = lc >> 8; m[7] = lc;
    m[34] = m[35] = m[36] = 'Z';
    fg_ecc(m, m + 37);
    return p;
}

static void bpb(unsigned char *p)
{
    memset(p, 0, FG_BLOCK);
    p[0] = 0xeb; p[12] = 2; /* 512 bytes */
    p[13] = 1; p[14] = 1; p[16] = 2; p[17] = 16;
    p[19] = 32; p[22] = 1;
    p[510] = 0x55; p[511] = 0xaa;
}

int main(void)
{
    struct dp5_fugue f = { read_image, image, 2, loc, 0 };
    unsigned char b[FG_PAGE + 16], *m, *p;
    unsigned start, blocks;
    memset(image, 0xff, sizeof(image));
    assert(!fg_scan(&f) && !f.live);
    assert(fg_partition(&f, &start, &blocks));

    p = record(1, 0, 0xfffffffeu);
    memset(p, 0x11, FG_PAGE);
    p = record(2, 0, 0xfffffffdu);
    memset(p, 0x22, FG_PAGE);
    p = record(33, 0, 0xfffffffcu);
    memset(p, 0x33, FG_PAGE);
    p = record(34, 0, 0xfffffffcu); /* tie must not replace 33 */
    memset(p, 0x44, FG_PAGE);
    record(35, 0, 0xfffffffbu); /* corrupted newer record */
    m = image + fg_meta_offset(35);
    m[37] ^= 1;
    record(36, 0xffff, 0); /* out of range */
    p = record(37, 1, 7);
    memset(p, 0x55, FG_PAGE);

    assert(!fg_scan(&f) && f.live == 2 && loc[0] == 33 && loc[1] == 37);
    assert(!fg_read(&f, FG_PAGE - 8, b, sizeof(b)));
    for (unsigned i = 0; i < sizeof(b); i++)
        assert(b[i] == (i < 8 ? 0x33 : i < FG_PAGE + 8 ? 0x55 : 0xff));
    assert(fg_read(&f, 60 * FG_PAGE - 1, b, 2));
    assert(!fg_read(&f, 60 * FG_PAGE, b, 0));

    /* First record contains a valid superfloppy BPB. */
    p = image + FG_SECTOR + FG_PAGE;
    bpb(p);
    assert(!fg_partition(&f, &start, &blocks) && start == 0 && blocks == 32);
    /* Replace with MBR, BPB at LBA 8 (logical cluster 1). */
    memset(p, 0, FG_BLOCK);
    p[450] = 0x06; p[454] = 8; p[458] = 64;
    p[510] = 0x55; p[511] = 0xaa;
    bpb(image + FG_SECTOR + 5 * FG_PAGE);
    assert(!fg_partition(&f, &start, &blocks) && start == 8 && blocks == 32);
    p[459] = 0xff; /* partition extends outside logical device */
    assert(fg_partition(&f, &start, &blocks));
    p[459] = 0; p[458] = 16; /* BPB larger than partition */
    assert(fg_partition(&f, &start, &blocks));
    puts("DP5 FUGUE READ-ONLY MAP PASS");
    return 0;
}
