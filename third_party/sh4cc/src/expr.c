/* Expression parser: builds typed trees and folds constants. */
struct Node *parse_expression(void);
struct Node *parse_assignment(void);
struct Node *parse_ternary(void);
struct Node *parse_unary(void);
int starts_type(void);
struct Type *parse_base_type(void);
struct Type *parse_declarator(struct Type *type, char *name);

struct Node *new_node(int op, struct Node *lhs, struct Node *rhs)
{
    struct Node *n;
    if (node_count >= NODE_MAX)
        compile_error("function or initializer too big (nodes)");
    n = &nodes[node_count++];
    n->op = op;
    n->lhs = lhs;
    n->rhs = rhs;
    n->third = 0;
    n->body = 0;
    n->next = 0;
    n->sym = 0;
    n->value = 0;
    n->type = type_int;
    return n;
}
struct Node *new_number(int value)
{
    struct Node *n = new_node(NNUM, 0, 0);
    n->value = value;
    return n;
}
struct Node *new_variable(struct Sym *s)
{
    struct Node *n = new_node(NVAR, 0, 0);
    n->sym = s;
    n->type = s->type;
    s->uses += 1;
    return n;
}
struct Node *new_copy(struct Node *dst, struct Node *src, struct Type *type)
{
    struct Node *n = new_node(NCOPY, dst, src);
    n->type = type;
    n->value = type->size;
    n->third = new_number(type->align);
    return n;
}
int fold_constant(int op, int a, int b, int uns)
{
    unsigned x = a;
    unsigned y = b;
    if (op == NADD)
        return a + b;
    if (op == NSUB)
        return a - b;
    if (op == NMUL)
        return a * b;
    if (op == NDIV) {
        if (uns)
            return x / y;
        return a / b;
    }
    if (op == NMOD) {
        if (uns)
            return x % y;
        return a % b;
    }
    if (op == NAND)
        return a & b;
    if (op == NOR)
        return a | b;
    if (op == NXOR)
        return a ^ b;
    if (op == NSHL)
        return a << b;
    if (op == NSHR) {
        if (uns)
            return x >> b;
        return a >> b;
    }
    if (op == NEQ)
        return a == b;
    if (op == NNE)
        return a != b;
    if (op == NLT) {
        if (uns)
            return x < y;
        return a < b;
    }
    if (uns)
        return x <= y;
    return a <= b;
}
/* ----- float: IEEE single in 32-bit values; arithmetic is a call into the soft-float runtime ----- */
int is_float(struct Type *t)
{
    return t->kind == TFLOAT;
}
struct Node *float_number(int bits)
{
    struct Node *n = new_number(bits);
    n->type = type_float;
    return n;
}
/* NAME(a) or NAME(a, b); the runtime function is declared on first use */
struct Node *runtime_call(char *name, struct Node *a, struct Node *b, struct Type *result)
{
    struct Sym *s = find_in_list(globals, name);
    struct Node *call;
    struct Node *x;
    if (!s)
        s = add_global(name, SFUNC, type_int);
    call = new_node(NCALL, 0, 0);
    call->sym = s;
    call->type = result;
    x = new_node(NCAST, a, 0);
    x->type = a->type;
    call->lhs = x;
    call->value = 1;
    if (b) {
        x->next = new_node(NCAST, b, 0);
        x->next->type = b->type;
        call->value = 2;
    }
    return call;
}
/* float <-> integer conversions; anything else is left alone */
struct Node *convert_value(struct Node *n, struct Type *to)
{
    struct Node *r;
    int from_unsigned;
    if (is_float(n->type) == is_float(to))
        return n;
    if (is_float(to)) {
        from_unsigned = is_unsigned_type(n->type) && n->type->size == 4;
        if (n->op == NNUM)
            return float_number(from_unsigned ? __utof(n->value) : __itof(n->value));
        return runtime_call(from_unsigned ? "__utof" : "__itof", n, 0, type_float);
    }
    if (to->kind == TPTR || to->kind == TARR || to->kind == TSTRUCT || to->kind == TVOID)
        return n;
    if (n->op == NNUM) {
        r = new_number(to->uns && to->size == 4 ? __ftou(n->value) : __ftoi(n->value));
        r->type = to->size < 4 ? type_int : to;
    } else
        r = runtime_call(to->uns && to->size == 4 ? "__ftou" : "__ftoi", n, 0,
                         to->uns && to->size == 4 ? type_uint : type_int);
    if (to->size < 4) {
        r = new_node(NCAST, r, 0);
        r->type = to;
    }
    return r;
}
/* a value used as a condition: floats compare against zero */
struct Node *truth(struct Node *n)
{
    if (!is_float(n->type))
        return n;
    return runtime_call("__fne", n, float_number(0), type_int);
}
struct Node *float_binary(int op, struct Node *a, struct Node *b)
{
    char *name;
    unsigned x;
    unsigned y;
    struct Node *r;
    a = convert_value(a, type_float);
    b = convert_value(b, type_float);
    if (op == NADD)
        name = "__fadd";
    else if (op == NSUB)
        name = "__fsub";
    else if (op == NMUL)
        name = "__fmul";
    else if (op == NDIV)
        name = "__fdiv";
    else if (op == NEQ)
        name = "__feq";
    else if (op == NNE)
        name = "__fne";
    else if (op == NLT)
        name = "__flt";
    else if (op == NLE)
        name = "__fle";
    else {
        compile_error("operator not allowed on floating point");
        name = 0;
    }
    if (a->op == NNUM && b->op == NNUM) {
        x = a->value;
        y = b->value;
        if (op == NADD)
            return float_number(__fadd(x, y));
        if (op == NSUB)
            return float_number(__fsub(x, y));
        if (op == NMUL)
            return float_number(__fmul(x, y));
        if (op == NDIV && (y << 1))
            return float_number(__fdiv(x, y));
        if (op == NEQ)
            return new_number(__feq(x, y));
        if (op == NNE)
            return new_number(__fne(x, y));
        if (op == NLT)
            return new_number(__flt(x, y));
        if (op == NLE)
            return new_number(__fle(x, y));
    }
    r = runtime_call(name, a, b, op >= NEQ ? type_int : type_float);
    return r;
}
struct Node *new_binary(int op, struct Node *a, struct Node *b)
{
    struct Node *n;
    int uns;
    if (is_float(a->type) || is_float(b->type))
        return float_binary(op, a, b);
    uns = is_unsigned_type(a->type) || is_unsigned_type(b->type);
    if (op == NSHL || op == NSHR)
        uns = is_unsigned_type(a->type);
    if (a->op == NNUM && b->op == NNUM && !((op == NDIV || op == NMOD) && !b->value)) {
        n = new_number(fold_constant(op, a->value, b->value, uns));
        if (uns && op < NEQ)
            n->type = type_uint;
        return n;
    }
    n = new_node(op, a, b);
    n->value = uns;
    if (uns && op < NEQ)
        n->type = type_uint;
    return n;
}
struct Node *scale_index(struct Node *n, int size)
{
    if (size == 1)
        return n;
    return new_binary(NMUL, n, new_number(size));
}
/* + and - with pointer arithmetic */
struct Node *new_add_sub(int op, struct Node *a, struct Node *b)
{
    struct Node *n;
    if (op == NADD && !is_pointer(a->type) && is_pointer(b->type)) {
        n = a;
        a = b;
        b = n;
    }
    if (!is_pointer(a->type))
        return new_binary(op, a, b);
    if (is_pointer(b->type)) {
        n = new_binary(NSUB, a, b);
        n->type = type_int;
        n->value = 0;
        if (a->type->base->size > 1) {
            n = new_binary(NDIV, n, new_number(a->type->base->size));
            n->value = 0;
            n->type = type_int;
        }
        return n;
    }
    n = new_node(op, a, scale_index(b, a->type->base->size));
    n->type = pointer_to(a->type->base);
    return n;
}
struct Node *new_deref(struct Node *a)
{
    struct Node *n;
    if (!is_pointer(a->type))
        compile_error("dereference of a non-pointer");
    if (a->type->base->kind == TFUNC)
        return a;
    n = new_node(NDEREF, a, 0);
    n->type = a->type->base;
    return n;
}
struct Node *new_member(struct Node *a, char *name)
{
    struct Sym *m;
    struct Node *n;
    if (a->type->kind != TSTRUCT)
        compile_error("member access on a non-struct");
    m = find_in_list(a->type->members, name);
    if (!m) {
        error_detail(name);
        compile_error(": no such member");
    }
    n = new_node(NMEMBER, a, 0);
    n->value = m->offset;
    n->type = m->type;
    return n;
}
/* parameter k of a signature string, 0 past its end */
int signature_at(char *sig, int k)
{
    int i;
    for (i = 0; i < k && sig[i]; i++)
        ;
    return sig[i];
}
/* a frame slot for a struct that a call passes or returns by value */
struct Node *new_temp(struct Type *type)
{
    struct Sym *s;
    if (!current_function)
        compile_error("struct value outside a function");
    s = new_symbol("__t", SLOCAL, type);
    s->next_local = current_function->locals;
    current_function->locals = s;
    return new_variable(s);
}
/* the opening parenthesis is already consumed; arguments are chained through next */
struct Node *parse_call(struct Sym *function, struct Node *pointer, struct Type *result)
{
    struct Node *call = new_node(NCALL, 0, pointer);
    struct Node *last = 0;
    struct Node *arg;
    struct Node *temp = 0;
    struct Node *value;
    call->sym = function;
    call->type = result;
    if (result->kind == TSTRUCT) {      /* the result goes to a temporary whose address is the hidden first argument */
        temp = new_temp(result);
        arg = new_node(NCAST, new_node(NADDR, temp, 0), 0);
        arg->lhs->type = pointer_to(result);
        arg->type = arg->lhs->type;
        call->lhs = last = arg;
        call->value = 1;
    }
    for (int pg = -1; !accept(")"); need_progress(&pg)) {
        value = parse_assignment();
        if (value->type->kind == TSTRUCT) {     /* by value: a copy in a temporary, passed by address */
            struct Node *t = new_temp(value->type);
            struct Node *addr = new_node(NADDR, t, 0);
            addr->type = pointer_to(value->type);
            value = new_node(NCOMMA, new_copy(t, value, value->type), addr);
            value->type = addr->type;
        }
        arg = new_node(NCAST, value, 0);
        if (function && function->sig && signature_at(function->sig, call->value) &&
            signature_at(function->sig, call->value) != '.') {
            if (signature_at(function->sig, call->value) == 'f')
                arg->lhs = convert_value(arg->lhs, type_float);
            else if (is_float(arg->lhs->type))
                arg->lhs = convert_value(arg->lhs, type_int);
        }
        arg->type = arg->lhs->type;
        if (last)
            last->next = arg;
        else
            call->lhs = arg;
        last = arg;
        call->value++;
        accept(",");
    }
    if (temp) {
        struct Node *both = new_node(NCOMMA, call, temp);
        both->type = result;
        return both;
    }
    return call;
}
struct Node *parse_postfix(struct Node *n)
{
    struct Node *m;
    for (;;) {
        if (accept("[")) {
            m = parse_expression();
            expect("]");
            n = new_deref(new_add_sub(NADD, n, m));
        } else if (accept(".")) {
            n = new_member(n, token_text);
            next_token();
        } else if (accept("->")) {
            n = new_member(new_deref(n), token_text);
            next_token();
        } else if (accept("(")) {
            if (!is_pointer(n->type) || n->type->base->kind != TFUNC)
                compile_error("called object is not a function");
            n = parse_call(0, n, n->type->base->base);
        } else if ((token_is("++") || token_is("--")) && is_float(n->type)) {
            /* the old value is the new one minus (or plus) one */
            m = new_node(NASSIGN, n, float_binary(token_is("++") ? NADD : NSUB, n, float_number(0x3F800000)));
            m->type = n->type;
            n = float_binary(token_is("++") ? NSUB : NADD, m, float_number(0x3F800000));
            next_token();
        } else if (token_is("++") || token_is("--")) {
            m = new_node(NPOSTINC, n, 0);
            m->value = token_is("++") ? 1 : -1;
            if (is_pointer(n->type))
                m->value *= n->type->base->size;
            m->type = n->type;
            n = m;
            next_token();
        } else
            return n;
    }
}
struct Node *parse_primary(void)
{
    struct Node *n;
    struct Sym *s;
    int i;
    char name[256];
    if (accept("(")) {
        n = parse_expression();
        expect(")");
        return n;
    }
    if (token_kind == KNUM) {
        n = new_number(token_value);
        if (token_unsigned)
            n->type = type_uint;
        if (token_float)
            n->type = type_float;
        next_token();
        return n;
    }
    if (token_kind == KSTR) {
        n = new_node(NSTR, 0, 0);
        n->value = add_string_literal(&i);
        n->type = array_of(type_char, i);
        return n;
    }
    if (token_kind != KID)
        compile_error("expression expected");
    for (i = 0; i <= token_length; i++)
        name[i] = token_text[i];
    next_token();
    s = find_symbol(name);
    if (!s && token_is("("))
        s = add_global(name, SFUNC, type_int);
    if (!s) {
        error_detail(name);
        compile_error(": undeclared identifier");
    }
    if (s->kind == SENUM)
        return new_number(s->value);
    if (s->kind == SFUNC) {
        if (accept("("))
            return parse_call(s, 0, s->type);
        n = new_node(NFUNCADDR, 0, 0);
        n->sym = s;
        n->type = function_pointer(s->type);
        return n;
    }
    return new_variable(s);
}
struct Node *parse_unary(void)
{
    struct Node *n;
    struct Node *a;
    struct Type *t;
    char name[256];
    int op;
    if (accept("-")) {
        a = parse_unary();
        if (is_float(a->type)) {
            if (a->op == NNUM)
                return float_number(__fneg(a->value));
            n = new_node(NXOR, a, new_number(0x80000000));
            n->type = type_float;
            return n;
        }
        if (a->op == NNUM)
            return new_number(-a->value);
        n = new_node(NNEG, a, 0);
        n->type = a->type;
        if (a->type->size < 4)
            n->type = type_int;
        return n;
    }
    if (accept("+"))
        return parse_unary();
    if (accept("!")) {
        a = parse_unary();
        if (a->op == NNUM)
            return new_number(a->value == 0);
        return new_node(NNOT, truth(a), 0);
    }
    if (accept("~")) {
        a = parse_unary();
        if (a->op == NNUM)
            return new_number(~a->value);
        n = new_node(NBNOT, a, 0);
        if (is_unsigned_type(a->type))
            n->type = type_uint;
        return n;
    }
    if (accept("*"))
        return new_deref(parse_unary());
    if (accept("&")) {
        a = parse_unary();
        if (a->op == NFUNCADDR)
            return a;
        if (a->op == NVAR)
            a->sym->address_taken = 1;
        n = new_node(NADDR, a, 0);
        n->type = pointer_to(a->type);
        return n;
    }
    if (token_is("++") || token_is("--")) {
        op = token_is("++") ? NADD : NSUB;
        next_token();
        a = parse_unary();
        if (is_float(a->type)) {
            n = new_node(NASSIGN, a, float_binary(op, a, float_number(0x3F800000)));
            n->type = a->type;
            return n;
        }
        n = new_node(NOPASSIGN, a, new_number(is_pointer(a->type) ? a->type->base->size : 1));
        n->value = op;
        n->type = a->type;
        return n;
    }
    if (accept("sizeof")) {
        if (accept("(")) {
            if (starts_type()) {
                t = parse_declarator(parse_base_type(), name);
                expect(")");
                return new_number(t->size);
            }
            a = parse_expression();
            expect(")");
            a = parse_postfix(a);
            return new_number(a->type->size);
        }
        a = parse_unary();
        return new_number(a->type->size);
    }
    if (accept("(")) {
        if (starts_type()) {
            t = parse_declarator(parse_base_type(), name);
            expect(")");
            n = parse_unary();
            if (is_float(t) != is_float(n->type))
                return convert_value(n, t);
            if (is_float(t))
                return n;
            a = n;
            if (a->op == NNUM && (t->kind == TCHAR || t->kind == TSHORT || t->kind == TINT)) {   /* a constant cast is a constant (RGB() in a table) */
                int v = a->value;
                if (t->size == 1)
                    v = t->uns ? (v & 255) : (int)(signed char)v;
                else if (t->size == 2)
                    v = t->uns ? (v & 65535) : (int)(short)v;
                n = new_number(v);
                if (t->size == 4)
                    n->type = t;
                return n;
            }
            n = new_node(NCAST, a, 0);
            n->type = t;
            return n;
        }
        n = parse_expression();
        expect(")");
        return parse_postfix(n);
    }
    return parse_postfix(parse_primary());
}
int precedence(void)
{
    if (token_kind != KPUNCT)
        return 0;
    if (token_is("*") || token_is("/") || token_is("%"))
        return 10;
    if (token_is("+") || token_is("-"))
        return 9;
    if (token_is("<<") || token_is(">>"))
        return 8;
    if (token_is("<") || token_is("<=") || token_is(">") || token_is(">="))
        return 7;
    if (token_is("==") || token_is("!="))
        return 6;
    if (token_is("&"))
        return 5;
    if (token_is("^"))
        return 4;
    if (token_is("|"))
        return 3;
    if (token_is("&&"))
        return 2;
    if (token_is("||"))
        return 1;
    return 0;
}
int binary_operator(char *s)
{
    int c = s[0];
    if (c == '*')
        return NMUL;
    if (c == '/')
        return NDIV;
    if (c == '%')
        return NMOD;
    if (c == '+')
        return NADD;
    if (c == '-')
        return NSUB;
    if (c == '^')
        return NXOR;
    if (c == '&')
        return s[1] == '&' ? NLAND : NAND;
    if (c == '|')
        return s[1] == '|' ? NLOR : NOR;
    if (c == '=')
        return NEQ;
    if (c == '!')
        return NNE;
    if (s[1] == c)
        return c == '<' ? NSHL : NSHR;
    return s[1] == '=' ? NLE : NLT;
}
struct Node *parse_binary(int min_precedence)
{
    struct Node *n = parse_unary();
    struct Node *r;
    int level;
    int op;
    int greater;
    for (;;) {
        level = precedence();
        if (!level || level < min_precedence)
            return n;
        op = binary_operator(token_text);
        greater = token_text[0] == '>' && token_text[1] != '>';
        next_token();
        r = parse_binary(level + 1);
        if (op == NLAND || op == NLOR)
            n = new_node(op, truth(n), truth(r));
        else if (op == NADD || op == NSUB)
            n = new_add_sub(op, n, r);
        else if (greater)
            n = new_binary(op, r, n);
        else
            n = new_binary(op, n, r);
    }
}
struct Node *parse_ternary(void)
{
    struct Node *n = parse_binary(1);
    struct Node *c;
    if (!accept("?"))
        return n;
    c = new_node(NCOND, truth(n), 0);
    c->rhs = parse_expression();
    expect(":");
    c->third = parse_ternary();
    if (is_float(c->rhs->type) != is_float(c->third->type)) {
        c->rhs = convert_value(c->rhs, type_float);
        c->third = convert_value(c->third, type_float);
    }
    if (c->lhs->op == NNUM && c->rhs->op == NNUM && c->third->op == NNUM)
        return c->lhs->value ? c->rhs : c->third;
    c->type = c->rhs->type;
    if (!is_pointer(c->type) && is_pointer(c->third->type))
        c->type = c->third->type;
    if (c->type->kind == TARR)
        c->type = pointer_to(c->type->base);
    return c;
}
int compound_operator(void)
{
    if (token_kind != KPUNCT || !token_text[1])
        return 0;
    if (token_is("+="))
        return NADD;
    if (token_is("-="))
        return NSUB;
    if (token_is("*="))
        return NMUL;
    if (token_is("/="))
        return NDIV;
    if (token_is("%="))
        return NMOD;
    if (token_is("&="))
        return NAND;
    if (token_is("|="))
        return NOR;
    if (token_is("^="))
        return NXOR;
    if (token_is("<<="))
        return NSHL;
    if (token_is(">>="))
        return NSHR;
    return 0;
}
struct Node *parse_assignment(void)
{
    struct Node *n = parse_ternary();
    struct Node *r;
    int op;
    if (accept("=")) {
        if (n->type->kind == TSTRUCT)
            return new_copy(n, parse_assignment(), n->type);
        r = parse_assignment();
        if (is_float(n->type) != is_float(r->type))
            r = convert_value(r, n->type);
        r = new_node(NASSIGN, n, r);
        r->type = n->type;
        return r;
    }
    op = compound_operator();
    if (!op)
        return n;
    next_token();
    r = parse_assignment();
    if (is_float(n->type) || is_float(r->type)) {
        r = convert_value(float_binary(op, n, r), n->type);
        r = new_node(NASSIGN, n, r);
        r->type = n->type;
        return r;
    }
    if (is_pointer(n->type))
        r = scale_index(r, n->type->base->size);
    r = new_node(NOPASSIGN, n, r);
    r->value = op;
    r->type = n->type;
    return r;
}
struct Node *parse_expression(void)
{
    struct Node *n = parse_assignment();
    while (accept(",")) {
        n = new_node(NCOMMA, n, parse_assignment());
        n->type = n->rhs->type;
    }
    return n;
}
int parse_constant(void)
{
    struct Node *n = parse_ternary();
    while (n->op == NCAST)
        n = n->lhs;
    if (n->op != NNUM)
        compile_error("constant expression expected");
    return n->value;
}
