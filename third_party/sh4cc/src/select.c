/* Turns IR into SH4 instructions, one function at a time. */
void emit_spill_load(int r, int off)
{
    if (off < 64)
        emit16(0x50F0 | (r << 8) | (off >> 2));
    else {
        emit_load_const(r, off);
        emit_rr(0x300C, r, 15);
        emit_rr(0x6002, r, r);
    }
}
void emit_spill_store(int s, int off)
{
    if (off < 64)
        emit16(0x1F00 | (s << 4) | (off >> 2));
    else {
        emit_load_const(1, off);
        emit_rr(0x300C, 1, 15);
        emit_rr(0x2002, 1, s);
    }
}
int source_reg(int v, int scratch)
{
    if (reg_of[v])
        return reg_of[v];
    emit_spill_load(scratch, spill_slot[v]);
    return scratch;
}
/* a value used once, right after the call that made it in r0 (the `mov r0,rN` just emitted): use r0 itself.
 * Only for users that do not touch r0 between reading the operand and the end of their instruction. */
int src_fresh(int v)
{
    int k = reg_of[v];
    if (k && use_count[v] == 1 && !is_variable[v] && delay_barrier <= code_pos - 2 && get16(code_pos - 2) == (0x6003 | (k << 8))) {
        code_pos -= 2;
        return 0;
    }
    return source_reg(v, 0);
}
int dest_reg(int v)
{
    return reg_of[v];
} /* 0 means r0, then stored by done() */
void store_dest(int v)
{
    if (!reg_of[v])
        emit_spill_store(0, spill_slot[v]);
}
/* sets T; returns the value of T that means the condition holds */
int emit_compare(struct Ins *x)
{
    int a = src_fresh(x->src1);
    int c = x->aux;
    int b;
    int v = x->imm;
    if (x->src2 < 0) {
        if (!v) {
            if (c == CEQ || c == CNE) {
                emit_rr(0x2008, a, a);
                return c == CEQ;
            }
            if (c == CGT || c == CLE) {
                emit16(0x4015 | (a << 8));
                return c == CGT;
            }
            if (c == CGE || c == CLT) {
                emit16(0x4011 | (a << 8));
                return c == CGE;
            }
        }
        if ((c == CEQ || c == CNE) && v >= -128 && v <= 127) {
            emit_mov(0, a);
            emit16(0x8800 | (v & 255));
            return c == CEQ;
        }
        emit_load_const(1, v);
        b = 1;
    } else
        b = source_reg(x->src2, 1);
    if (c == CEQ || c == CNE) {
        emit_rr(0x3000, a, b);
        return c == CEQ;
    }
    if (c == CGE || c == CLT) {
        emit_rr(0x3003, a, b);
        return c == CGE;
    }
    if (c == CGT || c == CLE) {
        emit_rr(0x3007, a, b);
        return c == CGT;
    }
    if (c == CHS || c == CLO) {
        emit_rr(0x3002, a, b);
        return c == CHS;
    }
    emit_rr(0x3006, a, b);
    return c == CHI;
}
void emit_shift(int r, int n, int kind)
{
    int base = kind ? 0x4001 : 0x4000;
    if (kind == 2) {
        if (n == 1)
            emit16(0x4021 | (r << 8));
        else {
            emit_mov_imm(1, -n);
            emit_rr(0x400C, r, 1);
        }
        return;
    }
    if (n == 1)
        emit16(base | (r << 8));
    else if (n == 2 || n == 8 || n == 16)
        emit16(base | (r << 8) | (n == 2 ? 0x08 : n == 8 ? 0x18 : 0x28));
    else if (n == 3 || n == 4) {
        emit_shift(r, 2, kind);
        emit_shift(r, n - 2, kind);
    } else {
        emit_mov_imm(1, kind ? -n : n);
        emit_rr(0x400D, r, 1);
    }
}
int alu_opcode(int op)
{
    if (op == IADD)
        return 0x300C;
    if (op == ISUB)
        return 0x3008;
    if (op == IAND)
        return 0x2009;
    if (op == IOR)
        return 0x200B;
    if (op == IXOR)
        return 0x200A;
    if (op == ISAR)
        return 0x400C;
    return 0x400D;
}
int table_pos[TABLE_FIX_MAX];
int table_label[TABLE_FIX_MAX];
int table_count;
void emit_switch(struct Ins *x)
{
    int a;
    int i;
    int at;
    int skip;
    /* nothing pending may be separated from its pool by the table */
    if (pool_use_count) {
        skip = new_label();
        emit_jump(0, skip);
        flush_literal_pool();
        label_pos[skip] = code_pos;
        delay_barrier = code_pos;
    }
    a = source_reg(x->src1, 1);
    emit_mov(1, a);
    if (x->imm) {
        if (x->imm >= -127 && x->imm <= 128)
            emit_add_imm(1, -x->imm);
        else {
            put_const24(code_pos, 0, x->imm);
            code_pos += 10;
            emit_rr(0x3008, 1, 0);
        }
    }
    if (x->aux - 1 <= 127)
        emit_mov_imm(0, x->aux - 1);
    else {
        put_const24(code_pos, 0, x->aux - 1);
        code_pos += 10;
    }
    emit_rr(0x3006, 1, 0); /* cmp/hi r0,r1 */
    emit_jump(1, x->label);
    emit16(0x4108); /* shll2 r1 */
    at = code_pos;
    emit16(0xC700); /* mova table,r0 */
    emit16(0x011E); /* mov.l @(r0,r1),r1 */
    emit16(0x412B);
    emit_nop(); /* jmp @r1 */
    while (code_pos & 3)
        emit_nop();
    put16(at, 0xC700 | ((code_pos - ((at & ~3) + 4)) >> 2));
    for (i = 0; i < x->aux; i++) {
        if (table_count >= TABLE_FIX_MAX)
            compile_error("switch tables too large");
        table_pos[table_count] = code_pos;
        table_label[table_count++] = switch_labels[x->depth + i];
        put32(code_pos, 0);
        code_pos += 4;
    }
    delay_barrier = code_pos;
}
void select_instruction(struct Ins *x, int leaf, int argoff, int return_label, int last)
{
    int d;
    int a;
    int b;
    int i;
    int t;
    int v;
    int k;
    int delayed;
    int break_ret = 0;
    switch (x->op) {
        case IIMM:
            d = dest_reg(x->dest);
            emit_load_const(d, x->imm);
            store_dest(x->dest);
            break;
        case IADDRL:
            d = dest_reg(x->dest);
            emit_mov(d, 15);
            if (x->imm) {
                if (x->imm < 128)
                    emit_add_imm(d, x->imm);
                else {
                    emit_load_const(1, x->imm);
                    emit_rr(0x300C, d, 1);
                }
            }
            store_dest(x->dest);
            break;
        case IADDRG:
            d = dest_reg(x->dest);
            emit_load_literal(d, x->aux, x->imm, x->sym);
            store_dest(x->dest);
            break;
        case ISWITCH:
            emit_switch(x);
            break;
        case IMOV:
            if (reg_of[x->dest]) {
                if (reg_of[x->src1])
                    emit_mov(reg_of[x->dest], reg_of[x->src1]);
                else
                    emit_spill_load(reg_of[x->dest], spill_slot[x->src1]);
            } else {
                a = source_reg(x->src1, 0);
                emit_spill_store(a, spill_slot[x->dest]);
            }
            break;
        case IMUL:
            a = source_reg(x->src1, 0);
            b = source_reg(x->src2, 1);
            emit_rr(0x0007, a, b);
            d = dest_reg(x->dest);
            emit16(0x001A | (d << 8));
            store_dest(x->dest);
            break;
        case IADD:
        case ISUB:
        case IAND:
        case IOR:
        case IXOR:
        case ISHL:
        case ISHR:
        case ISAR:
            d = dest_reg(x->dest);
            a = source_reg(x->src1, 0);
            b = source_reg(x->src2, 1);
            if (d == b && d != a) {
                if (x->op == IADD || x->op == IAND || x->op == IOR || x->op == IXOR)
                    emit_rr(alu_opcode(x->op), d, a);
                else {
                    emit_mov(1, b);
                    emit_mov(d, a);
                    emit_rr(alu_opcode(x->op), d, 1);
                }
            } else {
                emit_mov(d, a);
                emit_rr(alu_opcode(x->op), d, b);
            }
            store_dest(x->dest);
            break;
        case IADDI:
            d = dest_reg(x->dest);
            a = source_reg(x->src1, 0);
            emit_mov(d, a);
            emit_add_imm(d, x->imm);
            store_dest(x->dest);
            break;
        case ISHI:
            d = dest_reg(x->dest);
            a = source_reg(x->src1, 0);
            emit_mov(d, a);
            emit_shift(d, x->imm, x->aux);
            store_dest(x->dest);
            break;
        case INEG:
        case INOT:
            d = dest_reg(x->dest);
            a = source_reg(x->src1, 0);
            emit_rr(x->op == INEG ? 0x600B : 0x6007, d, a);
            store_dest(x->dest);
            break;
        case IEXT:
            d = dest_reg(x->dest);
            a = source_reg(x->src1, 0);
            emit_rr((x->aux ? 0x600C : 0x600E) + (x->imm == 2), d, a);
            store_dest(x->dest);
            break;
        case ILOAD:
            /* frame offsets grow after the displacement check (outgoing arguments): handle any size
             */
            if (x->src1 < 0 && x->imm >= 64) {
                d = dest_reg(x->dest);
                emit_spill_load(d, x->imm);
                store_dest(x->dest);
                break;
            }
            d = dest_reg(x->dest);
            a = x->src1 < 0 ? 15 : src_fresh(x->src1);
            if (x->aux == 4)
                emit16(0x5000 | (d << 8) | (a << 4) | (x->imm >> 2));
            else {
                emit_rr(x->aux == 1 ? 0x6000 : 0x6001, d, a);
                if (x->label)
                    emit_rr(x->aux == 1 ? 0x600C : 0x600D, d, d);
            }
            store_dest(x->dest);
            break;
        case ISTORE:
            if (x->src1 < 0 && x->imm >= 64) {
                b = source_reg(x->src2, 0);
                emit_spill_store(b, x->imm);
                break;
            }
            a = x->src1 < 0 ? 15 : src_fresh(x->src1);
            b = source_reg(x->src2, 1);
            if (x->aux == 4)
                emit16(0x1000 | (a << 8) | (b << 4) | (x->imm >> 2));
            else
                emit_rr(x->aux == 1 ? 0x2000 : 0x2001, a, b);
            break;
        case IDIV:
            if (reg_of[x->src1])
                emit_mov(4, reg_of[x->src1]);
            else
                emit_spill_load(4, spill_slot[x->src1]);
            if (reg_of[x->src2])
                emit_mov(5, reg_of[x->src2]);
            else
                emit_spill_load(5, spill_slot[x->src2]);
            emit_call((x->aux & 1) ? unsigned_div : signed_div);
            t = (x->aux & 2) ? 2 : 0;
            if (reg_of[x->dest])
                emit_mov(reg_of[x->dest], t);
            else
                emit_spill_store(t, spill_slot[x->dest]);
            break;
        case ISET:
            t = emit_compare(x);
            d = dest_reg(x->dest);
            if (t)
                emit16(0x0029 | (d << 8));
            else {
                emit16(0x0029);
                emit16(0xCA01);
                emit_mov(d, 0);
            }
            store_dest(x->dest);
            break;
        case IBR:
            t = emit_compare(x);
            emit_jump(t ? 1 : 2, x->label);
            break;
        case IJMP:
            emit_jump(0, x->label);
            break;
        case ILABEL:
            label_pos[x->label] = code_pos;
            delay_barrier = code_pos;
            break;
        case ICALL:
            for (i = 4; i < x->aux; i++) {
                v = call_args[x->imm + i];
                a = source_reg(v, 0);
                k = 4 * (i - 4);
                emit16(0x1F00 | (a << 4) | (k >> 2));
            }
            for (i = 0; i < x->aux && i < 4; i++) {
                v = call_args[x->imm + i];
                if (reg_of[v])
                    emit_mov(4 + i, reg_of[v]);
                else
                    emit_spill_load(4 + i, spill_slot[v]);
            }
            if (x->src1 < 0)
                emit_call(x->sym);
            else {
                a = source_reg(x->src1, 1);
                delayed = 0x0009;
                if (delay_barrier <= code_pos - 2) {
                    t = get16(code_pos - 2);
                    if (((t >> 12) == 6 || (t >> 12) == 14) && ((t >> 8) & 15) >= 4 &&
                        ((t >> 8) & 15) <= 7 && (t & 0xF00F) != 0x6006 && a != 1) {
                        delayed = t;
                        code_pos -= 2;
                    }
                }
                emit16(0x400B | (a << 8));
                emit16(delayed);
                delay_barrier = code_pos;
            }
            if (x->dest >= 0) {
                if (reg_of[x->dest])
                    emit_mov(reg_of[x->dest], 0);
                else
                    emit_spill_store(0, spill_slot[x->dest]);
            }
            break;
        case IPARAM:
            if (x->imm < 4) {
                if (reg_of[x->dest])
                    emit_mov(reg_of[x->dest], 4 + x->imm);
                else
                    emit_spill_store(4 + x->imm, spill_slot[x->dest]);
            } else {
                d = dest_reg(x->dest);
                emit_spill_load(d, argoff + 4 * (x->imm - 4));
                store_dest(x->dest);
            }
            break;
        case IRET:
            if (x->src1 >= 0) {
                if (reg_of[x->src1] && use_count[x->src1] == 1 && !is_variable[x->src1] && delay_barrier <= code_pos - 2) {
                    /* the value was just computed into a register of its own: compute it in r0 instead */
                    t = get16(code_pos - 2);
                    k = reg_of[x->src1];
                    if (t == (0x6003 | (k << 8))) {            /* mov r0,rN */
                        code_pos -= 2;
                        break_ret = 1;
                    } else if (((t >> 8) & 15) == k && ((t >> 12) == 14 || (t >> 12) == 13 || (t >> 12) == 9 ||
                                                        ((t >> 12) == 6 && (t & 15) != 6 && (t & 15) != 4))) {
                        code_pos -= 2;
                        emit16(t & 0xF0FF);
                        break_ret = 1;
                    }
                }
                if (break_ret)
                    ;
                else if (reg_of[x->src1])
                    emit_mov(0, reg_of[x->src1]);
                else
                    emit_spill_load(0, spill_slot[x->src1]);
            }
            if (!last)
                emit_jump(0, return_label);
            break;
    }
}
void emit_adjust_sp(int n)
{
    if (!n)
        return;
    if (n >= -128 && n <= 127)
        emit_add_imm(15, n);
    else if (n >= -256 && n <= 254) {
        emit_add_imm(15, n < 0 ? -128 : 127);
        emit_add_imm(15, n < 0 ? n + 128 : n - 127);
    } else {
        emit_load_const(1, n);
        emit_rr(0x300C, 15, 1);
    }
}
/* branch over jump -> inverted branch; jump to the next instruction -> nothing */
void simplify_branches(int return_label)
{
    int appended = 0;
    int i;
    int j;
    int k;
    int n;
    /* code after a jump, return or switch that no label reaches */
    for (i = 0; i < ir_count; i++)
        if (ir[i].op == IJMP || ir[i].op == IRET || ir[i].op == ISWITCH)
            for (j = i + 1; j < ir_count && ir[j].op != ILABEL; j++) {
                ir[j].op = INOP;
                ir[j].dest = ir[j].src1 = ir[j].src2 = -1;
            }
    for (i = 0; i < ir_count; i++) {
        if (ir[i].op == IBR) {
            for (j = i + 1; j < ir_count && ir[j].op == INOP; j++)
                ;
            /* branch over a bare return -> inverted branch to the epilogue */
            if (j < ir_count && ir[j].op == IRET && ir[j].src1 < 0 && ir_count < MAXIR - 1)
                for (k = j + 1; k < ir_count && (ir[k].op == INOP || ir[k].op == ILABEL); k++)
                    if (ir[k].op == ILABEL && ir[k].label == ir[i].label) {
                        if (!appended) {
                            ir_label(return_label);
                            appended = 1;
                        }
                        ir[i].aux ^= 1;
                        ir[i].label = return_label;
                        ir[j].op = INOP;
                        break;
                    }
            if (j < ir_count && ir[j].op == IJMP) {
                for (k = j + 1; k < ir_count && (ir[k].op == INOP || ir[k].op == ILABEL); k++)
                    if (ir[k].op == ILABEL && ir[k].label == ir[i].label) {
                        ir[i].aux ^= 1;
                        ir[i].label = ir[j].label;
                        ir[j].op = INOP;
                        break;
                    }
            }
        }
        if (ir[i].op == IJMP)
            for (j = i + 1; j < ir_count && (ir[j].op == INOP || ir[j].op == ILABEL); j++)
                if (ir[j].op == ILABEL && ir[j].label == ir[i].label) {
                    ir[i].op = INOP;
                    break;
                }
    }
}
/* ----- __asm__ functions: assembled with the same encoder as asmsh_lite ----- */
#define ASM_LABEL_MAX 64
char *asm_label_name[ASM_LABEL_MAX];
int asm_label_pos[ASM_LABEL_MAX];
int asm_label_count;
int asm_pass;
int sh4_label(char *name)
{
    int i;
    int value;
    for (i = 0; i < asm_label_count; i++)
        if (string_equal(asm_label_name[i], name))
            return asm_label_pos[i];
    if (asm_pass == 1 && !sh4_number(name, &value))
        return code_pos + 4;
    return -1;
}
void asm_error(char *text)
{
    error_detail(current_function->name);
    error_detail(": ");
    error_detail(text);
    error_detail(": ");
    compile_error("bad assembly");
}
/* .data.l _name: the address of a C object or function */
void asm_symbol_address(char *name, char *source)
{
    struct Sym *s = find_in_list(globals, name);
    if (code_pos & 3)
        asm_error(source);
    if (!s) {
        s = add_global(name, SGLOBAL, type_int);
        s->value = 1;
    }
    s->uses = 1;
    if (asm_pass == 2) {
        if (fixup_count >= FIXUP_MAX)
            compile_error("too many relocations");
        fixup_pos[fixup_count] = code_pos;
        fixup_kind[fixup_count] = REL_SYMBOL;
        fixup_value[fixup_count] = 0;
        fixup_symbol[fixup_count++] = s;
    }
    emit16(0);
    emit16(0);
}
void gen_asm_line(char *source)
{
    char text[128];
    char *s = text;
    char *p;
    int words[2];
    int n;
    int i;
    int value;
    int size;
    for (i = 0; source[i] && source[i] != ';' && source[i] != '!' && i < 127; i++)
        text[i] = source[i];
    text[i] = 0;
    sh4_squeeze(s);
    for (p = s; *p && *p != ':' && *p != ' '; p++)
        ;
    if (*p == ':') {
        *p = 0;
        if (asm_pass == 1) {
            if (asm_label_count >= ASM_LABEL_MAX)
                asm_error("too many labels");
            asm_label_name[asm_label_count] = intern_string(s, p - s);
            asm_label_pos[asm_label_count++] = code_pos;
        }
        s = p + 1;
        if (*s == ' ')
            s++;
    }
    if (!*s)
        return;
    if (*s == '.') {
        for (p = s; *p && *p != ' '; p++)
            *p = sh4_upper(*p);
        if (*p)
            *p++ = 0;
        size = string_equal(s, ".DATA.L") ? 4 : string_equal(s, ".DATA.W") ? 2 : 0;
        if (size == 4 && p[0] == '_') {
            asm_symbol_address(p + 1, source);
            return;
        }
        if (!sh4_number(p, &value))
            asm_error(source);
        if (size == 4) {
            emit16((value >> 16) & 65535);
            emit16(value & 65535);
        } else if (size == 2)
            emit16(value & 65535);
        else if (string_equal(s, ".ALIGN") && value >= 2) {
            while (code_pos & (value - 1))
                emit_nop();
        } else
            asm_error(source);
        return;
    }
    n = sh4_encode(s, code_pos, words);
    if (n < 0)
        asm_error(source);
    for (i = 0; i < n; i++)
        emit16(words[i]);
}
void gen_asm_function(struct Sym *f)
{
    int i;
    int start;
    current_function = f;
    while (code_pos & 3)
        emit_nop();
    f->offset = code_pos;
    start = code_pos;
    asm_label_count = 0;
    for (asm_pass = 1; asm_pass <= 2; asm_pass++) {
        code_pos = start;
        for (i = f->body->value; asm_lines[i]; i++)
            gen_asm_line(asm_lines[i]);
    }
    delay_barrier = code_pos;
}
void gen_function(struct Sym *f)
{
    struct Sym *v;
    int i;
    int k;
    int np;
    int leaf;
    int frame;
    int out;
    int start;
    int fs;
    int saved;
    int saved_mask;
    int return_label;
    int firstlab;
    int last;
    int pv[16];
    struct Ins *x;
    if (f->body->op == SASM) {
        gen_asm_function(f);
        return;
    }
    current_function = f;
    f->offset = code_pos;
    ir_count = 0;
    vreg_count = 0;
    call_arg_count = 0;
    label_count = 0;
    loop_depth = 0;
    switch_label_count = 0;
    pool_count = 0;
    pool_use_count = 0;
    delay_barrier = code_pos;
    /* locals: virtual registers when possible, otherwise stack slots */
    frame = 0;
    for (k = 0; k < 2; k++)
        for (v = k ? f->locals : f->params; v; v = v->next_local) {
            if (v->byref) {                         /* struct by value: the caller's copy, addressed through this register */
                v->vreg = new_vreg() + 1;
                is_variable[v->vreg - 1] = 1;
            } else if (!v->address_taken && !is_aggregate(v->type)) {
                v->vreg = new_vreg() + 1;
                is_variable[v->vreg - 1] = 1;
            } else {
                v->vreg = 0;
                v->offset = frame;
                frame += align_up(v->type->size, 4);
            }
        }
    return_label = new_label();
    np = 0;
    for (v = f->params; v; v = v->next_local) {
        if (np >= 16)
            compile_error("too many parameters");
        pv[np] = v->vreg ? v->vreg - 1 : new_vreg();
        x = ir_add(IPARAM, pv[np], -1, -1);
        x->imm = np++;
    }
    i = 0;
    for (v = f->params; v; v = v->next_local) {
        if (!v->vreg)
            gen_store(v->type, -1, v->offset, pv[i]);
        else if (v->byref)
            ;
        else if (v->type->kind == TCHAR || v->type->kind == TSHORT)
            assign_to(pv[i], ir_extend(v->type, pv[i]));
        i++;
    }
    gen_stmt(f->body);
    simplify_branches(return_label);
    leaf = 1;
    out = 0;
    for (i = 0; i < ir_count; i++) {
        if (ir[i].op == ICALL) {
            leaf = 0;
            if (ir[i].aux - 4 > out)
                out = ir[i].aux - 4;
        }
        if (ir[i].op == IDIV)
            leaf = 0;
    }
    out *= 4;
    /* outgoing stack arguments live at the bottom of the frame */
    for (v = f->params; v; v = v->next_local)
        if (!v->vreg)
            v->offset += out;
    for (v = f->locals; v; v = v->next_local)
        if (!v->vreg)
            v->offset += out;
    for (i = 0; i < ir_count; i++) {
        x = &ir[i];
        if (x->op == IADDRL || ((x->op == ILOAD || x->op == ISTORE) && x->src1 < 0))
            x->imm += out;
    }
    compute_liveness();
    build_interference();
    frame = assign_registers(leaf, frame + out);
    saved_mask = 0;
    for (i = 0; i < vreg_count; i++)
        if (reg_of[i] >= 8)
            saved_mask |= 1 << reg_of[i];
    saved = 0;
    for (i = 8; i <= 14; i++)
        if ((saved_mask >> i) & 1)
            saved++;
    if (!leaf)
        saved++;
    last = ir_count - 1;
    while (last >= 0 && (ir[last].op == INOP || ir[last].op == ILABEL))
        last--;
    start = code_pos;
    fs = fixup_count;
    firstlab = label_count;
    for (i = 0; i < JUMP_MAX; i++)
        jump_size[i] = 0;
    do {
        code_pos = start;
        fixup_count = fs;
        label_count = firstlab;
        jump_count = 0;
        pool_count = 0;
        pool_use_count = 0;
        delay_barrier = code_pos;
        table_count = 0;
        for (i = 8; i <= 14; i++)
            if ((saved_mask >> i) & 1)
                emit_push(i);
        if (!leaf)
            emit16(0x4F22);
        emit_adjust_sp(-frame);
        for (i = 0; i < ir_count; i++) {
            if (pool_use_count && code_pos - pool_use_pos[0] > 700) {
                k = new_label();
                emit_jump(0, k);
                flush_literal_pool();
                label_pos[k] = code_pos;
            }
            select_instruction(&ir[i], leaf, frame + 4 * saved, return_label, i == last);
        }
        label_pos[return_label] = code_pos;
        for (i = 0; i < jump_count; i++)
            if (jump_label[i] == return_label)
                delay_barrier = code_pos;
        emit_adjust_sp(frame);
        if (!leaf)
            emit16(0x4F26);
        for (i = 14; i >= 8; i--)
            if ((saved_mask >> i) & 1)
                emit_pop(i);
        k = take_delay_slot();
        emit16(0x000B);
        emit16(k);
        delay_barrier = code_pos;
        flush_literal_pool();
    } while (relax_jumps());
    for (i = 0; i < table_count; i++) {
        put32(table_pos[i], label_pos[table_label[i]]);
        if (fixup_count >= FIXUP_MAX)
            compile_error("too many relocations");
        fixup_pos[fixup_count] = table_pos[i];
        fixup_kind[fixup_count] = REL_TEXT;
        fixup_value[fixup_count] = label_pos[table_label[i]];
        fixup_symbol[fixup_count++] = 0;
    }
}
void emit_divide_helper(int u)
{
    /* r4 / r5 -> r0 = quotient, r2 = remainder; clobbers r1, r4-r7 */
    int i;
    if (!u) {
        emit_mov(6, 4);
        emit_rr(0x200A, 6, 5); /* r6 sign of q */
        emit_mov(7, 4);        /* r7 sign of r */
        emit16(0x4415);
        emit16(0x8900);
        emit16(0x644B); /* cmp/pl r4; bt +0; neg r4 */
        emit16(0x4515);
        emit16(0x8900);
        emit16(0x655B);
    }
    emit_mov(0, 4);
    emit_mov_imm(1, 0);
    emit16(0x0019); /* div0u */
    for (i = 0; i < 32; i++) {
        emit16(0x4024);
        emit_rr(0x3004, 1, 5);
    }
    emit16(0x4024);
    emit_rr(0x0007, 0, 5);
    emit16(0x021A);
    emit_mov(1, 4);
    emit_rr(0x3008, 1, 2);
    emit_mov(2, 1);
    if (!u) {
        emit16(0x4611);
        emit16(0x8900);
        emit16(0x600B); /* cmp/pz r6; bt; neg r0 */
        emit16(0x4711);
        emit16(0x8900);
        emit16(0x622B);
    }
    emit16(0x000B);
    emit_nop();
}
