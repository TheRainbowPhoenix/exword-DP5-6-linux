/* SH4AL-DSP instruction encoder, shared by asmsh_lite and by SH4CC's __asm__ functions.
 * No heap; the only writable table is a 440 byte index. DSP operation words are computed from bit
 * fields. The includer provides sh4_label(): address of a label, or -1 if unknown.
 */
int sh4_label(char *name);

/* integer instructions: "MNEMONIC pattern opcode|"
 * pattern: n/m register (bits 8-11 / 4-7), i imm8, d disp4, g disp8 (GBR), s/t branch 8/12,
 * p PC-relative literal, * ignores operands, anything else must match literally. */
char *sh4_table_a =
    "MOV #i,n E000|MOV m,n 6003|MOV p,n D000|"
    "MOV.B m,@(R0,n) 0004|MOV.B @(R0,m),n 000C|MOV.B R0,@(g,GBR) C000|MOV.B @(g,GBR),R0 C400|MOV.B "
    "m,@-n 2004|MOV.B @m+,n 6004|MOV.B @m,n 6000|MOV.B m,@n 2000|MOV.B R0,@(d,m) 8000|MOV.B "
    "@(d,m),R0 8400|"
    "MOV.W m,@(R0,n) 0005|MOV.W @(R0,m),n 000D|MOV.W R0,@(g,GBR) C100|MOV.W @(g,GBR),R0 C500|MOV.W "
    "m,@-n 2005|MOV.W @m+,n 6005|MOV.W @m,n 6001|MOV.W m,@n 2001|MOV.W R0,@(d,m) 8100|MOV.W "
    "@(d,m),R0 8500|MOV.W p,n 9000|"
    "MOV.L m,@(R0,n) 0006|MOV.L @(R0,m),n 000E|MOV.L R0,@(g,GBR) C200|MOV.L @(g,GBR),R0 C600|MOV.L "
    "m,@-n 2006|MOV.L @m+,n 6006|MOV.L @m,n 6002|MOV.L m,@n 2002|MOV.L m,@(d,n) 1000|MOV.L "
    "@(d,m),n 5000|MOV.L p,n D000|"
    "ADD #i,n 7000|ADD m,n 300C|ADDC m,n 300E|ADDV m,n 300F|SUB m,n 3008|SUBC m,n 300A|SUBV m,n "
    "300B|"
    "CMP/EQ #i,R0 8800|CMP/EQ m,n 3000|CMP/HS m,n 3002|CMP/GE m,n 3003|CMP/HI m,n 3006|CMP/GT m,n "
    "3007|CMP/STR m,n 200C|CMP/PZ n 4011|CMP/PL n 4015|"
    "AND #i,R0 C900|AND m,n 2009|OR #i,R0 CB00|OR m,n 200B|XOR #i,R0 CA00|XOR m,n 200A|TST #i,R0 "
    "C800|TST m,n 2008|"
    "AND.B #i,@(R0,GBR) CD00|OR.B #i,@(R0,GBR) CF00|XOR.B #i,@(R0,GBR) CE00|TST.B #i,@(R0,GBR) "
    "CC00|"
    "NOT m,n 6007|NEG m,n 600B|NEGC m,n 600A|EXTS.B m,n 600E|EXTS.W m,n 600F|EXTU.B m,n "
    "600C|EXTU.W m,n 600D|SWAP.B m,n 6008|SWAP.W m,n 6009|XTRCT m,n 200D|";
char *sh4_table_b =
    "DIV0S m,n 2007|DIV0U * 0019|DIV1 m,n 3004|MULS.W m,n 200F|MULU.W m,n 200E|MUL.L m,n "
    "0007|DMULS.L m,n 300D|DMULU.L m,n 3005|MAC.W @m+,@n+ 400F|MAC.L @m+,@n+ 000F|"
    "SHLL n 4000|SHLR n 4001|SHLL2 n 4008|SHLR2 n 4009|SHLL8 n 4018|SHLR8 n 4019|SHLL16 n "
    "4028|SHLR16 n 4029|SHAL n 4020|SHAR n 4021|ROTL n 4004|ROTR n 4005|ROTCL n 4024|ROTCR n "
    "4025|SHAD m,n 400C|SHLD m,n 400D|DT n 4010|"
    "BT s 8900|BF s 8B00|BT/S s 8D00|BF/S s 8F00|BRA t A000|BSR t B000|BRAF n 0023|BSRF n 0003|JMP "
    "@n 402B|JSR @n 400B|LDRS s 8C00|LDRE s 8E00|"
    "NOP * 0009|RTS * 000B|RTE * 002B|CLRT * 0008|SETT * 0018|CLRS * 0048|SETS * 0058|CLRMAC * "
    "0028|SLEEP * 001B|LDTLB * 0038|SYNCO * 00AB|CLRDMXY * 0088|SETDMX * 0098|SETDMY * 00C8|"
    "MOVT n 0029|TAS.B @n 401B|TRAPA #i C300|MOVA p,R0 C700|TRACE n 0043|PREF @n 0083|OCBI @n "
    "0093|OCBP @n 00A3|OCBWB @n 00B3|PREFI @n 00D3|ICBI @n 00E3|"
    "MOVCA.L R0,@n 00C3|MOVCO.L R0,@n 0073|MOVLI.L @n,R0 0063|MOVUA.L @n,R0 40A9|SETRC #i "
    "8200|LDRC #i 8A00|";
char *sh4_table_c = "LDC n,SR 400E|LDC n,GBR 401E|LDC n,VBR 402E|LDC n,SSR 403E|LDC n,SPC 404E|LDC "
                    "n,SGR 403A|LDC n,DBR 40FA|"
                    "LDC.L @n+,SR 4007|LDC.L @n+,GBR 4017|LDC.L @n+,VBR 4027|LDC.L @n+,SSR "
                    "4037|LDC.L @n+,SPC 4047|LDC.L @n+,SGR 4036|LDC.L @n+,DBR 40F6|"
                    "STC SR,n 0002|STC GBR,n 0012|STC VBR,n 0022|STC SSR,n 0032|STC SPC,n 0042|STC "
                    "SGR,n 003A|STC DBR,n 00FA|"
                    "STC.L SR,@-n 4003|STC.L GBR,@-n 4013|STC.L VBR,@-n 4023|STC.L SSR,@-n "
                    "4033|STC.L SPC,@-n 4043|STC.L SGR,@-n 4032|STC.L DBR,@-n 40F2|"
                    "LDS n,MACH 400A|LDS n,MACL 401A|LDS n,PR 402A|LDS n,DSR 406A|LDS n,A0 "
                    "407A|LDS n,X0 408A|LDS n,X1 409A|LDS n,Y0 40AA|LDS n,Y1 40BA|"
                    "LDS.L @n+,MACH 4006|LDS.L @n+,MACL 4016|LDS.L @n+,PR 4026|"
                    "STS MACH,n 000A|STS MACL,n 001A|STS PR,n 002A|STS DSR,n 006A|STS A0,n "
                    "007A|STS X0,n 008A|STS X1,n 009A|STS Y0,n 00AA|STS Y1,n 00BA|"
                    "STS.L MACH,@-n 4002|STS.L MACL,@-n 4012|STS.L PR,@-n 4022|";

int sh4_upper(int c)
{
    if (c >= 'a' && c <= 'z')
        return c - 32;
    return c;
}
/* case-insensitive: does text equal the first word of ref (ended by space or NUL)? */
int sh4_is(char *text, char *ref)
{
    while (*text && sh4_upper(*text) == *ref) {
        text++;
        ref++;
    }
    return !*text && (!*ref || *ref == ' ');
}
/* index of name in a space separated list, or -1 */
int sh4_pick(char *list, char *name)
{
    int i = 0;
    int first = sh4_upper(name[0]);
    while (*list) {
        if (*list == first && sh4_is(name, list))
            return i;
        while (*list && *list != ' ')
            list++;
        if (*list)
            list++;
        i++;
    }
    return -1;
}
int sh4_digit(int c)
{
    c = sh4_upper(c);
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return 99;
}
int sh4_error_number;
/* decimal, 0x.., H'.., ..H with optional sign; returns 1 if text is a number */
int sh4_number(char *text, int *value)
{
    int negative = 0;
    int radix = 10;
    int n = 0;
    int length = 0;
    int i;
    int d;
    if (*text == '-') {
        negative = 1;
        text++;
    } else if (*text == '+')
        text++;
    while (text[length])
        length++;
    if (sh4_upper(text[0]) == 'H' && text[1] == '\'') {
        radix = 16;
        text += 2;
        length -= 2;
    } else if (text[0] == '0' && sh4_upper(text[1]) == 'X') {
        radix = 16;
        text += 2;
        length -= 2;
    } else if (length > 1 && sh4_upper(text[length - 1]) == 'H' && sh4_digit(text[0]) < 10) {
        radix = 16;
        length--;
    }
    if (length <= 0)
        return 0;
    for (i = 0; i < length; i++) {
        d = sh4_digit(text[i]);
        if (d >= radix)
            return 0;
        n = n * radix + d;
    }
    *value = negative ? -n : n;
    return 1;
}
/* R0..R15 at *s: returns the number and advances, or -1 */
int sh4_register(char **s)
{
    char *p = *s;
    int r;
    if (sh4_upper(*p) != 'R' || p[1] < '0' || p[1] > '9')
        return -1;
    r = p[1] - '0';
    p += 2;
    if (r == 1 && *p >= '0' && *p <= '5')
        r = 10 + *p++ - '0';
    *s = p;
    return r;
}
/* copy up to ',' or ')' (or the end) */
void sh4_field(char **s, char *out)
{
    int n = 0;
    while (**s && **s != ',' && **s != ')' && n < 63) {
        out[n++] = **s;
        (*s)++;
    }
    out[n] = 0;
}
/* match operands against one pattern; adds fields into *word. size is 1, 2 or 4 */
int sh4_match(char *pattern, char *s, int pc, int size, int *word)
{
    char field[64];
    int w = *word;
    int r;
    int v;
    int base;
    int target;
    int wrapped;
    char *probe;
    if (*pattern == '*')
        return 1;
    while (*pattern && *pattern != ' ') {
        switch (*pattern) {
            case 'n':
            case 'm':
                r = sh4_register(&s);
                if (r < 0)
                    return 0;
                w |= r << (*pattern == 'n' ? 8 : 4);
                break;
            case 'i':
                sh4_field(&s, field);
                if (!sh4_number(field, &v))
                    return 0;
                w |= v & 255;
                break;
            case 'd':
            case 'g':
                sh4_field(&s, field);
                if (!sh4_number(field, &v))
                    return 0;
                if (v < 0 || (v & (size - 1)))
                    return 0;
                v = v / size;
                if (v > (*pattern == 'd' ? 15 : 255))
                    return 0;
                w |= v;
                break;
            case 's':
            case 't':
                sh4_field(&s, field);
                target = sh4_label(field);
                if (target < 0)
                    return 0;
                v = (target - (pc + 4)) >> 1;
                r = *pattern == 's' ? 128 : 2048;
                if (v < -r || v >= r) {
                    sh4_error_number = 1;
                    return 0;
                }
                w |= v & (r + r - 1);
                break;
            case 'p':
                wrapped = 0;
                if (s[0] == '@' && s[1] == '(') {
                    s += 2;
                    wrapped = 1;
                }
                probe = s;
                if (*s == '@' || *s == '#' || sh4_register(&probe) >= 0)
                    return 0;
                sh4_field(&s, field);
                base = size == 4 ? (pc + 4) & ~3 : pc + 4;
                target = sh4_label(field);
                if (target >= 0)
                    v = (target - base) / size;
                else if (!sh4_number(field, &v))
                    return 0;
                else
                    v = wrapped ? (v - base) / size : 0;
                if (wrapped) {
                    if (sh4_upper(s[0]) != ',' || sh4_upper(s[1]) != 'P' ||
                        sh4_upper(s[2]) != 'C' || s[3] != ')')
                        return 0;
                    s += 4;
                }
                if (target >= 0 && (v < 0 || v > 255)) {
                    sh4_error_number = 2;
                    return 0;
                }
                w |= v & 255;
                break;
            default:
                if (sh4_upper(*s) != *pattern)
                    return 0;
                s++;
        }
        pattern++;
    }
    if (*s)
        return 0;
    *word = w;
    return 1;
}
/* where each table entry starts (table * 4096 + offset), built on first use: 440 bytes of RAM
 * that make lookups about six times faster than scanning the text */
#define SH4_ENTRY_LIMIT 220
unsigned short sh4_index[SH4_ENTRY_LIMIT];
int sh4_entries;
char *sh4_table(int number)
{
    return number == 0 ? sh4_table_a : number == 1 ? sh4_table_b : sh4_table_c;
}
void sh4_build_index(void)
{
    int table;
    char *start;
    char *p;
    for (table = 0; table < 3; table++) {
        start = sh4_table(table);
        for (p = start; *p; p++) {
            if (sh4_entries < SH4_ENTRY_LIMIT)
                sh4_index[sh4_entries++] = table * 4096 + (p - start);
            while (*p != '|')
                p++;
        }
    }
}
int sh4_integer(char *mnemonic, char *operands, int pc)
{
    char *p;
    char *q;
    char *pattern;
    int entry;
    int word;
    int i;
    int size = 4;
    int length = 0;
    int first = sh4_upper(mnemonic[0]);
    while (mnemonic[length])
        length++;
    if (length > 2 && mnemonic[length - 2] == '.') {
        if (sh4_upper(mnemonic[length - 1]) == 'B')
            size = 1;
        if (sh4_upper(mnemonic[length - 1]) == 'W')
            size = 2;
    }
    if (!sh4_entries)
        sh4_build_index();
    for (entry = 0; entry < sh4_entries; entry++) {
        p = sh4_table(sh4_index[entry] >> 12) + (sh4_index[entry] & 4095);
        if (*p == first && sh4_is(mnemonic, p)) {
            pattern = p;
            while (*pattern != ' ')
                pattern++;
            pattern++;
            q = pattern;
            while (*q != ' ')
                q++;
            word = 0;
            for (i = 1; i <= 4; i++)
                word = word * 16 + sh4_digit(q[i]);
            if (sh4_match(pattern, operands, pc, size, &word))
                return word;
        }
    }
    return -1;
}

/* ----- DSP ----- */
/* split "a,b,c" in place; returns the number of parts */
int sh4_split(char *s, char **part)
{
    int n = 1;
    int depth = 0;
    part[0] = s;
    part[1] = "";
    part[2] = "";
    for (; *s; s++) {
        if (*s == '(')
            depth++;
        if (*s == ')')
            depth--;
        if (*s == ',' && !depth) {
            *s = 0;
            if (n >= 3)
                return 99;
            part[n++] = s + 1;
        }
    }
    return n;
}
int sh4_dsp_register(char *name)
{
    int i = sh4_pick("A1 A0 X0 X1 Y0 Y1 M0 A1G M1 A0G", name);
    if (i < 0)
        return -1;
    if (i == 0)
        return 5;
    if (i == 1)
        return 7;
    return i + 6;
}
/* "@-R4" "@R4" "@R4+" "@R4+R8": returns mode 0, 4, 8 or 12 and the register */
int sh4_address(char *s, int *reg)
{
    int pre = 0;
    int r;
    if (*s != '@')
        return -1;
    s++;
    if (*s == '-') {
        pre = 1;
        s++;
    }
    r = sh4_register(&s);
    if (r < 0)
        return -1;
    *reg = r;
    if (pre)
        return *s ? -1 : 0;
    if (!*s)
        return 4;
    if (*s != '+')
        return -1;
    s++;
    if (!*s)
        return 8;
    if (sh4_pick("R8", s) == 0)
        return 12;
    return -1;
}
/* MOVX/MOVY/MOVS: the instruction word, or -1 */
int sh4_move(char *mnemonic, char *operands)
{
    char *part[3];
    int store;
    int mode;
    int reg;
    int a;
    int d;
    int kind;
    int is_long;
    kind = sh4_pick("MOVX.W MOVX.L MOVY.W MOVS.W MOVS.L", mnemonic);
    if (kind < 0 || sh4_split(operands, part) != 2)
        return -1;
    store = part[0][0] != '@';
    mode = sh4_address(part[store], &reg);
    if (mode < 0)
        return -1;
    if (kind >= 3) { /* MOVS */
        is_long = kind == 4;
        if (mode == 12 || reg < 2 || reg > 5)
            return -1;
        d = sh4_dsp_register(part[1 - store]);
        if (d < 0)
            return -1;
        a = reg >= 4 ? reg : reg + 4;
        return 0xF000 | (a << 8) | (d << 4) | (mode + 2 * is_long + store);
    }
    if (kind < 2) {
        a = reg == 4 ? 0 : reg == 0 ? 1 : reg == 5 ? 2 : reg == 1 ? 3 : -1;
        d = sh4_pick(store ? "A0 X0 A1 X1" : "X0 Y0 X1 Y1", part[1 - store]);
        if (a < 0 || d < 0 || mode == 0)
            return -1;
        return 0xF000 | (a << 8) | (d << 6) | (store << 5) | (kind << 4) | mode;
    }
    a = reg == 6 ? 0 : reg == 7 ? 1 : reg == 2 ? 2 : reg == 3 ? 3 : -1;
    d = sh4_pick(store ? "A0 A1 Y0 Y1" : "Y0 Y1 X0 X1", part[1 - store]);
    if (a < 0 || d < 0 || mode != 4)
        return -1;
    return 0xF000 | (a << 8) | (d << 6) | (store << 4) | 1;
}
/* the second word of a parallel DSP operation, or -1. condition: 0 none, 1 DCT, 2 DCF */
int sh4_operation(char *mnemonic, char *operands, int condition)
{
    char *part[3];
    int n;
    int op;
    int sx;
    int sy;
    int d;
    int low;
    int high;
    int se;
    int sf;
    n = sh4_split(operands, part);
    op = sh4_pick("PADD PSUB PAND POR PXOR PSHA PSHL PADDC PSUBC", mnemonic);
    if (op >= 0) {
        if (n != 3 || (condition && op >= 7))
            return -1;
        high = op == 0   ? 0xB1
               : op == 1 ? 0xA1
               : op == 2 ? 0x95
               : op == 3 ? 0xB5
               : op == 4 ? 0xA5
               : op == 5 ? 0x91
               : op == 6 ? 0x81
               : op == 7 ? 0xB0
                         : 0xA0;
        sx = sh4_pick("X0 X1 A0 A1", part[0]);
        sy = sh4_pick("Y0 Y1 M0 M1", part[1]);
        if (op == 1 && sx < 0) {
            sy = sh4_pick("Y0 Y1 M0 M1", part[0]);
            sx = sh4_pick("X0 X1 A0 A1", part[1]);
            high = 0x85;
        }
        d = sh4_dsp_register(part[2]);
        if (sx < 0 || sy < 0 || d < 0)
            return -1;
        return ((high + condition) << 8) | (sx << 6) | (sy << 4) | d;
    }
    op = sh4_pick("PABS PRND PCOPY PDEC PINC PNEG PSWAP PDMSB", mnemonic);
    if (op >= 0) {
        if (n != 2)
            return -1;
        high = op == 0   ? 0x88
               : op == 1 ? 0x98
               : op == 2 ? 0xD9
               : op == 3 ? 0x89
               : op == 4 ? 0x99
               : op == 5 ? 0xC9
                         : 0x9D;
        low = op == 6 ? 0x10 : 0;
        sx = sh4_pick("X0 X1 A0 A1", part[0]);
        if (sx >= 0)
            low |= sx << 6;
        else {
            sy = sh4_pick("Y0 Y1 M0 M1", part[0]);
            if (sy < 0 || (op == 7))
                return -1;
            high += 0x20;
            low = (sy << 4) | (op == 6 ? 0x40 : 0);
        }
        d = sh4_dsp_register(part[1]);
        if (d < 0)
            return -1;
        if (condition) {
            if (op < 2) {
                high += condition + 1;
                low |= sx >= 0 ? 0x10 : 0x40;
            } else
                high += condition;
        }
        return (high << 8) | low | d;
    }
    if (sh4_pick("PCLR", mnemonic) == 0) {
        d = sh4_dsp_register(part[0]);
        if (n != 1 || d < 0)
            return -1;
        return ((0x8D + condition) << 8) | d;
    }
    if (sh4_pick("PCMP", mnemonic) == 0) {
        sx = sh4_pick("X0 X1 A0 A1", part[0]);
        sy = sh4_pick("Y0 Y1 M0 M1", part[1]);
        if (n != 2 || sx < 0 || sy < 0 || condition)
            return -1;
        return 0x8400 | (sx << 6) | (sy << 4);
    }
    if (sh4_pick("PMULS", mnemonic) == 0) {
        se = sh4_pick("X0 X1 Y0 A1", part[0]);
        sf = sh4_pick("Y0 Y1 X0 A1", part[1]);
        d = sh4_pick("M0 M1 A0 A1", part[2]);
        if (n != 3 || se < 0 || sf < 0 || d < 0 || condition)
            return -1;
        return 0x4000 | (se << 10) | (sf << 8) | (d << 2);
    }
    op = sh4_pick("PSTS PLDS", mnemonic);
    if (op >= 0 && n == 2 && !condition) {
        sx = sh4_pick("MACH MACL", part[op]);
        d = sh4_dsp_register(part[1 - op]);
        if (sx < 0 || d < 0)
            return -1;
        return ((0xCD + sx * 16 + op * 32) << 8) | d;
    }
    return -1;
}
/* PADD/PSUB Sx,Sy,Du PMULS Se,Sf,Dg */
int sh4_add_multiply(char *mnemonic, char *operands, char *multiply)
{
    char *a[3];
    char *b[3];
    int op;
    int sx;
    int sy;
    int du;
    int se;
    int sf;
    int dg;
    op = sh4_pick("PSUB PADD", mnemonic);
    if (op < 0 || sh4_split(operands, a) != 3 || sh4_split(multiply, b) != 3)
        return -1;
    sx = sh4_pick("X0 X1 A0 A1", a[0]);
    sy = sh4_pick("Y0 Y1 M0 M1", a[1]);
    du = sh4_pick("X0 Y0 A0 A1", a[2]);
    se = sh4_pick("X0 X1 Y0 A1", b[0]);
    sf = sh4_pick("Y0 Y1 X0 A1", b[1]);
    dg = sh4_pick("M0 M1 A0 A1", b[2]);
    if (sx < 0 || sy < 0 || du < 0 || se < 0 || sf < 0 || dg < 0)
        return -1;
    return ((0x60 + op * 16 + se * 4 + sf) << 8) | (sx << 6) | (sy << 4) | (dg << 2) | du;
}
/* remove blanks that do not separate words */
void sh4_squeeze(char *s)
{
    char *out = s;
    int c;
    int last = ' ';
    while (*s) {
        c = *s++;
        if (c == '\t' || c == '\r' || c == '\n')
            c = ' ';
        if (c == ' ') {
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
                s++;
            if (last == ' ' || last == ',' || last == '(' || last == '+' || !*s || *s == ',' ||
                *s == ')' || *s == '+')
                continue;
        }
        *out++ = c;
        last = c;
    }
    *out = 0;
}
/* Encode one statement (no label, no comment; the text is modified) located at address pc.
 * Writes 1 or 2 words and returns how many, or -1 on error. */
int sh4_encode(char *text, int pc, int *words)
{
    char *word[12];
    int n = 0;
    int i = 0;
    int condition = 0;
    int operation = -1;
    int moves = 0;
    int w;
    int used = 0;
    char *s = text;
    sh4_error_number = 0;
    sh4_squeeze(s);
    while (*s && n < 12) {
        word[n++] = s;
        while (*s && *s != ' ')
            s++;
        if (*s)
            *s++ = 0;
    }
    if (!n || *s)
        return -1;
    for (i = n; i < 12; i++)
        word[i] = "";
    /* single integer instruction (also the P.. ones such as PREF) */
    if (sh4_pick("DCT DCF NOPX NOPY MOVX.W MOVX.L MOVY.W MOVS.W MOVS.L", word[0]) < 0 && n <= 2) {
        /* the DSP parsers split operands in place, so integer is tried first */
        w = sh4_integer(word[0], word[1], pc);
        if (w >= 0) {
            words[0] = w;
            return 1;
        }
        if (sh4_upper(word[0][0]) != 'P')
            return -1;
    }
    i = 0;
    condition = sh4_pick("DCT DCF", word[0]) + 1;
    if (condition)
        i = 1;
    if (sh4_upper(word[i][0]) == 'P') {
        if (i + 2 < n && sh4_pick("PMULS", word[i + 2]) == 0) {
            if (condition)
                return -1;
            operation = sh4_add_multiply(word[i], word[i + 1], word[i + 3]);
            i += 4;
        } else {
            operation = sh4_operation(word[i], word[i + 1], condition);
            i += 2;
        }
        if (operation < 0 || i > n)
            return -1;
    } else if (condition)
        return -1;
    while (i < n) {
        if (sh4_pick("NOPX NOPY", word[i]) >= 0) {
            i++;
            used++;
            continue;
        }
        w = sh4_move(word[i], word[i + 1]);
        if (w < 0)
            return -1;
        /* one X and one Y transfer at most; MOVS stands alone */
        if (sh4_upper(word[i][3]) == 'S' && (n != 2 || operation >= 0))
            return -1;
        /* a combined transfer needs MOVX.W on R4/R5 and MOVY.W on R6/R7 */
        if (moves && ((moves & 0x110) || (w & 0x200) || sh4_upper(word[i][3]) != 'Y'))
            return -1;
        moves |= w & 0x7FF;
        used++;
        i += 2;
        if (operation < 0 && n == 2) {
            words[0] = w;
            return 1;
        }
    }
    if (operation >= 0) {
        words[0] = 0xF800 | moves;
        words[1] = operation;
        return 2;
    }
    if (!used)
        return -1;
    words[0] = 0xF000 | moves;
    return 1;
}
