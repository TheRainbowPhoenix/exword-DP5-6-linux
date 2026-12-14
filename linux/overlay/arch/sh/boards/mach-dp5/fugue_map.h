/* SPDX-License-Identifier: GPL-2.0-only */
/* Read-only Fugue record translation. Format documented by wince-classpad:
 * https://github.com/KaraRyougi/wince-classpad/blob/main/bsp/classpad50/SRC/INC/classpad_fugue.h
 * and Neptune drivers/fugue.c. No assumptions about the DP5 flash location.
 * Keep just a 16-bit record location per logical cluster. For duplicates,
 * read the previous record's version from flash instead of allocating
 * a second (32-bit) version array. This also keeps scan-time RAM bounded.
 */
#ifndef DP5_FUGUE_MAP_H
#define DP5_FUGUE_MAP_H
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

#define FG_SECTOR 0x20000u
#define FG_PAGE 0x1000u
#define FG_META 0x1f000u
#define FG_RECORD 64u
#define FG_SLOTS 30u
#define FG_MAX_SECTORS 256u
#define FG_BLOCK 512u

struct dp5_fugue {
    int (*read)(void *ctx, unsigned off, void *dst, unsigned len);
    void *ctx;
    unsigned sectors;
    unsigned short *loc; /* sectors * FG_SLOTS entries, zero = absent */
    unsigned live;
};

static inline unsigned fg_be32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 |
           (unsigned)p[2] << 8 | p[3];
}
static inline unsigned fg_le16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}
static inline unsigned fg_le32(const unsigned char *p)
{
    return fg_le16(p) | fg_le16(p + 2) << 16;
}

/* Record ECC: six column parity bits and complementary byte-index parity.
 * The on-flash layout interleaves index/complement bits in two bytes.
 * Byte-only decoding works on both endian variants.
 */
static inline void fg_ecc(const unsigned char *m, unsigned char e[3])
{
    static const unsigned char column[8] = {
        0x15, 0x16, 0x19, 0x1a, 0x25, 0x26, 0x29, 0x2a
    };
    unsigned p = 0xff, row = 0xff, inv = 0xff;
    unsigned i, bit, k;
    for (i = 0; i < 37; i++) {
        unsigned odd = 0;
        for (bit = 0; bit < 8; bit++)
            if (m[i] & (1u << bit)) {
                p ^= column[bit];
                odd ^= 1;
            }
        if (odd) {
            row ^= i;
            inv ^= i ^ 0xff;
        }
    }
    e[0] = (unsigned char)(p | 0xc0);
    for (k = 0; k < 2; k++) {
        unsigned v = 0;
        for (bit = 0; bit < 4; bit++) {
            v |= ((inv >> (4 * k + bit)) & 1u) << (2 * bit);
            v |= ((row >> (4 * k + bit)) & 1u) << (2 * bit + 1);
        }
        e[k + 1] = (unsigned char)v;
    }
}

static inline int fg_valid(const unsigned char *m)
{
    unsigned char e[3];
    if (m[0] != 0x11 || m[1] != 0x0f ||
        m[34] != 'Z' || m[35] != 'Z' || m[36] != 'Z')
        return 0;
    fg_ecc(m, e);
    return !memcmp(e, m + 37, 3);
}
static inline unsigned fg_meta_offset(unsigned loc)
{
    return (loc / 32) * FG_SECTOR + FG_META + (loc % 32) * FG_RECORD;
}

static inline int fg_scan(struct dp5_fugue *f)
{
    unsigned s, slot, lc, loc, prev;
    unsigned char m[FG_RECORD], v[4];
    if (!f->read || !f->loc || !f->sectors || f->sectors > FG_MAX_SECTORS)
        return -1;
    f->live = 0;
    memset(f->loc, 0, f->sectors * FG_SLOTS * sizeof(*f->loc));
    for (s = 0; s < f->sectors; s++) {
        for (slot = 1; slot <= FG_SLOTS; slot++) {
            loc = s * 32 + slot;
            if (f->read(f->ctx, fg_meta_offset(loc), m, sizeof(m)))
                return -1;
            if (!fg_valid(m))
                continue;
            lc = (unsigned)m[6] << 8 | m[7];
            if (lc >= f->sectors * FG_SLOTS)
                continue;
            prev = f->loc[lc];
            if (prev) {
                if (f->read(f->ctx, fg_meta_offset(prev) + 2, v, sizeof(v)))
                    return -1;
                /* Smaller version wins; equal versions keep the first. */
                if (fg_be32(m + 2) >= fg_be32(v))
                    continue;
            } else {
                f->live++;
            }
            f->loc[lc] = (unsigned short)loc;
        }
    }
    return 0;
}

static inline int fg_read(struct dp5_fugue *f, unsigned off, void *dst,
                          unsigned len)
{
    unsigned total = f->sectors * FG_SLOTS * FG_PAGE;
    unsigned char *out = dst;
    if (off > total || len > total - off)
        return -1;
    while (len) {
        unsigned in = off % FG_PAGE;
        unsigned n = FG_PAGE - in;
        unsigned loc = f->loc[off / FG_PAGE];
        if (n > len)
            n = len;
        if (!loc) {
            memset(out, 0xff, n);
        } else if (f->read(f->ctx, (loc / 32) * FG_SECTOR +
                           (loc % 32) * FG_PAGE + in, out, n)) {
            return -1;
        }
        out += n;
        off += n;
        len -= n;
    }
    return 0;
}

/* Recognise FAT12/16 BPB, not arbitrary 0x55aa data. Linux's FAT driver
 * performs the complete filesystem validation after mounting.
 */
static inline unsigned fg_fat_size(const unsigned char *b, unsigned limit)
{
    unsigned spc = b[13], reserved = fg_le16(b + 14);
    unsigned fats = b[16], root = fg_le16(b + 17);
    unsigned total = fg_le16(b + 19), fat = fg_le16(b + 22);
    unsigned overhead;
    if (!total)
        total = fg_le32(b + 32);
    if ((b[0] != 0xeb && b[0] != 0xe9) ||
        b[510] != 0x55 || b[511] != 0xaa || fg_le16(b + 11) != FG_BLOCK ||
        !spc || spc > 128 || (spc & (spc - 1)) || !reserved ||
        !fats || fats > 2 || !root || !fat || !total || total > limit)
        return 0;
    overhead = reserved + fats * fat + (root * 32 + 511) / 512;
    if (total <= overhead || (total - overhead) / spc >= 65525)
        return 0;
    return total;
}

/* Expose just the FAT partition (or a superfloppy) rather than registering
 * a synthetic whole disk and allocating Linux partition metadata.
 */
static inline int fg_partition(struct dp5_fugue *f, unsigned *start,
                               unsigned *blocks)
{
    unsigned char b[FG_BLOCK];
    unsigned limit = f->sectors * FG_SLOTS * (FG_PAGE / FG_BLOCK);
    unsigned at, n, type;
    if (!f->live || fg_read(f, 0, b, sizeof(b)))
        return -1;
    n = fg_fat_size(b, limit);
    if (n) {
        *start = 0;
        *blocks = n;
        return 0;
    }
    type = b[450];
    if (b[510] != 0x55 || b[511] != 0xaa ||
        (type != 0x01 && type != 0x04 && type != 0x06 && type != 0x0e))
        return -1;
    at = fg_le32(b + 454);
    n = fg_le32(b + 458);
    if (!at || at >= limit || !n || n > limit - at ||
        fg_read(f, at * FG_BLOCK, b, sizeof(b)))
        return -1;
    n = fg_fat_size(b, n);
    if (!n)
        return -1;
    *start = at;
    *blocks = n;
    return 0;
}
#endif
