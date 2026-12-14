/* Lowers syntax trees to three-address code on virtual registers. */
enum {
    INOP,
    IIMM,
    IADDRL,
    IADDRG,
    IMOV,
    IADD,
    ISUB,
    IMUL,
    IAND,
    IOR,
    IXOR,
    ISHL,
    ISHR,
    ISAR,
    IADDI,
    ISHI,
    INEG,
    INOT,
    IEXT,
    ILOAD,
    ISTORE,
    IDIV,
    ISET,
    IBR,
    IJMP,
    ILABEL,
    ICALL,
    IPARAM,
    IRET,
    ISWITCH
};
#define TABLE_MAX 1024
int switch_labels[SWITCH_MAX];
int switch_label_count;
enum { CEQ, CNE, CGE, CLT, CGT, CLE, CHS, CLO, CHI, CLS }; /* inverse of c is c^1 */
struct Ins {
    int op;
    int dest;
    int src1;
    int src2;
    int imm;
    int aux;
    int label;
    int depth;
    struct Sym *sym;
};
struct Ins ir[MAXIR];
int ir_count;
int call_args[MAXARG];
int call_arg_count;
int vreg_count;
int is_variable[MAXV];
int reg_of[MAXV];
int spill_weight[MAXV];
int crosses_call[MAXV];
int move_hint[MAXV];
int arg_hint[MAXV];
int use_count[MAXV];
int spill_slot[MAXV];
int loop_depth;
int break_label;
int continue_label;
int address_offset;

int new_vreg(void)
{
    if (vreg_count >= MAXV)
        compile_error("function too big (values)");
    is_variable[vreg_count] = 0;
    return vreg_count++;
}
struct Ins *ir_add(int op, int d, int a, int b)
{
    struct Ins *i;
    if (ir_count >= MAXIR)
        compile_error("function too big (IR)");
    i = &ir[ir_count++];
    i->op = op;
    i->dest = d;
    i->src1 = a;
    i->src2 = b;
    i->imm = 0;
    i->aux = 0;
    i->label = -1;
    i->depth = loop_depth;
    i->sym = 0;
    return i;
}
int ir_unary(int op, int a)
{
    int d = new_vreg();
    ir_add(op, d, a, -1);
    return d;
}
int ir_binary(int op, int a, int b)
{
    int d = new_vreg();
    ir_add(op, d, a, b);
    return d;
}
int ir_with_imm(int op, int a, int imm)
{
    int d = new_vreg();
    struct Ins *i = ir_add(op, d, a, -1);
    i->imm = imm;
    return d;
}
int ir_const(int v)
{
    return ir_with_imm(IIMM, -1, v);
}
void ir_label(int l)
{
    struct Ins *i = ir_add(ILABEL, -1, -1, -1);
    i->label = l;
}
void ir_jump(int l)
{
    struct Ins *i = ir_add(IJMP, -1, -1, -1);
    i->label = l;
}
void ir_branch(int cc, int a, int b, int imm, int l)
{
    struct Ins *i = ir_add(IBR, -1, a, b);
    i->aux = cc;
    i->imm = imm;
    i->label = l;
}
int ir_add_const(int v, int c)
{
    if (!c)
        return v;
    if (c >= -128 && c <= 127)
        return ir_with_imm(IADDI, v, c);
    return ir_binary(IADD, v, ir_const(c));
}
int ir_shift(int v, int n, int kind)
{
    int d;
    struct Ins *i;
    if (!n)
        return v;
    d = new_vreg();
    i = ir_add(ISHI, d, v, -1);
    i->imm = n;
    i->aux = kind;
    return d;
}
void assign_to(int var, int v)
{
    if (v == var)
        return;
    if (ir_count && ir[ir_count - 1].dest == v && !is_variable[v] && ir[ir_count - 1].op != IPARAM)
        ir[ir_count - 1].dest = var;
    else
        ir_add(IMOV, var, v, -1);
}
int ir_extend(struct Type *t, int v)
{
    struct Ins *i;
    int d;
    if ((t->kind != TCHAR && t->kind != TSHORT))
        return v;
    if (ir_count && ir[ir_count - 1].op == IEXT && ir[ir_count - 1].dest == v && ir[ir_count - 1].aux == t->uns &&
        ir[ir_count - 1].imm <= t->size && (t->uns || ir[ir_count - 1].imm == t->size))
        return v;                                       /* already extended */
    d = new_vreg();
    i = ir_add(IEXT, d, v, -1);
    i->imm = t->size;
    i->aux = t->uns;
    return d;
}
int is_register_var(struct Node *n)
{
    return n->op == NVAR && n->sym->kind == SLOCAL && n->sym->vreg && !n->sym->byref;
}
int ir_address(int kind, int offset, struct Sym *s)
{
    int d = new_vreg();
    struct Ins *i = ir_add(IADDRG, d, -1, -1);
    i->imm = offset;
    i->aux = kind;
    i->sym = s;
    return d;
}
int gen_value(struct Node *n);
void gen_branch(struct Node *n, int when, int lab);
/* returns a base value (-1 = stack pointer) and leaves the constant offset in aoff */
int gen_address(struct Node *n)
{
    int b;
    int off;
    if (n->op == NCOMMA) {
        gen_value(n->lhs);
        return gen_address(n->rhs);
    }
    if (n->op == NVAR) {
        if (n->sym->kind == SLOCAL && n->sym->byref) {
            address_offset = 0;
            return n->sym->vreg - 1;
        }
        if (n->sym->kind == SLOCAL) {
            address_offset = n->sym->offset;
            return -1;
        }
        if (n->sym->kind != SGLOBAL)
            compile_error("not an lvalue");
        n->sym->uses = 1;
        address_offset = 0;
        return ir_address(n->sym->section, n->sym->section == REL_SYMBOL ? 0 : n->sym->offset,
                          n->sym->section == REL_SYMBOL ? n->sym : 0);
    }
    if (n->op == NSTR) {
        address_offset = 0;
        return ir_address(REL_STRING, n->value, 0);
    }
    if (n->op == NDEREF) {
        if (n->lhs->op == NADD && n->lhs->rhs->op == NNUM) {
            b = gen_value(n->lhs->lhs);
            address_offset = n->lhs->rhs->value;
            return b;
        }
        b = gen_value(n->lhs);
        address_offset = 0;
        return b;
    }
    if (n->op == NMEMBER) {
        b = gen_address(n->lhs);
        off = address_offset + n->value;
        address_offset = off;
        return b;
    }
    compile_error("not an lvalue");
    return 0;
}
int gen_address_value(int base, int off)
{
    if (base < 0)
        return ir_with_imm(IADDRL, -1, off);
    return ir_add_const(base, off);
}
int fits_displacement(struct Type *t, int off)
{
    return t->size == 4 && off >= 0 && off < 64 && !(off & 3);
}
int gen_load(struct Type *t, int base, int off)
{
    int d;
    struct Ins *i;
    if (is_aggregate(t))
        return gen_address_value(base, off);
    if (!fits_displacement(t, off)) {
        base = gen_address_value(base, off);
        off = 0;
    }
    d = new_vreg();
    i = ir_add(ILOAD, d, base, -1);
    i->imm = off;
    i->aux = t->size;
    i->label = t->uns;
    return d;
}
void gen_store(struct Type *t, int base, int off, int v)
{
    struct Ins *i;
    if (!fits_displacement(t, off)) {
        base = gen_address_value(base, off);
        off = 0;
    }
    i = ir_add(ISTORE, -1, base, v);
    i->imm = off;
    i->aux = t->size;
}
int exact_log2(int v)
{
    int i;
    for (i = 1; i < 31; i++)
        if (v == 1 << i)
            return i;
    return 0;
}
/* a (op) b where b is an expression; u = unsigned operation */
int gen_binary(int op, int a, struct Node *b, int u)
{
    int k;
    int c;
    int t;
    int d;
    struct Ins *i;
    if (b->op == NNUM) {
        c = b->value;
        k = exact_log2(c);
        if (op == NADD)
            return ir_add_const(a, c);
        if (op == NSUB)
            return ir_add_const(a, -c);
        if (op == NSHL)
            return ir_shift(a, c & 31, 0);
        if (op == NSHR)
            return ir_shift(a, c & 31, u ? 1 : 2);
        if (op == NMUL && k)
            return ir_shift(a, k, 0);
        if (op == NAND && (c == 255 || c == 65535)) {          /* a mask is a zero extension */
            d = new_vreg();
            i = ir_add(IEXT, d, a, -1);
            i->imm = c == 255 ? 1 : 2;
            i->aux = 1;
            return d;
        }
        if (op == NDIV && k && u)
            return ir_shift(a, k, 1);
        if (op == NMOD && k && u)
            return ir_binary(IAND, a, ir_const(c - 1));
        if (op == NDIV && k) {
            t = ir_shift(ir_shift(a, 31, 2), 32 - k, 1);
            return ir_shift(ir_binary(IADD, a, t), k, 2);
        }
    }
    t = gen_value(b);
    if (op == NADD)
        return ir_binary(IADD, a, t);
    if (op == NSUB)
        return ir_binary(ISUB, a, t);
    if (op == NMUL)
        return ir_binary(IMUL, a, t);
    if (op == NAND)
        return ir_binary(IAND, a, t);
    if (op == NOR)
        return ir_binary(IOR, a, t);
    if (op == NXOR)
        return ir_binary(IXOR, a, t);
    if (op == NSHL)
        return ir_binary(ISHL, a, t);
    if (op == NSHR)
        return ir_binary(u ? ISHR : ISAR, a, ir_unary(INEG, t));
    d = new_vreg();
    i = ir_add(IDIV, d, a, t);
    i->aux = (u ? 1 : 0) + (op == NMOD ? 2 : 0);
    return d;
}
int condition_of(int op, int u)
{
    if (op == NEQ)
        return CEQ;
    if (op == NNE)
        return CNE;
    if (op == NLT)
        return u ? CLO : CLT;
    return u ? CLS : CLE;
}
int mirror_condition(int c)
{
    if (c == CLT)
        return CGT;
    if (c == CLE)
        return CGE;
    if (c == CLO)
        return CHI;
    if (c == CLS)
        return CHS;
    return c;
}
/* evaluate the operands of comparison n; returns the condition code */
int gen_compare_operands(struct Node *n, int *a, int *b, int *imm)
{
    struct Node *l = n->lhs;
    struct Node *r = n->rhs;
    int cc = condition_of(n->op, n->value);
    if (l->op == NNUM && r->op != NNUM) {
        l = n->rhs;
        r = n->lhs;
        cc = mirror_condition(cc);
    }
    *a = gen_value(l);
    *b = -1;
    *imm = 0;
    if (r->op == NNUM)
        *imm = r->value;
    else
        *b = gen_value(r);
    return cc;
}
/* copy size bytes in units of the type's alignment */
void gen_block_copy(int dst, int src, int size, int unit)
{
    int to;
    int from;
    int end;
    int t;
    int top;
    struct Ins *x;
    struct Ins *y;
    if (unit > 4)
        unit = 4;
    to = ir_unary(IMOV, dst);
    from = ir_unary(IMOV, src);
    end = ir_add_const(to, 0);
    if (end == to)
        end = ir_unary(IMOV, to);
    end = ir_binary(IADD, end, ir_const(size));
    top = new_label();
    ir_label(top);
    t = new_vreg();
    x = ir_add(ILOAD, t, from, -1);
    x->aux = unit;
    y = ir_add(ISTORE, -1, to, t);
    y->aux = unit;
    x = ir_add(IADDI, from, from, -1);
    x->imm = unit;
    x = ir_add(IADDI, to, to, -1);
    x->imm = unit;
    ir_branch(CLO, to, end, 0, top);
}
int gen_call(struct Node *n)
{
    int av[16];
    int callee = -1;
    int c = 0;
    int i;
    int d;
    struct Node *a;
    struct Ins *x;
    for (a = n->lhs; a; a = a->next) {
        if (c >= 16)
            compile_error("too many args");
        av[c++] = gen_value(a->lhs);
    }
    if (call_arg_count + c >= MAXARG)
        compile_error("too many args");
    if (!n->sym)
        callee = gen_value(n->rhs);
    d = n->type == type_void ? -1 : new_vreg();
    x = ir_add(ICALL, d, callee, -1);
    x->imm = call_arg_count;
    x->aux = c;
    x->sym = n->sym;
    for (i = 0; i < c; i++)
        call_args[call_arg_count++] = av[i];
    return d;
}
int gen_value(struct Node *n)
{
    int a;
    int b;
    int d;
    int off;
    int l1;
    int l2;
    int old;
    struct Type *ty;
    struct Ins *x;
    switch (n->op) {
        case NNUM:
            return ir_const(n->value);
        case NSTR:
            return ir_address(REL_STRING, n->value, 0);
        case NFUNCADDR:
            n->sym->uses = 1;
            return ir_address(REL_SYMBOL, 0, n->sym);
        case NCOPY:
            a = gen_address(n->lhs);
            a = gen_address_value(a, address_offset);
            b = gen_address(n->rhs);
            b = gen_address_value(b, address_offset);
            gen_block_copy(a, b, n->value, n->third->value);
            return a;
        case NVAR:
            if (is_register_var(n))
                return n->sym->vreg - 1;
            a = gen_address(n);
            return gen_load(n->type, a, address_offset);
        case NDEREF:
        case NMEMBER:
            a = gen_address(n);
            return gen_load(n->type, a, address_offset);
        case NADDR:
            a = gen_address(n->lhs);
            return gen_address_value(a, address_offset);
        case NCAST:
            return ir_extend(n->type, gen_value(n->lhs));
        case NCOMMA:
            gen_value(n->lhs);
            return gen_value(n->rhs);
        case NNEG:
            return ir_unary(INEG, gen_value(n->lhs));
        case NBNOT:
            return ir_unary(INOT, gen_value(n->lhs));
        case NNOT:
            a = gen_value(n->lhs);
            d = new_vreg();
            x = ir_add(ISET, d, a, -1);
            x->aux = CEQ;
            return d;
        case NEQ:
        case NNE:
        case NLT:
        case NLE:
            l1 = gen_compare_operands(n, &a, &b, &off);
            d = new_vreg();
            x = ir_add(ISET, d, a, b);
            x->aux = l1;
            x->imm = off;
            return d;
        case NASSIGN:
            if (is_register_var(n->lhs)) {
                d = n->lhs->sym->vreg - 1;
                assign_to(d, ir_extend(n->type, gen_value(n->rhs)));
                return d;
            }
            a = gen_address(n->lhs);
            off = address_offset;
            b = gen_value(n->rhs);
            gen_store(n->type, a, off, b);
            return ir_extend(n->type, b);
        case NOPASSIGN:
            ty = n->lhs->type;
            if (is_register_var(n->lhs)) {
                d = n->lhs->sym->vreg - 1;
                b = gen_binary(n->value, d, n->rhs,
                               is_unsigned_type(ty) ||
                                   (is_unsigned_type(n->rhs->type) && n->value != NSHR));
                assign_to(d, ir_extend(ty, b));
                return d;
            }
            a = gen_address(n->lhs);
            off = address_offset;
            old = gen_load(ty, a, off);
            b = gen_binary(n->value, old, n->rhs,
                           is_unsigned_type(ty) ||
                               (is_unsigned_type(n->rhs->type) && n->value != NSHR));
            gen_store(ty, a, off, b);
            return ir_extend(ty, b);
        case NPOSTINC:
            ty = n->lhs->type;
            if (is_register_var(n->lhs)) {
                d = n->lhs->sym->vreg - 1;
                old = ir_unary(IMOV, d);
                assign_to(d, ir_extend(ty, ir_add_const(d, n->value)));
                return old;
            }
            a = gen_address(n->lhs);
            off = address_offset;
            old = gen_load(ty, a, off);
            gen_store(ty, a, off, ir_add_const(old, n->value));
            return old;
        case NCALL:
            return gen_call(n);
        case NCOND:
            l1 = new_label();
            l2 = new_label();
            d = new_vreg();
            is_variable[d] = 1;
            gen_branch(n->lhs, 0, l1);
            a = gen_value(n->rhs);
            if (a >= 0)
                ir_add(IMOV, d, a, -1);
            ir_jump(l2);
            ir_label(l1);
            a = gen_value(n->third);
            if (a >= 0)
                ir_add(IMOV, d, a, -1);
            ir_label(l2);
            return d;
        case NLAND:
        case NLOR:
            l1 = new_label();
            l2 = new_label();
            d = new_vreg();
            is_variable[d] = 1;
            gen_branch(n, 0, l1);
            x = ir_add(IIMM, d, -1, -1);
            x->imm = 1;
            ir_jump(l2);
            ir_label(l1);
            x = ir_add(IIMM, d, -1, -1);
            x->imm = 0;
            ir_label(l2);
            return d;
        default:
            a = gen_value(n->lhs);
            return gen_binary(n->op, a, n->rhs,
                              n->value || (n->type->kind == TPTR && n->op == NSHR));
    }
    return 0;
}
void gen_branch(struct Node *n, int when, int lab)
{
    int a;
    int b;
    int cc;
    int skip;
    if (n->op >= NEQ && n->op <= NLE) {
        cc = gen_compare_operands(n, &a, &b, &skip);
        if (!when)
            cc ^= 1;
        ir_branch(cc, a, b, skip, lab);
        return;
    }
    if (n->op == NNOT) {
        gen_branch(n->lhs, !when, lab);
        return;
    }
    if (n->op == NLAND || n->op == NLOR) {
        if ((n->op == NLOR) == when) {
            gen_branch(n->lhs, when, lab);
            gen_branch(n->rhs, when, lab);
        } else {
            skip = new_label();
            gen_branch(n->lhs, !when, skip);
            gen_branch(n->rhs, when, lab);
            ir_label(skip);
        }
        return;
    }
    if (n->op == NNUM) {
        if ((n->value != 0) == when)
            ir_jump(lab);
        return;
    }
    a = gen_value(n);
    ir_branch(when ? CNE : CEQ, a, -1, 0, lab);
}
/* dense cases use a table of 32-bit addresses, sparse ones a compare chain */
void gen_switch(struct Node *n, int v)
{
    struct Node *s;
    struct Ins *x;
    int count = 0;
    int low = 0;
    int high = 0;
    int range;
    int fallback;
    int i;
    int first;
    for (s = n->third; s; s = s->third) {
        s->body->value = new_label();
        if (!count || s->value < low)
            low = s->value;
        if (!count || s->value > high)
            high = s->value;
        count++;
    }
    fallback = break_label;
    if (n->rhs) {
        fallback = new_label();
        n->rhs->body->value = fallback;
    }
    range = high - low + 1;
    if (count >= 5 && range > 0 && range <= TABLE_MAX && range <= 3 * count && low > -8000000 &&
        low < 8000000) {
        if (switch_label_count + range > SWITCH_MAX)
            compile_error("switch tables too large");
        first = switch_label_count;
        for (i = 0; i < range; i++)
            switch_labels[switch_label_count++] = fallback;
        for (s = n->third; s; s = s->third)
            switch_labels[first + s->value - low] = s->body->value;
        x = ir_add(ISWITCH, -1, v, -1);
        x->imm = low;
        x->aux = range;
        x->label = fallback;
        x->sym = 0;
        x->depth = first;
        return;
    }
    for (s = n->third; s; s = s->third)
        ir_branch(CEQ, v, -1, s->value, s->body->value);
    ir_jump(fallback);
}
void gen_stmt(struct Node *n)
{
    int l1;
    int l2;
    int l3;
    int ob;
    int oc;
    int v;
    struct Node *s;
    struct Ins *x;
    if (!n)
        return;
    switch (n->op) {
        case SEXPR:
            gen_value(n->lhs);
            break;
        case SBLOCK:
            for (s = n->lhs; s; s = s->next)
                gen_stmt(s);
            break;
        case SIF:
            l1 = new_label();
            gen_branch(n->lhs, 0, l1);
            gen_stmt(n->rhs);
            if (n->third) {
                l2 = new_label();
                ir_jump(l2);
                ir_label(l1);
                gen_stmt(n->third);
                ir_label(l2);
            } else
                ir_label(l1);
            break;
        case SFOR:
        case SDO:
            ob = break_label;
            oc = continue_label;
            l1 = new_label();
            break_label = new_label();
            continue_label = new_label();
            l3 = new_label();
            gen_stmt(n->lhs);
            if (n->op == SFOR && n->rhs)
                ir_jump(l3);
            loop_depth++;
            ir_label(l1);
            gen_stmt(n->body);
            ir_label(continue_label);
            gen_stmt(n->third);
            ir_label(l3);
            if (n->rhs)
                gen_branch(n->rhs, 1, l1);
            else
                ir_jump(l1);
            loop_depth--;
            ir_label(break_label);
            break_label = ob;
            continue_label = oc;
            break;
        case SSWITCH:
            ob = break_label;
            break_label = new_label();
            v = gen_value(n->lhs);
            gen_switch(n, v);
            gen_stmt(n->body);
            ir_label(break_label);
            break_label = ob;
            break;
        case SCASE:
        case SDEFAULT:
            ir_label(n->body->value);
            break;
        case SRET:
            v = -1;
            if (n->lhs)
                v = ir_extend(current_function->type, gen_value(n->lhs));      /* a struct result: its address */
            ir_add(IRET, -1, v, -1);
            break;
        case SBREAK:
            ir_jump(break_label);
            break;
        case SCONT:
            ir_jump(continue_label);
            break;
        case SLABEL:
            if (goto_ir[n->value] < 0)
                goto_ir[n->value] = new_label();
            ir_label(goto_ir[n->value]);
            break;
        case SGOTO:
            if (goto_ir[n->value] < 0)
                goto_ir[n->value] = new_label();
            ir_jump(goto_ir[n->value]);
            break;
    }
}
