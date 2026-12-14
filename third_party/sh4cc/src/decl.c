/* Declarations, initializers and statements. */
struct Node *parse_statement(void);
int declared_static;
int saw_extern;
struct Node *current_switch;
struct Node *parse_asm_body(void);
/* goto: labels are numbered per function; the IR label is made when first needed */
#define GOTO_MAX 32
char *goto_names[GOTO_MAX];
int goto_defined[GOTO_MAX];
int goto_ir[GOTO_MAX];
int goto_count;
int goto_slot(char *name)
{
    int i;
    for (i = 0; i < goto_count; i++)
        if (string_equal(goto_names[i], name))
            return i;
    if (goto_count >= GOTO_MAX)
        compile_error("too many labels");
    goto_names[goto_count] = intern_local(name, string_length(name));
    goto_defined[goto_count] = 0;
    goto_ir[goto_count] = -1;
    return goto_count++;
}

void skip_parentheses(void)
{
    int depth = 1;
    while (depth) {
        if (token_kind == KEOF)
            compile_error("unbalanced parentheses");
        if (token_is("("))
            depth++;
        else if (token_is(")"))
            depth--;
        next_token();
    }
}
/* returns 1 if "static" was among the skipped qualifiers */
int skip_qualifiers(void)
{
    int is_static = 0;
    for (;;) {
        if (accept("static"))
            is_static = 1;
        else if (accept("__attribute__")) {
            expect("(");
            skip_parentheses();
        } else if (accept("extern"))
            saw_extern = 1;
        else if (!accept("const") && !accept("volatile") && !accept("signed") &&
                 !accept("inline") && !accept("register") && !accept("far") && !accept("near") &&
                 !accept("huge") && !accept("cdecl") && !accept("pascal") && !accept("_far") &&
                 !accept("_near") && !accept("_cdecl") && !accept("_pascal") && !accept("__far") &&
                 !accept("__near") && !accept("__cdecl") && !accept("_export") && !accept("_huge"))
            return is_static;
    }
}
int starts_type(void)
{
    struct Sym *s;
    if (token_kind != KID)
        return 0;
    if (token_is("int") || token_is("char") || token_is("void") || token_is("short") ||
        token_is("long") || token_is("unsigned") || token_is("signed") || token_is("struct") || token_is("union") ||
        token_is("enum") || token_is("const") || token_is("static") || token_is("extern") ||
        token_is("volatile") || token_is("typedef") || token_is("inline") || token_is("register") ||
        token_is("__attribute__") || token_is("float") || token_is("double") || token_is("far") ||
        token_is("near") || token_is("huge") || token_is("cdecl") || token_is("pascal") ||
        token_is("_far") || token_is("_near") || token_is("_cdecl") || token_is("_pascal") ||
        token_is("__far") || token_is("__near") || token_is("__cdecl"))
        return 1;
    s = find_symbol(token_text);
    return s && s->kind == STYPEDEF;
}
struct Type *parse_struct(int is_union)
{
    struct Sym *tag = 0;
    struct Sym *member;
    struct Sym *last = 0;
    struct Type *type;
    struct Type *base;
    struct Type *member_type;
    char name[256];
    char member_name[256];
    int i;
    int offset = 0;
    int biggest = 0;
    name[0] = 0;
    if (token_kind == KID) {
        for (i = 0; i <= token_length; i++)
            name[i] = token_text[i];
        tag = find_in_list(tags, name);
        next_token();
    }
    if (!tag) {
        if (in_function)
            compile_error("declare structs at file scope");
        tag = new_symbol(name, STAG, new_type(TSTRUCT, 0, 0));
        tag->next = tags;
        tags = tag;
    }
    type = tag->type;
    if (!accept("{"))
        return type;
    type->align = 1;
    for (int pg = -1; !accept("}"); need_progress(&pg)) {
        base = parse_base_type();
        do {
            member_type = parse_declarator(base, member_name);
            member = new_symbol(member_name, SMEMBER, member_type);
            if (is_union) {
                member->offset = 0;
                if (member_type->size > biggest)
                    biggest = member_type->size;
            } else {
                offset = align_up(offset, member_type->align);
                member->offset = offset;
                offset += member_type->size;
            }
            if (member_type->align > type->align)
                type->align = member_type->align;
            if (last)
                last->next = member;
            else
                type->members = member;
            last = member;
        } while (accept(","));
        expect(";");
    }
    if (is_union)
        offset = biggest;
    type->size = align_up(offset, type->align);
    return type;
}
void parse_enum(void)
{
    int value = 0;
    struct Sym *s;
    if (token_kind == KID)
        next_token();
    if (!accept("{"))
        return;
    if (in_function)
        compile_error("declare enums at file scope");
    for (int pg = -1; !accept("}"); need_progress(&pg)) {
        s = add_global(token_text, SENUM, type_int);
        next_token();
        if (accept("="))
            value = parse_constant();
        s->value = value++;
        accept(",");
    }
}
struct Type *parse_type_specifier(void)
{
    int uns = 0;
    int kind = TINT;
    struct Sym *s;
    struct Type *t;
    if (accept("struct"))
        return parse_struct(0);
    if (accept("union"))
        return parse_struct(1);
    if (accept("enum")) {
        parse_enum();
        return type_int;
    }
    if (token_kind == KID) {
        s = find_symbol(token_text);
        if (s && s->kind == STYPEDEF) {
            next_token();
            return s->type;
        }
    }
    for (;;) {
        if (accept("unsigned"))
            uns = 1;
        else if (accept("char"))
            kind = TCHAR;
        else if (accept("short"))
            kind = TSHORT;
        else if (accept("void"))
            kind = TVOID;
        else if (accept("float") || accept("double"))
            kind = TFLOAT;
        else if (accept("long")) {
            if (token_is("long"))
                compile_error("long long is not supported");
        } else if (!accept("int") && !accept("const") && !accept("signed"))
            break;
    }
    if (kind == TVOID)
        return type_void;
    if (kind == TFLOAT)
        return type_float;
    if (kind == TINT)
        return uns ? type_uint : type_int;
    if (kind == TCHAR && !uns)
        return type_char;
    t = new_type(kind, kind == TCHAR ? 1 : 2, 0);
    t->uns = uns;
    return t;
}
struct Type *parse_base_type(void)
{
    int is_static = skip_qualifiers();
    struct Type *t = parse_type_specifier();
    if (skip_qualifiers())
        is_static = 1;
    declared_static = is_static;
    return t;
}
struct Type *parse_array_suffix(struct Type *t)
{
    int count = 0;
    if (!accept("["))
        return t;
    if (!token_is("]"))
        count = parse_constant();
    expect("]");
    return array_of(parse_array_suffix(t), count);
}
/* pointers, a name, array dimensions; also the (*name)(params) function pointer form */
struct Type *parse_declarator(struct Type *type, char *name)
{
    int i;
    int count = -1;
    while (accept("*")) {
        type = pointer_to(type);
        skip_qualifiers();
    }
    name[0] = 0;
    if (accept("(")) {
        expect("*");
        skip_qualifiers();
        if (token_kind == KID) {
            for (i = 0; i <= token_length; i++)
                name[i] = token_text[i];
            next_token();
        }
        if (accept("[")) {
            count = 0;
            if (!token_is("]"))
                count = parse_constant();
            expect("]");
        }
        expect(")");
        expect("(");
        skip_parentheses();
        type = function_pointer(type);
        if (count >= 0)
            type = array_of(type, count);
    } else {
        if (token_kind == KID) {
            for (i = 0; i <= token_length; i++)
                name[i] = token_text[i];
            next_token();
        }
        type = parse_array_suffix(type);
    }
    skip_qualifiers();
    return type;
}

/* ----- initializers: write big-endian bytes into the data section ----- */
void put_data_value(int offset, int value, int size)
{
    int i;
    for (i = 0; i < size; i++)
        set_data(offset + i, (value >> (8 * (size - 1 - i))) & 255);
}
/* records are (offset, kind, index in symbols[]), kept big-endian */
void put_record_word(char *p, int v)
{
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}
void add_relocation(int offset, int kind, struct Sym *symbol)
{
    int slot = reloc_count % RELOC_BUFFER;
    int index = 0;
    if (reloc_count && !slot)
        spool_write(&reloc_spool, reloc_records, RELOC_BUFFER * 12);
    if (kind == REL_SYMBOL)
        index = symbol - symbols;
    put_record_word(reloc_records + 12 * slot, offset);
    put_record_word(reloc_records + 12 * slot + 4, kind);
    put_record_word(reloc_records + 12 * slot + 8, index);
    reloc_count++;
}
/* &global, array names, member and index offsets: symbol + constant addend */
struct Sym *constant_symbol;
int constant_addend;
int constant_address(struct Node *n)
{
    while (n->op == NCAST)
        n = n->lhs;
    if (n->op == NADDR)
        n = n->lhs;
    else if (n->op == NADD) {
        if (n->rhs->op != NNUM || !constant_address(n->lhs))
            return 0;
        constant_addend += n->rhs->value;
        return 1;
    } else if (!n->type || n->type->kind != TARR)
        return 0;
    if (n->op == NVAR) {
        constant_symbol = n->sym;
        constant_addend = 0;
        return n->sym->kind == SGLOBAL;
    }
    if (n->op == NMEMBER) {
        if (!constant_address(new_node(NADDR, n->lhs, 0)))
            return 0;
        constant_addend += n->value;
        return 1;
    }
    if (n->op == NDEREF)
        return constant_address(n->lhs);
    return 0;
}
void init_scalar(struct Type *type, int offset)
{
    int node_mark = node_count;
    int type_mark = type_count;
    int local_mark = local_types;
    struct Node *n = parse_ternary();
    int addend;
    while (n->op == NCAST)
        n = n->lhs;
    if (n->op == NNUM) {
        n = convert_value(n, type);
        put_data_value(offset, n->value, type->size);
    } else if (n->op == NSTR) {
        put_data_value(offset, n->value, 4);
        add_relocation(offset, REL_STRING, 0);
    } else if (n->op == NFUNCADDR) {
        n->sym->uses = 1;
        add_relocation(offset, REL_SYMBOL, n->sym);
    } else if (constant_address(n)) {
        constant_symbol->uses = 1;
        addend = constant_addend;
        if (constant_symbol->section != REL_SYMBOL)
            addend += constant_symbol->offset;
        put_data_value(offset, addend, 4);
        add_relocation(offset, constant_symbol->section, constant_symbol);
    } else
        compile_error("initializer is not a constant");
    node_count = node_mark;
    type_count = type_mark;
    local_types = local_mark; /* large tables must not exhaust the pools */
}
/* returns the number of elements written when type is an array */
int init_value(struct Type *type, int offset)
{
    int i;
    int n = 0;
    int index = 0;
    int count = 0;
    struct Sym *member;
    if (type->kind == TARR && type->base->size == 1 && token_kind == KSTR) {
        while (token_kind == KSTR) {
            for (i = 0; i < token_length; i++) {
                if (!type->size || n < type->size)
                    set_data(offset + n, token_text[i]);
                n++;
            }
            next_token();
        }
        if (!type->size || n < type->size)
            set_data(offset + n, 0);
        return n + 1;
    }
    if (accept("{")) {
        member = type->members;
        for (int pg = -1; !accept("}"); need_progress(&pg)) {
            if (accept(".")) {
                member = find_in_list(type->members, token_text);
                next_token();
                expect("=");
                if (!member)
                    compile_error("unknown member in initializer");
            }
            if (type->kind == TARR) {
                init_value(type->base, offset + index * type->base->size);
                index++;
                if (index > count)
                    count = index;
            } else if (type->kind == TSTRUCT) {
                if (!member)
                    compile_error("too many initializers");
                init_value(member->type, offset + member->offset);
                member = member->next;
            } else
                init_value(type, offset);
            accept(",");
        }
        return count;
    }
    if (is_aggregate(type))
        compile_error("this initializer needs braces");
    init_scalar(type, offset);
    return 0;
}
/* "= ..." for an object with static storage; *type gets its size if it was [] */
int define_data_object(struct Type **type)
{
    int offset;
    int count;
    struct Type *t = *type;
    data_size = align_up(data_size, 4);
    offset = data_size;
    if (t->kind == TARR && !t->size) {
        count = init_value(t, offset);
        t = array_of(t->base, count);
        *type = t;
    } else
        init_value(t, offset);
    data_size = offset + t->size;
    return offset;
}

/* ----- statements ----- */
void append_statement(struct Node **head, struct Node **tail, struct Node *s)
{
    if (*tail)
        (*tail)->next = s;
    else
        *head = s;
    *tail = s;
}
void parse_local_declaration(struct Node **head, struct Node **tail)
{
    struct Type *base;
    struct Type *type;
    struct Sym *s;
    struct Sym *source;
    struct Node *init;
    char name[256];
    int is_static;
    if (accept("typedef")) {
        base = parse_base_type();
        type = parse_declarator(base, name);
        s = new_symbol(name, STYPEDEF, type);
        s->next = locals;
        locals = s;
        expect(";");
        return;
    }
    base = parse_base_type();
    is_static = declared_static;
    for (int pg = -1; !accept(";"); need_progress(&pg)) {
        type = parse_declarator(base, name);
        if (is_static) {
            s = new_symbol(name, SGLOBAL, type);
            s->next = locals;
            locals = s;
            if (accept("=")) {
                s->section = REL_DATA;
                s->offset = define_data_object(&type);
                s->type = type;
            } else {
                s->section = REL_BSS;
                bss_size = align_up(bss_size, 4);
                s->offset = bss_size;
                bss_size += type->size;
            }
        } else {
            s = new_symbol(name, SLOCAL, type);
            s->next = locals;
            locals = s;
            s->next_local = current_function->locals;
            current_function->locals = s;
            if (accept("=")) {
                if (is_aggregate(type) && (token_is("{") || token_kind == KSTR)) {
                    source = new_symbol("", SGLOBAL, type);
                    source->section = REL_DATA;
                    source->offset = define_data_object(&type);
                    source->type = type;
                    s->type = type;
                    init = new_copy(new_variable(s), new_variable(source), type);
                } else if (type->kind == TSTRUCT)
                    init = new_copy(new_variable(s), parse_assignment(), type);
                else {
                    init = parse_assignment();
                    if (is_float(type) != is_float(init->type))
                        init = convert_value(init, type);
                    init = new_node(NASSIGN, new_variable(s), init);
                    init->type = type;
                }
                append_statement(head, tail, new_node(SEXPR, init, 0));
            }
        }
        accept(",");
    }
}
struct Node *parse_block(void)
{
    struct Node *block = new_node(SBLOCK, 0, 0);
    struct Node *head = 0;
    struct Node *tail = 0;
    struct Sym *mark = locals;
    for (int pg = -1; !accept("}"); need_progress(&pg)) {
        if (starts_type())
            parse_local_declaration(&head, &tail);
        else
            append_statement(&head, &tail, parse_statement());
    }
    locals = mark;
    block->lhs = head;
    return block;
}
struct Node *parse_condition(void)
{
    struct Node *n;
    expect("(");
    n = truth(parse_expression());
    expect(")");
    return n;
}
struct Node *parse_statement(void)
{
    struct Node *n;
    struct Node *outer;
    if (accept("{"))
        return parse_block();
    if (accept(";"))
        return new_node(SBLOCK, 0, 0);
    if (accept("if")) {
        n = new_node(SIF, 0, 0);
        n->lhs = parse_condition();
        n->rhs = parse_statement();
        if (accept("else"))
            n->third = parse_statement();
        return n;
    }
    if (accept("while")) {
        n = new_node(SFOR, 0, 0);
        n->rhs = parse_condition();
        n->body = parse_statement();
        return n;
    }
    if (accept("for")) {
        struct Node *dh = 0, *dt = 0;
        struct Sym *dmark = locals;
        n = new_node(SFOR, 0, 0);
        expect("(");
        if (starts_type())
            parse_local_declaration(&dh, &dt);   /* consumes the ';' */
        else {
            if (!token_is(";"))
                n->lhs = new_node(SEXPR, parse_expression(), 0);
            expect(";");
        }
        if (!token_is(";"))
            n->rhs = truth(parse_expression());
        expect(";");
        if (!token_is(")"))
            n->third = new_node(SEXPR, parse_expression(), 0);
        expect(")");
        n->body = parse_statement();
        if (dh) {
            struct Node *blk = new_node(SBLOCK, 0, 0);
            append_statement(&dh, &dt, n);
            blk->lhs = dh;
            locals = dmark;
            return blk;
        }
        return n;
    }
    if (accept("do")) {
        n = new_node(SDO, 0, 0);
        n->body = parse_statement();
        expect("while");
        n->rhs = parse_condition();
        expect(";");
        return n;
    }
    if (accept("return")) {
        n = new_node(SRET, 0, 0);
        if (!token_is(";")) {
            n->lhs = parse_expression();
            if (current_function && current_function->type->kind == TSTRUCT) {
                struct Sym *r = find_in_list(locals, "__ret");
                struct Node *dst, *ptr;
                if (!r || n->lhs->type->kind != TSTRUCT)
                    compile_error("return: struct expected");
                ptr = new_variable(r);
                dst = new_deref(ptr);
                dst->type = current_function->type;
                n->lhs = new_node(NCOMMA, new_copy(dst, n->lhs, current_function->type), new_variable(r));
                n->lhs->type = r->type;
            } else if (current_function && is_float(current_function->type) != is_float(n->lhs->type))
                n->lhs = convert_value(n->lhs, current_function->type);
        }
        expect(";");
        return n;
    }
    if (accept("break")) {
        expect(";");
        return new_node(SBREAK, 0, 0);
    }
    if (accept("continue")) {
        expect(";");
        return new_node(SCONT, 0, 0);
    }
    if (accept("switch")) {
        n = new_node(SSWITCH, 0, 0);
        n->lhs = parse_condition();
        outer = current_switch;
        current_switch = n;
        n->body = parse_statement();
        current_switch = outer;
        return n;
    }
    if (token_is("case") || token_is("default")) {
        if (!current_switch)
            compile_error("case outside of switch");
        if (accept("case")) {
            n = new_node(SCASE, 0, 0);
            n->value = parse_constant();
            n->third = current_switch->third;
            current_switch->third = n;
        } else {
            next_token();
            n = new_node(SDEFAULT, 0, 0);
            current_switch->rhs = n;
        }
        n->body = new_number(0); /* holds the label number */
        expect(":");
        return n;
    }
    if (accept("goto")) {
        n = new_node(SGOTO, 0, 0);
        n->value = goto_slot(token_text);
        next_token();
        expect(";");
        return n;
    }
    if (token_kind == KID && !macro_depth) {
        char *p = cursor;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == ':' && p[1] != ':') {
            n = new_node(SLABEL, 0, 0);
            n->value = goto_slot(token_text);
            if (goto_defined[n->value])
                compile_error("label defined twice");
            goto_defined[n->value] = 1;
            next_token();
            expect(":");
            outer = n;
            if (!token_is("}"))
                n->next = parse_statement();
            n = new_node(SBLOCK, outer, 0);
            return n;
        }
    }
    n = new_node(SEXPR, parse_expression(), 0);
    expect(";");
    return n;
}

/* ----- file scope ----- */
/* __asm__ int f(...) { "instruction" "label:" ... }  one string per line, no prologue */
struct Node *parse_asm_body(void)
{
    struct Node *n = new_node(SASM, 0, 0);
    asm_line_count = 0;
    n->value = 0;
    for (int pg = -1; !accept("}"); need_progress(&pg)) {
        if (token_kind != KSTR)
            compile_error("__asm__ bodies contain only strings");
        if (asm_line_count >= ASM_LINE_MAX - 1)
            compile_error("too much assembly");
        asm_lines[asm_line_count++] = intern_local(token_text, token_length);
        next_token();
    }
    asm_lines[asm_line_count++] = 0;
    return n;
}
void gen_function(struct Sym *f);
/* returns 1 when a function body was parsed; code is generated at once */
int text_add(char *dst, int n, char *src)
{
    while (*src)
        dst[n++] = *src++;
    dst[n] = 0;
    return n;
}
int text_add_number(char *dst, int n, int value)
{
    if (value >= 10)
        dst[n++] = '0' + value / 10;
    dst[n++] = '0' + value % 10;
    dst[n] = 0;
    return n;
}
int parse_function(struct Type *result, char *name, int is_static)
{
    struct Sym *f;
    struct Sym *params = 0;
    struct Sym *last = 0;
    struct Sym *v;
    struct Type *type;
    char param_name[256];
    char sig[32];
    int sig_length;
    int node_mark;
    f = find_in_list(globals, name);
    if (!f)
        f = add_global(name, SFUNC, result);
    f->type = result;
    locals = 0;
    if (is_static)
        f->is_static = 1;
    node_mark = node_count;
    in_function = 1;
    local_symbols = 0;
    local_types = 0;
    local_pool = 0;
    sig_length = 0;
    goto_count = 0;
    if (result->kind == TSTRUCT) {      /* a struct result is written through a hidden first parameter */
        v = new_symbol("__ret", SLOCAL, pointer_to(result));
        v->next = locals;
        locals = v;
        params = last = v;
        sig[sig_length++] = 'i';
    }
    for (int pg = -1; !accept(")"); need_progress(&pg)) {
        if (accept("...")) {
            sig[sig_length++] = '.';
            continue;
        }
        type = parse_base_type();
        if (type == type_void && token_is(")"))
            continue;
        type = parse_declarator(type, param_name);
        if (sig_length < 30)
            sig[sig_length++] = is_float(type) ? 'f' : 'i';
        if (type->kind == TARR)
            type = pointer_to(type->base);
        v = new_symbol(param_name, SLOCAL, type);
        if (type->kind == TSTRUCT)
            v->byref = 1;
        v->next = locals;
        locals = v;
        if (last)
            last->next_local = v;
        else
            params = v;
        last = v;
        accept(",");
    }
    skip_qualifiers();
    sig[sig_length] = 0;
    if (sig_length)
        f->sig = intern_string(sig, sig_length);
    if (!token_is("{")) {
        locals = 0;
        in_function = 0;
        node_count = node_mark;
        return 0;
    }
    if (f->defined)
        compile_error("function defined twice");
    current_function = f;
    f->params = params;
    f->locals = 0;
    for (sig_length = 0; f->sig && f->sig[sig_length]; sig_length++)
        if (f->sig[sig_length] == '.') {
            /* "..." in a definition: pad the parameter list to 12 words, copy the extra ones
             * into one array (__va) that va_start points at.  Reading past what the caller
             * pushed is harmless: it only loads stack words above the call. */
            int fixed = 0;
            char text[640];
            int length = 0;
            int k;
            for (v = params; v; v = v->next_local)
                fixed++;
            if (fixed > 10)
                compile_error("too many parameters before \"...\"");
            for (k = 0; fixed + k < 12; k++) {
                char hidden[8];
                hidden[0] = '_';
                hidden[1] = '_';
                hidden[2] = 'v';
                hidden[3] = '0' + k / 10;
                hidden[4] = '0' + k % 10;
                hidden[5] = 0;
                v = new_symbol(hidden, SLOCAL, type_int);
                v->next = locals;
                locals = v;
                if (last)
                    last->next_local = v;
                else
                    params = v;
                last = v;
            }
            f->params = params;
            k = 12 - fixed;
            length = text_add(text, length, "int __va[");
            length = text_add_number(text, length, k);
            length = text_add(text, length, "]; char *__va_next; ");
            for (fixed = 0; fixed < k; fixed++) {
                length = text_add(text, length, "__va[");
                length = text_add_number(text, length, fixed);
                length = text_add(text, length, "] = __v");
                text[length++] = '0' + fixed / 10;
                text[length++] = '0' + fixed % 10;
                text[length++] = ';';
                text[length++] = ' ';
            }
            length = text_add(text, length, "__va_next = (char *)&__va[0];");
            text[length] = 0;
            open_builtin(intern_string(text, string_length(text)), "va_start");
            break;
        }
    expect("{");
    f->body = declared_asm ? parse_asm_body() : parse_block();
    for (sig_length = 0; sig_length < goto_count; sig_length++)
        if (!goto_defined[sig_length]) {
            error_detail(goto_names[sig_length]);
            compile_error(": label not defined");
        }
    f->defined = 1;
    gen_function(f);
    /* the return type belonged to this function's temporaries if it was built here */
    f->type = type_int;
    if (result >= types && result < types + type_count)
        f->type = result;
    else if (result->kind == TCHAR || result->kind == TSHORT)
        f->type = result->kind == TCHAR ? type_char : type_int;
    locals = 0;
    in_function = 0;
    node_count = node_mark;
    local_symbols = 0;
    local_types = 0;
    local_pool = 0;
    f->body = 0;
    f->params = 0;
    f->locals = 0;
    return 1;
}
void parse_toplevel(void)
{
    struct Type *base;
    struct Type *type;
    struct Sym *s;
    char name[256];
    int is_typedef;
    int is_extern;
    int is_static;
    if (accept(";"))
        return;
    saw_extern = 0;
    is_static = skip_qualifiers();
    declared_asm = accept("__asm__");
    if (declared_asm && skip_qualifiers())
        is_static = 1;
    is_typedef = accept("typedef");
    base = parse_base_type();
    if (declared_static)
        is_static = 1;
    is_extern = saw_extern;
    for (int pg = -1; !accept(";"); need_progress(&pg)) {
        type = parse_declarator(base, name);
        if (is_typedef) {
            add_global(name, STYPEDEF, type);
            accept(",");
            continue;
        }
        if (accept("(")) {
            if (parse_function(type, name, is_static))
                return;
            accept(",");
            continue;
        }
        s = find_in_list(globals, name);
        if (!s) {
            s = add_global(name, SGLOBAL, type);
            s->is_static = is_static;
            s->value = is_extern;
        } else if (!is_extern) {
            s->value = 0;
            if (type->size)
                s->type = type;
        }
        if (accept("=")) {
            if (s->defined)
                compile_error("redefinition");
            s->offset = define_data_object(&type);
            s->type = type;
            s->defined = 1;
            s->value = 0;
        }
        accept(",");
    }
}
