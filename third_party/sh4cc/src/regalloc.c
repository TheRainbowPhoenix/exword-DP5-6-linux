/* Liveness, dead code removal and priority-based graph colouring. */
int block_start[MAXB];
int block_count;
int label_block[JUMP_MAX];
int set_words;
unsigned live_in[SETS];
unsigned live_out[SETS];
unsigned block_use[SETS];
unsigned block_def[SETS];
unsigned interference[MATRIX];
unsigned live_set[MAXW];
int bit_test(unsigned *s, int v)
{
    return (s[v >> 5] >> (v & 31)) & 1;
}
void bit_set(unsigned *s, int v)
{
    s[v >> 5] |= 1 << (v & 31);
}
void bit_clear(unsigned *s, int v)
{
    s[v >> 5] &= ~(1 << (v & 31));
}
int operand_count(struct Ins *i)
{
    if (i->op == ICALL)
        return i->aux + 1;
    return 2;
}
int operand(struct Ins *i, int k)
{
    if (i->op == ICALL) {
        if (k == i->aux)
            return i->src1;
        return call_args[i->imm + k];
    }
    return k ? i->src2 : i->src1;
}
int is_pure(int op)
{
    return (op >= IIMM && op <= IEXT) || op == IDIV || op == ISET || op == IPARAM;
}
int loop_weight_depth(struct Ins *x)
{
    if (x->op == ISWITCH)
        return 0;
    return x->depth > 4 ? 4 : x->depth;
}
void compute_liveness(void)
{
    int i;
    int b;
    int k;
    int v;
    int w;
    int changed;
    int end;
    int s1;
    int s2;
    unsigned o;
    unsigned n;
    struct Ins *x;
    block_count = 0;
    for (i = 0; i < ir_count; i++) {
        x = &ir[i];
        if (!i || x->op == ILABEL || ir[i - 1].op == IBR || ir[i - 1].op == IJMP ||
            ir[i - 1].op == IRET || ir[i - 1].op == ISWITCH) {
            if (block_count >= MAXB - 1)
                compile_error("function too big (blocks)");
            block_start[block_count++] = i;
        }
        if (x->op == ILABEL)
            label_block[x->label] = block_count - 1;
    }
    block_start[block_count] = ir_count;
    set_words = (vreg_count + 31) >> 5;
    if (block_count * set_words >= SETS)
        compile_error("function too big (liveness)");
    for (i = 0; i < block_count * set_words; i++) {
        live_in[i] = 0;
        live_out[i] = 0;
        block_use[i] = 0;
        block_def[i] = 0;
    }
    for (b = 0; b < block_count; b++)
        for (i = block_start[b]; i < block_start[b + 1]; i++) {
            x = &ir[i];
            for (k = 0; k < operand_count(x); k++) {
                v = operand(x, k);
                if (v >= 0 && !bit_test(block_def + b * set_words, v))
                    bit_set(block_use + b * set_words, v);
            }
            if (x->dest >= 0)
                bit_set(block_def + b * set_words, x->dest);
        }
    do {
        changed = 0;
        for (b = block_count - 1; b >= 0; b--) {
            end = block_start[b + 1] - 1;
            x = &ir[end];
            s1 = -1;
            s2 = -1;
            if (x->op == IJMP)
                s1 = label_block[x->label];
            else if (x->op != IRET && x->op != ISWITCH) {
                if (b + 1 < block_count)
                    s1 = b + 1;
                if (x->op == IBR)
                    s2 = label_block[x->label];
            }
            for (w = 0; w < set_words; w++) {
                o = 0;
                if (s1 >= 0)
                    o |= live_in[s1 * set_words + w];
                if (s2 >= 0)
                    o |= live_in[s2 * set_words + w];
                if (x->op == ISWITCH) {
                    o = live_in[label_block[x->label] * set_words + w];
                    for (k = 0; k < x->aux; k++)
                        o |= live_in[label_block[switch_labels[x->depth + k]] * set_words + w];
                }
                live_out[b * set_words + w] = o;
                n = block_use[b * set_words + w] | (o & ~block_def[b * set_words + w]);
                if (n != live_in[b * set_words + w]) {
                    live_in[b * set_words + w] = n;
                    changed = 1;
                }
            }
        }
    } while (changed);
}
void build_interference(void)
{
    int i;
    int b;
    int k;
    int v;
    int w;
    int j;
    int d;
    unsigned bits;
    struct Ins *x;
    if (vreg_count * set_words >= MATRIX)
        compile_error("function too big (interference)");
    for (i = 0; i < vreg_count * set_words; i++)
        interference[i] = 0;
    for (v = 0; v < vreg_count; v++) {
        reg_of[v] = 0;
        spill_weight[v] = 0;
        crosses_call[v] = 0;
        move_hint[v] = -1;
        arg_hint[v] = -1;
        use_count[v] = 0;
        spill_slot[v] = -1;
    }
    /* a value passed only as argument k of calls can be built in r4+k: no move at the call */
    for (i = 0; i < ir_count; i++) {
        x = &ir[i];
        if (x->op == IPARAM && x->dest >= 0)
            arg_hint[x->dest] = -2;
        if (x->op == IDIV) {
            if (x->src1 >= 0)
                arg_hint[x->src1] = -2;
            if (x->src2 >= 0)
                arg_hint[x->src2] = -2;
        }
        if (x->op == ICALL) {
            if (x->src1 >= 0)
                arg_hint[x->src1] = -2;
            for (k = 0; k < x->aux; k++) {
                v = call_args[x->imm + k];
                if (v < 0)
                    continue;
                if (k >= 4 || (arg_hint[v] != -1 && arg_hint[v] != k))
                    arg_hint[v] = -2;
                else
                    arg_hint[v] = k;
            }
        }
    }
    for (b = 0; b < block_count; b++) {
        for (w = 0; w < set_words; w++)
            live_set[w] = live_out[b * set_words + w];
        for (i = block_start[b + 1] - 1; i >= block_start[b]; i--) {
            x = &ir[i];
            d = x->dest;
            if (d >= 0 && !bit_test(live_set, d)) {
                if (is_pure(x->op)) {
                    x->op = INOP;
                    x->dest = -1;
                    x->src1 = -1;
                    x->src2 = -1;
                    continue;
                }
                if (x->op == ICALL) {
                    x->dest = -1;
                    d = -1;
                }
            }
            k = loop_weight_depth(x);
            k = 1 << (3 * k);
            if (d >= 0) {
                spill_weight[d] += k;
                for (w = 0; w < set_words; w++) {
                    bits = live_set[w];
                    for (j = 0; bits; j++) {
                        if (bits & 1) {
                            v = w * 32 + j;
                            if (v != d && !(x->op == IMOV && v == x->src1)) {
                                bit_set(interference + d * set_words, v);
                                bit_set(interference + v * set_words, d);
                            }
                        }
                        bits >>= 1;
                    }
                }
                bit_clear(live_set, d);
            }
            if (x->op == IMOV) {
                move_hint[d] = x->src1;
                move_hint[x->src1] = d;
            } else if (d >= 0 && x->src1 >= 0 && move_hint[d] < 0 && move_hint[x->src1] < 0 &&
                       (x->op == IADDI || x->op == ISHI || x->op == IEXT || x->op == IADD || x->op == IAND ||
                        x->op == IOR || x->op == IXOR || x->op == ISUB || x->op == INEG || x->op == INOT)) {
                move_hint[d] = x->src1;      /* two-address ops: the result in the register of the operand that dies saves a mov */
                move_hint[x->src1] = d;
            }
            if (x->op == ICALL || x->op == IDIV)
                for (w = 0; w < set_words; w++) {
                    bits = live_set[w];
                    for (j = 0; bits; j++) {
                        if (bits & 1)
                            crosses_call[w * 32 + j] = 1;
                        bits >>= 1;
                    }
                }
            for (k = 0; k < operand_count(x); k++) {
                v = operand(x, k);
                if (v >= 0) {
                    use_count[v]++;
                    bit_set(live_set, v);
                    j = loop_weight_depth(x);
                    spill_weight[v] += 1 << (3 * j);
                }
            }
        }
    }
}
int color_order[MAXV];
int assign_registers(int leaf, int frame)
{
    int i;
    int j;
    int v;
    int n = 0;
    int used;
    int c;
    int r;
    int w;
    int h;
    unsigned bits;
    struct Ins *x;
    if (leaf)
        for (i = 0; i < ir_count; i++) {
            x = &ir[i];
            if (x->op == IPARAM && x->imm < 4)
                reg_of[x->dest] = 4 + x->imm;
        }
    for (v = 0; v < vreg_count; v++)
        if (spill_weight[v] && !reg_of[v]) {
            for (i = n++; i > 0 && spill_weight[color_order[i - 1]] < spill_weight[v]; i--)
                color_order[i] = color_order[i - 1];
            color_order[i] = v;
        }
    for (i = 0; i < n; i++) {
        v = color_order[i];
        used = 0;
        for (w = 0; w < set_words; w++) {
            bits = interference[v * set_words + w];
            for (j = 0; bits; j++) {
                if ((bits & 1) && reg_of[w * 32 + j])
                    used |= 1 << reg_of[w * 32 + j];
                bits >>= 1;
            }
        }
        c = 0;
        if (!leaf && arg_hint[v] >= 0 && !crosses_call[v] && !((used >> (4 + arg_hint[v])) & 1))
            c = 4 + arg_hint[v];
        h = move_hint[v];
        if (!c && h >= 0 && reg_of[h] && !((used >> reg_of[h]) & 1) &&
            (reg_of[h] >= 8 || (!crosses_call[v] && (leaf || reg_of[h] < 4 || reg_of[h] - 4 == arg_hint[v]))))
            c = reg_of[h];
        if (!c && !crosses_call[v]) {
            if (!((used >> 2) & 1))
                c = 2;
            else if (!((used >> 3) & 1))
                c = 3;
            else if (leaf)
                for (r = 7; r >= 4 && !c; r--)
                    if (!((used >> r) & 1))
                        c = r;
        }
        for (r = 14; r >= 8 && !c; r--)
            if (!((used >> r) & 1))
                c = r;
        if (c)
            reg_of[v] = c;
        else {
            spill_slot[v] = frame;
            frame += 4;
        }
    }
    return frame;
}
