/* SH4 instruction encoding, literal pools, delay slots, jump relaxation, calls. */
#define POOL_ENTRY_MAX 160
#define POOL_USE_MAX 400
int delay_barrier; /* nothing before this may move into a delay slot */
void put16(int at, int v)
{
    code[at] = (v >> 8) & 255;
    code[at + 1] = v & 255;
}
void put32(int at, int v)
{
    put16(at, (v >> 16) & 65535);
    put16(at + 2, v & 65535);
}
int get16(int at)
{
    return (code[at] << 8) | code[at + 1];
}
void emit16(int v)
{
    if (code_pos + 2 >= CODE_MAX)
        compile_error("code full");
    put16(code_pos, v);
    code_pos += 2;
}
void emit_rr(int base, int n, int m)
{
    emit16(base | (n << 8) | (m << 4));
}
void emit_mov(int n, int m)
{
    if (n != m)
        emit_rr(0x6003, n, m);
}
void emit_mov_imm(int n, int v)
{
    emit16(0xE000 | (n << 8) | (v & 255));
}
void emit_add_imm(int n, int v)
{
    emit16(0x7000 | (n << 8) | (v & 255));
}
void emit_push(int r)
{
    emit_rr(0x2006, 15, r);
}
void emit_pop(int r)
{
    emit_rr(0x6006, r, 15);
}
void emit_nop(void)
{
    emit16(0x0009);
}

/* pending literals of the current pool, and absolute words to patch at the end */
int pool_kind[POOL_ENTRY_MAX];
int pool_value[POOL_ENTRY_MAX];
struct Sym *pool_symbol[POOL_ENTRY_MAX];
int pool_count;
int pool_use_pos[POOL_USE_MAX];
int pool_use_entry[POOL_USE_MAX];
int pool_use_count;
int fixup_pos[FIXUP_MAX];
int fixup_kind[FIXUP_MAX];
int fixup_value[FIXUP_MAX];
struct Sym *fixup_symbol[FIXUP_MAX];
int fixup_count;
void emit_load_literal(int r, int kind, int val, struct Sym *s)
{
    int i;
    for (i = 0; i < pool_count; i++)
        if (pool_kind[i] == kind && pool_value[i] == val && pool_symbol[i] == s)
            break;
    if (i == pool_count) {
        if (pool_count >= POOL_ENTRY_MAX)
            compile_error("literal pool full");
        pool_kind[i] = kind;
        pool_value[i] = val;
        pool_symbol[i] = s;
        pool_count++;
    }
    if (pool_use_count >= POOL_USE_MAX)
        compile_error("literal pool full");
    pool_use_pos[pool_use_count] = code_pos;
    pool_use_entry[pool_use_count++] = i;
    emit16(0xD000 | (r << 8));
}
void flush_literal_pool(void)
{
    int i;
    int j;
    int at;
    int d;
    if (!pool_count)
        return;
    if (code_pos & 2)
        emit_nop();
    for (i = 0; i < pool_count; i++) {
        at = code_pos;
        put32(at, pool_value[i]);
        code_pos += 4;
        if (pool_kind[i]) {
            if (fixup_count >= FIXUP_MAX)
                compile_error("too many fixups");
            fixup_pos[fixup_count] = at;
            fixup_kind[fixup_count] = pool_kind[i];
            fixup_value[fixup_count] = pool_value[i];
            fixup_symbol[fixup_count++] = pool_symbol[i];
        }
        for (j = 0; j < pool_use_count; j++)
            if (pool_use_entry[j] == i) {
                d = (at - ((pool_use_pos[j] & ~3) + 4)) >> 2;
                if (d < 0 || d > 255)
                    compile_error("literal out of range");
                put16(pool_use_pos[j], get16(pool_use_pos[j]) | d);
            }
    }
    pool_count = 0;
    pool_use_count = 0;
    delay_barrier = code_pos;
}
/* constant into r, using only r */
void emit_load_const(int r, int v)
{
    if (v >= -128 && v <= 127)
        emit_mov_imm(r, v);
    else if (v > 127 && v <= 254) {          /* two 2-byte instructions beat a 6-byte literal load */
        emit_mov_imm(r, 127);
        emit_add_imm(r, v - 127);
    } else if (v < -128 && v >= -256) {
        emit_mov_imm(r, -128);
        emit_add_imm(r, v + 128);
    } else if (!(v & 255) && v >= -32768 && v <= 32767) {
        emit_mov_imm(r, v >> 8);
        emit16(0x4018 | (r << 8));
    } else if (!(v & 65535) && v >= -8388608 && v <= 8323072) {
        emit_mov_imm(r, v >> 16);
        emit16(0x4028 | (r << 8));
    } else
        emit_load_literal(r, 0, v, 0);
}
/* remove and return the previous instruction if it may sit in a delay slot, else nop */
int take_delay_slot(void)
{
    int op;
    int h;
    if (code_pos - 2 < delay_barrier)
        return 0x0009;
    op = get16(code_pos - 2);
    h = op >> 12;
    if (h == 1 || h == 2 || h == 3 || h == 5 || h == 6 || h == 7 || h == 14 ||
        (h == 4 && op != 0x4F26 && op != 0x4F22)) {
        code_pos -= 2;
        return op;
    }
    return 0x0009;
}

/* jumps: kind 0 = always, 1 = if T, 2 = if !T. Size grows until it fits. */
int label_pos[JUMP_MAX];
int label_count;
int jump_size[JUMP_MAX];
int jump_pos[JUMP_MAX];
int jump_label[JUMP_MAX];
int jump_kind[JUMP_MAX];
int jump_count;
int new_label(void)
{
    if (label_count >= JUMP_MAX)
        compile_error("function too big");
    return label_count++;
}
void emit_jump(int kind, int l)
{
    int j = jump_count++;
    int i;
    int delayed;
    if (j >= JUMP_MAX)
        compile_error("function too big");
    jump_label[j] = l;
    jump_kind[j] = kind;
    if (!jump_size[j]) {
        if (kind) {
            jump_pos[j] = code_pos;
            emit16(0);
        } else {
            delayed = take_delay_slot();
            jump_pos[j] = code_pos;
            emit16(0);
            emit16(delayed);
        }
    } else {
        jump_pos[j] = code_pos;
        if (kind)
            emit16(0);
        if (jump_size[j] == 1) {
            emit16(0);
            emit_nop();
        } else {
            for (i = 0; i < 5; i++)
                emit16(0);
            emit16(0x0123);
            emit_nop();
        }
    }
    delay_barrier = code_pos;
}
void put_const24(int at, int r, int v)
{
    int b0 = v & 255;
    int b1;
    int b2;
    if (b0 > 127)
        b0 -= 256;
    v = (v - b0) >> 8;
    b1 = v & 255;
    if (b1 > 127)
        b1 -= 256;
    v = (v - b1) >> 8;
    b2 = v & 255;
    put16(at, 0xE000 | (r << 8) | b2);
    put16(at + 2, 0x4018 | (r << 8));
    put16(at + 4, 0x7000 | (r << 8) | (b1 & 255));
    put16(at + 6, 0x4018 | (r << 8));
    put16(at + 8, 0x7000 | (r << 8) | (b0 & 255));
}
int relax_jumps(void)
{
    int j;
    int d;
    int at;
    int k;
    int changed = 0;
    for (j = 0; j < jump_count; j++) {
        at = jump_pos[j];
        k = jump_kind[j];
        if (!jump_size[j]) {
            d = (label_pos[jump_label[j]] - at - 4) >> 1;
            if (k) {
                if (d < -128 || d > 127) {
                    jump_size[j] = 1;
                    changed = 1;
                } else
                    put16(at, (k == 1 ? 0x8900 : 0x8B00) | (d & 255));
            } else {
                if (d < -2048 || d > 2047) {
                    jump_size[j] = 2;
                    changed = 1;
                } else
                    put16(at, 0xA000 | (d & 4095));
            }
        } else if (jump_size[j] == 1) {
            if (k) {
                put16(at, (k == 1 ? 0x8B00 : 0x8900) | 1);
                at += 2;
            }
            d = (label_pos[jump_label[j]] - at - 4) >> 1;
            if (d < -2048 || d > 2047) {
                jump_size[j] = 2;
                changed = 1;
            } else
                put16(at, 0xA000 | (d & 4095));
        } else {
            if (k) {
                put16(at, (k == 1 ? 0x8B00 : 0x8900) | 6);
                at += 2;
            }
            put_const24(at, 1, label_pos[jump_label[j]] - (at + 14));
        }
    }
    return changed;
}

/* calls: bsr to a function already emitted and in range, otherwise literal + jsr
 * (the linker fills the literal in, so the callee may live in another object) */
struct Sym *signed_div;
struct Sym *unsigned_div;
void emit_call(struct Sym *s)
{
    int delayed = 0x0009;
    int op;
    int d;
    s->uses = 1;
    d = (s->offset - (code_pos + 4)) >> 1;
    if (s->defined == 1 && d >= -2040 && d <= 2047) {
        delayed = take_delay_slot();
        d = (s->offset - (code_pos + 4)) >> 1;
        emit16(0xB000 | (d & 4095));
    } else {
        if (code_pos - 2 >= delay_barrier) {
            op = get16(code_pos - 2);
            if (((op >> 12) == 6 || (op >> 12) == 14) && ((op >> 8) & 15) >= 4 &&
                ((op >> 8) & 15) <= 7 && (op & 0xF00F) != 0x6006) {
                delayed = op;
                code_pos -= 2;
            }
        }
        emit_load_literal(1, REL_SYMBOL, 0, s);
        emit16(0x410B);
    }
    emit16(delayed);
    delay_barrier = code_pos;
}
