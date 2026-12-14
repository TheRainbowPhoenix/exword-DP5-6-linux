/* Soft-float: IEEE-754 single precision on 32-bit integers, for the SH4AL-DSP (no FPU).
 * "float" and "double" are both this 32-bit type in SH4CC; values travel as their bit patterns.
 * Round to nearest even; denormals are flushed to zero; infinities are kept, NaN is a quiet NaN.
 * The compiler uses these functions to fold constants, and programs link them from NTRT/libc. */
unsigned __f_pack(int sign, int exp, unsigned m, int extra, int sticky)
{
    unsigned low;
    unsigned half;
    if (extra > 0) {
        low = m & ((1u << extra) - 1);
        half = 1u << (extra - 1);
        m >>= extra;
        if (low > half || (low == half && (sticky || (m & 1))))
            m++;
        else if (low == half && !sticky && !(m & 1))
            ;
    } else if (sticky && 0)
        m++;
    if (m >= (1u << 24)) {
        m >>= 1;
        exp++;
    }
    if (exp >= 255)
        return ((unsigned)sign << 31) | 0x7F800000u;
    if (exp <= 0)
        return (unsigned)sign << 31;
    return ((unsigned)sign << 31) | ((unsigned)exp << 23) | (m & 0x7FFFFFu);
}
int __f_is_nan(unsigned a) { return (a & 0x7F800000u) == 0x7F800000u && (a & 0x7FFFFFu); }
int __f_is_zero(unsigned a) { return (a & 0x7F800000u) == 0; }
int __f_msb(unsigned v)
{
    int n = 0;
    if (v >> 16) { n += 16; v >>= 16; }
    if (v >> 8) { n += 8; v >>= 8; }
    if (v >> 4) { n += 4; v >>= 4; }
    if (v >> 2) { n += 2; v >>= 2; }
    if (v >> 1) n += 1;
    return n;
}
unsigned __fadd(unsigned a, unsigned b)
{
    int sa = a >> 31;
    int sb = b >> 31;
    int ea = (a >> 23) & 255;
    int eb = (b >> 23) & 255;
    unsigned ma;
    unsigned mb;
    unsigned m;
    int diff;
    int sticky = 0;
    int e;
    int s;
    int top;
    if (__f_is_nan(a) || __f_is_nan(b))
        return 0x7FC00000u;
    if (ea == 255) {
        if (eb == 255 && sa != sb)
            return 0x7FC00000u;
        return a;
    }
    if (eb == 255)
        return b;
    if (ea == 0 && eb == 0)
        return (sa & sb) ? 0x80000000u : 0;
    if (ea == 0)
        return b;
    if (eb == 0)
        return a;
    ma = ((a & 0x7FFFFFu) | 0x800000u) << 3;
    mb = ((b & 0x7FFFFFu) | 0x800000u) << 3;
    if (ea < eb || (ea == eb && ma < mb)) {
        m = ma; ma = mb; mb = m;
        diff = ea; ea = eb; eb = diff;
        diff = sa; sa = sb; sb = diff;
    }
    diff = ea - eb;
    if (diff) {
        if (diff > 27) {
            sticky = mb != 0;
            mb = 0;
        } else {
            sticky = (mb & ((1u << diff) - 1)) != 0;
            mb >>= diff;
        }
    }
    if (sticky)
        mb |= 1;
    s = sa;
    e = ea;
    if (sa == sb)
        m = ma + mb;
    else
        m = ma - mb;
    if (!m)
        return 0;
    top = __f_msb(m);
    if (top > 26) {
        sticky = m & 1;
        m >>= 1;
        m |= sticky;
        e++;
        top = 26;
    }
    while (top < 26) {
        m <<= 1;
        e--;
        top++;
    }
    return __f_pack(s, e, m, 3, 0);
}
unsigned __fneg(unsigned a) { return a ^ 0x80000000u; }
unsigned __fsub(unsigned a, unsigned b) { return __fadd(a, b ^ 0x80000000u); }
unsigned __fmul(unsigned a, unsigned b)
{
    int s = (a >> 31) ^ (b >> 31);
    int ea = (a >> 23) & 255;
    int eb = (b >> 23) & 255;
    unsigned ma;
    unsigned mb;
    unsigned a0;
    unsigned a1;
    unsigned b0;
    unsigned b1;
    unsigned p0;
    unsigned p1;
    unsigned p2;
    unsigned hi;
    unsigned lo;
    unsigned t;
    int shift;
    unsigned m;
    unsigned rest;
    unsigned half;
    if (__f_is_nan(a) || __f_is_nan(b))
        return 0x7FC00000u;
    if (ea == 255 || eb == 255) {
        if ((ea == 255 && eb == 0) || (eb == 255 && ea == 0))
            return 0x7FC00000u;
        return ((unsigned)s << 31) | 0x7F800000u;
    }
    if (ea == 0 || eb == 0)
        return (unsigned)s << 31;
    ma = (a & 0x7FFFFFu) | 0x800000u;
    mb = (b & 0x7FFFFFu) | 0x800000u;
    a0 = ma & 0xFFF;
    a1 = ma >> 12;
    b0 = mb & 0xFFF;
    b1 = mb >> 12;
    p0 = a0 * b0;
    p1 = a1 * b0 + a0 * b1;
    p2 = a1 * b1;
    /* V = p2 << 24 + p1 << 12 + p0 as hi:lo */
    hi = (p2 >> 8) + (p1 >> 20);
    lo = p2 << 24;
    t = p1 << 12;
    lo += t;
    if (lo < t)
        hi++;
    lo += p0;
    if (lo < p0)
        hi++;
    shift = 23 + ((hi >> 15) & 1); /* V is 47 or 48 bits */
    m = (hi << (32 - shift)) | (lo >> shift);
    rest = lo & ((1u << shift) - 1);
    half = 1u << (shift - 1);
    if (rest > half || (rest == half && (m & 1)))
        m++;
    return __f_pack(s, ea + eb - 127 + (shift - 23), m, 0, 0) ;
}
unsigned __fdiv(unsigned a, unsigned b)
{
    int s = (a >> 31) ^ (b >> 31);
    int ea = (a >> 23) & 255;
    int eb = (b >> 23) & 255;
    unsigned ma;
    unsigned mb;
    unsigned q = 0;
    unsigned r;
    int i;
    int e;
    if (__f_is_nan(a) || __f_is_nan(b))
        return 0x7FC00000u;
    if (ea == 255) {
        if (eb == 255)
            return 0x7FC00000u;
        return ((unsigned)s << 31) | 0x7F800000u;
    }
    if (eb == 255)
        return (unsigned)s << 31;
    if (eb == 0) {
        if (ea == 0)
            return 0x7FC00000u;
        return ((unsigned)s << 31) | 0x7F800000u;
    }
    if (ea == 0)
        return (unsigned)s << 31;
    ma = (a & 0x7FFFFFu) | 0x800000u;
    mb = (b & 0x7FFFFFu) | 0x800000u;
    r = ma;
    for (i = 0; i < 27; i++) {
        q <<= 1;
        if (r >= mb) {
            q |= 1;
            r -= mb;
        }
        r <<= 1;
    }
    e = ea - eb + 127;
    if (q & (1u << 26))
        return __f_pack(s, e, q, 3, r != 0);
    return __f_pack(s, e - 1, q, 2, r != 0);
}
/* ordering: -1, 0, 1, or 2 when unordered */
int __f_compare(unsigned a, unsigned b)
{
    if (__f_is_nan(a) || __f_is_nan(b))
        return 2;
    if (__f_is_zero(a) && __f_is_zero(b))
        return 0;
    if ((a >> 31) != (b >> 31))
        return (a >> 31) ? -1 : 1;
    if (a == b)
        return 0;
    if (a >> 31)
        return a > b ? -1 : 1;
    return a < b ? -1 : 1;
}
int __flt(unsigned a, unsigned b) { return __f_compare(a, b) == -1; }
int __fle(unsigned a, unsigned b)
{
    int c = __f_compare(a, b);
    return c == -1 || c == 0;
}
int __feq(unsigned a, unsigned b) { return __f_compare(a, b) == 0; }
int __fne(unsigned a, unsigned b) { return __f_compare(a, b) != 0; }
unsigned __utof(unsigned v)
{
    int p;
    if (!v)
        return 0;
    p = __f_msb(v);
    if (p <= 23)
        return __f_pack(0, 127 + p, v << (23 - p), 0, 0);
    return __f_pack(0, 127 + p, v, p - 23, 0);
}
unsigned __itof(int v)
{
    if (v < 0)
        return __utof(0u - (unsigned)v) | 0x80000000u;
    return __utof(v);
}
unsigned __ftou(unsigned a)
{
    int e = (a >> 23) & 255;
    unsigned m;
    if (e < 127 || (a >> 31))
        return 0;
    e -= 127;
    if (e >= 32)
        return 0xFFFFFFFFu;
    m = (a & 0x7FFFFFu) | 0x800000u;
    if (e >= 23)
        return m << (e - 23);
    return m >> (23 - e);
}
int __ftoi(unsigned a)
{
    unsigned v;
    if ((a >> 31) == 0) {
        v = __ftou(a);
        return v > 0x7FFFFFFFu ? 0x7FFFFFFF : v;
    }
    v = __ftou(a & 0x7FFFFFFFu);
    return v > 0x7FFFFFFFu ? 0x80000000u : 0 - v;
}
