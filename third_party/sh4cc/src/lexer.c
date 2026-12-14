/* Preprocessor (#include, #define with and without arguments, #if/#ifdef/#elif/#else) and tokenizer. */
char *cursor;
char *file_name;
int line;
struct Input inputs[INPUT_MAX];
int input_depth;
int macro_depth;
int token_kind;
int token_value;
int token_unsigned;
int token_float; /* the number is a float; token_value holds its IEEE bits */
char token_text[TOKEN_MAX];
int token_length;
char *macro_name[MACRO_MAX];
char *macro_body[MACRO_MAX];
char *macro_params[MACRO_MAX]; /* 0: object-like; else the parameter names joined by commas */
char expand_arena[EXPAND_MAX];
int expand_used;
int next_mark = -1;
int macro_count;
char *include_dirs[16];
int include_dir_count;
char *punctuators[24];

int string_length(char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}
int string_equal(char *a, char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
void print_text(char *s)
{
    write(diag_fd, s, string_length(s));
}
/* text that belongs after "sh4cc: file:line: " (a name, an expected token) */
char error_text[200];
int error_length;
void error_detail(char *s)
{
    while (*s && error_length < 190)
        error_text[error_length++] = *s++;
    error_text[error_length] = 0;
}
/* A loop that reads declarations or statements must eat at least one token per round; if one does not, the input is
 * something this parser does not understand (C++ in a .C file, a stray character, a cut-off file) and it would
 * spin forever. Stop with a message instead. */
int token_serial;
void compile_error(char *message);
void need_progress(int *mark)
{
    if (*mark == token_serial) {
        if (token_kind == KEOF)
            compile_error("unexpected end of file (missing } or ; ?)");
        compile_error("syntax not supported here (C++ source needs sh4cpp, or the file is damaged)");
    }
    *mark = token_serial;
}
void compile_error(char *message)
{
    char digits[12];
    int i = 11;
    int n = line;
    digits[i] = 0;
    do {
        digits[--i] = '0' + n % 10;
        n /= 10;
    } while (n);
    print_text("sh4cc: ");
    if (file_name)
        print_text(file_name);
    print_text(":");
    print_text(digits + i);
    print_text(": ");
    print_text(error_text);
    print_text(message);
    print_text("\n");
    exit(1);
}
char *intern_string(char *text, int length)
{
    char *copy = pool + pool_used;
    int i;
    if (pool_used + local_pool + length + 1 >= POOL_MAX)
        compile_error("name pool full");
    for (i = 0; i < length; i++)
        pool[pool_used++] = text[i];
    pool[pool_used++] = 0;
    return copy;
}
/* a copy that is released with the current function */
char *intern_local(char *text, int length)
{
    char *copy;
    int i;
    if (!in_function)
        return intern_string(text, length);
    if (pool_used + local_pool + length + 1 >= POOL_MAX)
        compile_error("name pool full");
    local_pool += length + 1;
    copy = pool + POOL_MAX - local_pool;
    for (i = 0; i < length; i++)
        copy[i] = text[i];
    copy[length] = 0;
    return copy;
}
/* ----- source windows: each open file has WINDOW bytes of the arena ----- */
int file_fd[FILE_DEPTH];
int file_base[FILE_DEPTH];
int file_end[FILE_DEPTH];
int file_depth;
void push_input(char *text, int is_file)
{
    if (input_depth >= INPUT_MAX)
        compile_error("includes or macros nested too deeply");
    inputs[input_depth].resume = cursor;
    inputs[input_depth].file_name = file_name;
    inputs[input_depth].line = line;
    inputs[input_depth].is_file = is_file;
    inputs[input_depth].expand_mark = next_mark >= 0 ? next_mark : expand_used;
    next_mark = -1;
    input_depth++;
    cursor = text;
    if (!is_file)
        macro_depth++;
}
void pop_input(void)
{
    input_depth--;
    cursor = inputs[input_depth].resume;
    if (inputs[input_depth].is_file) {
        line = inputs[input_depth].line;
        file_name = inputs[input_depth].file_name;
        file_depth--;
        if (file_fd[file_depth] >= 0) {
            close(file_fd[file_depth]);
            source_used = file_base[file_depth];
        }
    } else {
        macro_depth--;
        expand_used = inputs[input_depth].expand_mark;
    }
}
/* keeps at least half a window of the current file ahead of the cursor */
void refill(void)
{
    int level;
    char *base;
    int kept;
    int i;
    int n;
    int end;
    int eof = 0;
    if (macro_depth || !file_depth)
        return;
    level = file_depth - 1;
    if (file_fd[level] < 0 || file_end[level] < 0)
        return;
    base = source_arena + file_base[level];
    end = file_end[level];
    if (base + end - cursor >= WINDOW / 2)
        return;
    kept = base + end - cursor;
    for (i = 0; i < kept; i++)
        base[i] = cursor[i];
    cursor = base;
    while (kept < WINDOW - 1) {
        n = read(file_fd[level], base + kept, WINDOW - 1 - kept);
        if (n < 0)
            compile_error("cannot read source");
        if (!n)
            break;
        for (i = 0; i < n; i++)
            if (base[kept + i] == 26) { /* DOS end-of-file marker (Ctrl-Z) */
                n = i;
                eof = 1;
                break;
            }
        kept += n;
        if (eof)
            break;
    }
    base[kept] = 0;
    file_end[level] = (kept < WINDOW - 1 || eof) ? -1 : kept;
}
/* starts reading a file; returns 0 if it cannot be opened */
int open_source(char *path)
{
    int fd;
    int level = file_depth;
    fd = open(path, 0, 0);
    if (fd < 0)
        return 0;
    if (level >= FILE_DEPTH || source_used + WINDOW > SOURCE_MAX)
        compile_error("includes nested too deeply");
    file_fd[level] = fd;
    file_base[level] = source_used;
    file_end[level] = 0;
    source_used += WINDOW;
    source_arena[file_base[level]] = 0;
    push_input(source_arena + file_base[level], 1);
    file_depth++;
    file_name = path;
    line = 1;
    refill();
    return 1;
}
void open_builtin(char *text, char *name)
{
    if (file_depth >= FILE_DEPTH)
        compile_error("includes nested too deeply");
    file_fd[file_depth] = -1;
    push_input(text, 1);
    file_depth++;
    file_name = name;
    line = 1;
}
int is_identifier_char(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= '0' && c <= '9');
}
int find_macro(char *name)
{
    int i;
    for (i = macro_count - 1; i >= 0; i--)
        if (macro_name[i][0] == name[0] && string_equal(macro_name[i], name))
            return i;
    return -1;
}
void define_macro(char *name, char *body)
{
    if (macro_count >= MACRO_MAX)
        compile_error("too many macros");
    macro_name[macro_count] = name;
    macro_params[macro_count] = 0;
    macro_body[macro_count++] = body;
}
void read_word(char *out)
{
    int n = 0;
    while (*cursor == ' ' || *cursor == '\t')
        cursor++;
    while (is_identifier_char(*cursor) && n < 255)
        out[n++] = *cursor++;
    out[n] = 0;
}
void skip_line(void)
{
    for (;;) {
        refill();
        if (!*cursor || *cursor == '\n')
            return;
        cursor++;
    }
}

/* ----- #if expressions: integers, defined, object-like macros, the usual operators ----- */
int pp_ternary(void);
/* Literal helpers are defined below and also used in #if expressions. */
int digit_value(int c);
int read_char(void);
void pp_space(void)
{
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r')
        cursor++;
}
int pp_primary(void)
{
    char word[256];
    int v = 0;
    int m;
    int paren;
    char *saved;
    pp_space();
    if (*cursor == '(') {
        cursor++;
        v = pp_ternary();
        pp_space();
        if (*cursor == ')')
            cursor++;
        return v;
    }
    if (*cursor == '!') {
        cursor++;
        return !pp_primary();
    }
    if (*cursor == '~') {
        cursor++;
        return ~pp_primary();
    }
    if (*cursor == '-') {
        cursor++;
        return -pp_primary();
    }
    if (*cursor == '+') {
        cursor++;
        return pp_primary();
    }
    if (*cursor == '\'') {
        cursor++;
        v = read_char();
        if (*cursor == '\'')
            cursor++;
        return v;
    }
    if (*cursor >= '0' && *cursor <= '9') {
        int radix = 10;
        if (*cursor == '0') {
            radix = 8;
            cursor++;
            if (*cursor == 'x' || *cursor == 'X') {
                radix = 16;
                cursor++;
            }
        }
        while (digit_value(*cursor) < radix)
            v = v * radix + digit_value(*cursor++);
        while (*cursor == 'u' || *cursor == 'U' || *cursor == 'l' || *cursor == 'L')
            cursor++;
        return v;
    }
    read_word(word);
    if (string_equal(word, "defined")) {
        pp_space();
        paren = *cursor == '(';
        if (paren)
            cursor++;
        read_word(word);
        pp_space();
        if (paren && *cursor == ')')
            cursor++;
        return find_macro(word) >= 0;
    }
    if (!word[0]) {
        if (*cursor && *cursor != '\n')
            cursor++;
        return 0;
    }
    m = find_macro(word);
    if (m >= 0 && !macro_params[m]) {
        saved = cursor;
        cursor = macro_body[m];
        v = pp_ternary();
        cursor = saved;
    }
    return v;
}
int pp_level(char *op)
{
    char a = op[0];
    char b = op[1];
    if (a == '*' || a == '/' || a == '%')
        return 10;
    if (a == '+' || a == '-')
        return 9;
    if ((a == '<' && b == '<') || (a == '>' && b == '>'))
        return 8;
    if (a == '<' || a == '>')
        return 7;
    if ((a == '=' || a == '!') && b == '=')
        return 6;
    if (a == '&' && b != '&')
        return 5;
    if (a == '^')
        return 4;
    if (a == '|' && b != '|')
        return 3;
    if (a == '&' && b == '&')
        return 2;
    if (a == '|' && b == '|')
        return 1;
    return 0;
}
int pp_binary(int min_level)
{
    int v = pp_primary();
    int r;
    int level;
    char op[3];
    for (;;) {
        pp_space();
        op[0] = cursor[0];
        op[1] = cursor[0] ? cursor[1] : 0;
        op[2] = 0;
        level = pp_level(op);
        if (!level || level < min_level)
            return v;
        if (op[1] == '&' || op[1] == '|' || op[1] == '=' || (op[0] == '<' && op[1] == '<') ||
            (op[0] == '>' && op[1] == '>'))
            cursor += 2;
        else
            cursor++;
        r = pp_binary(level + 1);
        if (op[0] == '*')
            v = v * r;
        else if (op[0] == '/')
            v = r ? v / r : 0;
        else if (op[0] == '%')
            v = r ? v % r : 0;
        else if (op[0] == '+')
            v = v + r;
        else if (op[0] == '-')
            v = v - r;
        else if (op[0] == '<' && op[1] == '<')
            v = v << r;
        else if (op[0] == '>' && op[1] == '>')
            v = v >> r;
        else if (op[0] == '<' && op[1] == '=')
            v = v <= r;
        else if (op[0] == '>' && op[1] == '=')
            v = v >= r;
        else if (op[0] == '<')
            v = v < r;
        else if (op[0] == '>')
            v = v > r;
        else if (op[0] == '=')
            v = v == r;
        else if (op[0] == '!')
            v = v != r;
        else if (op[0] == '&' && op[1] == '&')
            v = v && r;
        else if (op[0] == '|' && op[1] == '|')
            v = v || r;
        else if (op[0] == '&')
            v = v & r;
        else if (op[0] == '|')
            v = v | r;
        else
            v = v ^ r;
    }
}
int pp_ternary(void)
{
    int c = pp_binary(1);
    int a;
    int b;
    pp_space();
    if (*cursor != '?')
        return c;
    cursor++;
    a = pp_ternary();
    pp_space();
    if (*cursor == ':')
        cursor++;
    b = pp_ternary();
    return c ? a : b;
}
/* the rest of the directive line is a condition */
int eval_condition(void)
{
    int v = pp_ternary();
    skip_line();
    return v;
}
/* skip a disabled region up to its #endif (or #else/#elif when stop_at_else) */
void skip_conditional(int stop_at_else)
{
    int level = 0;
    char word[256];
    for (;;) {
        refill();
        if (!*cursor)
            return;
        if (*cursor == '\n') {
            line++;
            cursor++;
            while (*cursor == ' ' || *cursor == '\t')
                cursor++;
            if (*cursor == '#') {
                cursor++;
                read_word(word);
                if (string_equal(word, "ifdef") || string_equal(word, "ifndef") ||
                    string_equal(word, "if"))
                    level++;
                else if (string_equal(word, "endif")) {
                    if (!level)
                        return;
                    level--;
                } else if (string_equal(word, "else") && !level && stop_at_else)
                    return;
                else if (string_equal(word, "elif") && !level && stop_at_else) {
                    if (eval_condition())
                        return;
                }
            }
        } else
            cursor++;
    }
}
/* ----- function-like macros ----- */
int mac_start[9];
int mac_end[9];
int mac_args;
int par_start[9];
int par_len[9];
int par_count;
char *par_names;
/* which parameter is the word body[at..at+length)? -1: none */
int find_parameter(char *body, int at, int length)
{
    int k;
    int e;
    for (k = 0; k < par_count; k++)
        if (par_len[k] == length) {
            for (e = 0; e < length && par_names[par_start[k] + e] == body[at + e]; e++)
                ;
            if (e == length)
                return k < mac_args ? k : -1;
        }
    return -1;
}
void arena_put(int *out, int c)
{
    if (*out + 2 >= EXPAND_MAX)
        compile_error("macro expansion too long");
    expand_arena[(*out)++] = c;
}
void arena_put_argument(int *out, int k, int quoted)
{
    int i;
    int c;
    for (i = mac_start[k]; i < mac_end[k]; i++) {
        c = expand_arena[i];
        if (quoted && (c == '"' || c == '\\'))
            arena_put(out, '\\');
        arena_put(out, c);
    }
}
/* NAME(args) of a function-like macro: the cursor is just after NAME. Returns 0, leaving the
 * input alone, when no "(" follows. The expansion is built in expand_arena, which is released
 * when its input is popped. */
int expand_function_macro(int m)
{
    int mark = expand_used;
    int depth = 0;
    int quote = 0;
    int saved_line = line;
    char *saved = cursor;
    char *body = macro_body[m];
    char *params = macro_params[m];
    int out;
    int i;
    int j;
    int k;
    int c;
    for (;;) {
        refill();
        if (*cursor == '\n' && !macro_depth)
            line++;
        if (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
            cursor++;
        else
            break;
    }
    if (*cursor != '(') {
        cursor = saved;
        line = saved_line;
        return 0;
    }
    cursor++;
    mac_args = 0;
    mac_start[0] = expand_used;
    for (;;) {
        refill();
        c = *cursor;
        if (!c)
            compile_error("unterminated macro arguments");
        cursor++;
        if (c == '\n') {
            if (!macro_depth)
                line++;
            c = ' ';
        }
        if (quote) {
            if (c == '\\' && *cursor) {
                arena_put(&expand_used, c);
                c = *cursor++;
            } else if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'')
            quote = c;
        else if (c == '(')
            depth++;
        else if (c == ')') {
            if (!depth)
                break;
            depth--;
        } else if (c == ',' && !depth) {
            mac_end[mac_args] = expand_used;
            if (++mac_args >= 8)
                compile_error("too many macro arguments");
            mac_start[mac_args] = expand_used;
            continue;
        }
        arena_put(&expand_used, c);
    }
    mac_end[mac_args] = expand_used;
    mac_args++;
    for (i = 0; i < mac_args; i++) {
        while (mac_start[i] < mac_end[i] && expand_arena[mac_start[i]] == ' ')
            mac_start[i]++;
        while (mac_end[i] > mac_start[i] && expand_arena[mac_end[i] - 1] == ' ')
            mac_end[i]--;
    }
    par_names = params;
    par_count = 0;
    if (params[0])
        for (i = 0; par_count < 8; i++) {
            par_start[par_count] = i;
            while (params[i] && params[i] != ',')
                i++;
            par_len[par_count] = i - par_start[par_count];
            par_count++;
            if (!params[i])
                break;
        }
    out = expand_used;
    for (i = 0; body[i];) {
        c = body[i];
        if (is_identifier_char(c) && !(c >= '0' && c <= '9')) {
            for (j = i; is_identifier_char(body[j]); j++)
                ;
            k = find_parameter(body, i, j - i);
            if (k >= 0)
                arena_put_argument(&out, k, 0);
            else
                for (k = i; k < j; k++)
                    arena_put(&out, body[k]);
            i = j;
        } else if (c == '#' && body[i + 1] == '#') {
            while (out > expand_used && expand_arena[out - 1] == ' ')
                out--;
            i += 2;
            while (body[i] == ' ')
                i++;
        } else if (c == '#') {
            for (j = i + 1; body[j] == ' '; j++)
                ;
            for (k = j; is_identifier_char(body[k]); k++)
                ;
            c = find_parameter(body, j, k - j);
            if (c < 0) {
                arena_put(&out, '#');
                i++;
            } else {
                arena_put(&out, '"');
                arena_put_argument(&out, c, 1);
                arena_put(&out, '"');
                i = k;
            }
        } else {
            arena_put(&out, c);
            i++;
        }
    }
    expand_arena[out] = 0;
    /* slide the text down over the arguments */
    k = out - expand_used + 1;
    for (i = 0; i < k; i++)
        expand_arena[mark + i] = expand_arena[expand_used + i];
    expand_used = mark + k;
    next_mark = mark;
    push_input(expand_arena + mark, 0);
    return 1;
}
/* headers that need no file on disk */
char *builtin_header(char *name)
{
    if (string_equal(name, "stdint.h"))
        return "#ifndef SH4CC_STDINT\n#define SH4CC_STDINT\ntypedef signed char int8_t; typedef "
               "unsigned char uint8_t;\ntypedef short int16_t; typedef unsigned short "
               "uint16_t;\ntypedef int int32_t; typedef unsigned int uint32_t;\ntypedef int "
               "intptr_t; typedef unsigned int uintptr_t;\n#endif\n";
    if (string_equal(name, "stddef.h"))
        return "#ifndef SH4CC_STDDEF\n#define SH4CC_STDDEF\n#define NULL ((void*)0)\ntypedef "
               "unsigned int size_t;\n#endif\n";
    return 0;
}
char *join_path(char *dir, int dir_length, char *name)
{
    char path[512];
    int n = 0;
    int i;
    for (i = 0; i < dir_length && n < 500; i++)
        path[n++] = dir[i];
    if (n && path[n - 1] != '/')
        path[n++] = '/';
    for (i = 0; name[i] && n < 511; i++)
        path[n++] = name[i];
    return intern_string(path, n);
}
/* Borland's file system ignores case: try the name as written, then upper- and lower-case. */
int open_source_any_case(char *path)
{
    char buffer[512];
    int n = string_length(path);
    int base = 0;
    int i;
    int mode;
    if (open_source(path))
        return 1;
    if (n > 500)
        return 0;
    for (i = 0; i < n; i++)
        if (path[i] == '/' || path[i] == '\\')
            base = i + 1;
    for (mode = 0; mode < 2; mode++) {
        for (i = 0; i < n; i++) {
            char c = path[i];
            if (i >= base) {
                if (mode == 0 && c >= 'a' && c <= 'z')
                    c -= 32;
                if (mode == 1 && c >= 'A' && c <= 'Z')
                    c += 32;
            }
            buffer[i] = c;
        }
        buffer[n] = 0;
        if (open_source(intern_string(buffer, n)))
            return 1;
    }
    return 0;
}
void handle_include(void)
{
    char name[256];
    int n = 0;
    int closing;
    int i;
    int slash = 0;
    char *path;
    char *text;
    int found = 0;
    while (*cursor == ' ' || *cursor == '\t')
        cursor++;
    closing = *cursor == '<' ? '>' : '"';
    cursor++;
    while (*cursor && *cursor != closing && n < 255)
        name[n++] = *cursor++;
    name[n] = 0;
    skip_line();
    if (closing == '"') {
        for (i = 0; file_name[i]; i++)
            if (file_name[i] == '/' || file_name[i] == '\\')
                slash = i + 1;
        path = join_path(file_name, slash, name);
        found = open_source_any_case(path);
    }
    for (i = 0; !found && i < include_dir_count; i++) {
        path = join_path(include_dirs[i], string_length(include_dirs[i]), name);
        found = open_source_any_case(path);
    }
    if (found)
        return;
    text = builtin_header(name);
    if (!text) {
        error_detail(name);
        compile_error(": include file not found (use -I)");
    }
    open_builtin(text, intern_string(name, n));
}
void handle_directive(void)
{
    char word[256];
    int negate;
    char *start;
    int i;
    read_word(word);
    if (string_equal(word, "include")) {
        handle_include();
        return;
    }
    if (string_equal(word, "define")) {
        char *name;
        char body[1024];
        char params[256];
        int n = 0;
        int np = -1;
        read_word(word);
        name = intern_string(word, string_length(word));
        if (*cursor == '(') {
            cursor++;
            np = 0;
            for (;;) {
                pp_space();
                if (*cursor == '\\' && (cursor[1] == '\n' || cursor[1] == '\r')) {
                    cursor += cursor[1] == '\n' ? 2 : 3;
                    line++;
                    continue;
                }
                if (*cursor == ')' || !*cursor || *cursor == '\n') {
                    if (*cursor == ')')
                        cursor++;
                    break;
                }
                if (*cursor == ',') {
                    params[np++] = *cursor++;
                    continue;
                }
                if (*cursor == '.') {
                    while (*cursor == '.')
                        cursor++;
                    continue;
                }
                read_word(params + np + 0 > params ? word : word);
                if (np + string_length(word) + 2 >= 255)
                    compile_error("macro parameters too long");
                for (i = 0; word[i]; i++)
                    params[np++] = word[i];
            }
            params[np] = 0;
        }
        while (*cursor == ' ' || *cursor == '\t')
            cursor++;
        for (;;) {
            refill();
            if (!*cursor || *cursor == '\n')
                break;
            if (*cursor == '\\' && (cursor[1] == '\n' || (cursor[1] == '\r' && cursor[2] == '\n'))) {
                cursor += cursor[1] == '\n' ? 2 : 3;
                line++;
                body[n++] = ' ';
                continue;
            }
            if (*cursor == '/' && cursor[1] == '/')
                break;
            if (*cursor == '/' && cursor[1] == '*') {
                cursor += 2;
                while (*cursor && !(*cursor == '*' && cursor[1] == '/')) {
                    if (*cursor == '\n')
                        line++;
                    cursor++;
                }
                if (*cursor)
                    cursor += 2;
                body[n++] = ' ';
                continue;
            }
            if (n >= 1020)
                compile_error("macro too long");
            if (*cursor != '\r')
                body[n++] = *cursor;
            cursor++;
        }
        while (n && (body[n - 1] == ' ' || body[n - 1] == '\t'))
            n--;
        define_macro(name, intern_string(body, n));
        if (np >= 0)
            macro_params[macro_count - 1] = intern_string(params, np);
    } else if (string_equal(word, "ifdef") || string_equal(word, "ifndef")) {
        negate = word[2] == 'n';
        read_word(word);
        if ((find_macro(word) >= 0) == negate)
            skip_conditional(1);
    } else if (string_equal(word, "if")) {
        if (!eval_condition())
            skip_conditional(1);
    } else if (string_equal(word, "else") || string_equal(word, "elif"))
        skip_conditional(0);
    else if (string_equal(word, "error"))
        compile_error("#error");
    else if (string_equal(word, "undef")) {
        int m;
        read_word(word);
        m = find_macro(word);
        if (m >= 0)
            macro_name[m] = "";
    } else if (!string_equal(word, "endif") && !string_equal(word, "pragma") &&
               !string_equal(word, "line") && word[0])
        compile_error("unsupported preprocessor directive");
    skip_line();
}
int digit_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return 99;
}
int read_char(void)
{
    int c = *cursor++;
    int value;
    int i;
    if (c != '\\')
        return c;
    c = *cursor++;
    if (c >= '0' && c <= '7') {
        value = c - '0';
        for (i = 0; i < 2 && *cursor >= '0' && *cursor <= '7'; i++)
            value = value * 8 + *cursor++ - '0';
        return value;
    }
    if (c == 'x') {
        value = 0;
        while (digit_value(*cursor) < 16)
            value = value * 16 + digit_value(*cursor++);
        return value;
    }
    if (c == 'n')
        return 10;
    if (c == 't')
        return 9;
    if (c == 'r')
        return 13;
    if (c == 'a')
        return 7;
    if (c == 'b')
        return 8;
    if (c == 'f')
        return 12;
    if (c == 'v')
        return 11;
    return c;
}
/* decimal float literal: mantissa digits as an integer, then a power of ten, in soft-float */
void read_float_literal(void)
{
    unsigned mantissa = 0;
    int digits = 0;
    int exponent = 0;
    int negative = 0;
    int value;
    unsigned ten = 0x41200000u;
    unsigned scale;
    while (*cursor >= '0' && *cursor <= '9') {
        if (digits < 9) {
            mantissa = mantissa * 10 + (*cursor - '0');
            if (mantissa)
                digits++;
        } else
            exponent++;
        cursor++;
    }
    if (*cursor == '.') {
        cursor++;
        while (*cursor >= '0' && *cursor <= '9') {
            if (digits < 9) {
                mantissa = mantissa * 10 + (*cursor - '0');
                if (mantissa)
                    digits++;
                exponent--;
            }
            cursor++;
        }
    }
    if (*cursor == 'e' || *cursor == 'E') {
        cursor++;
        if (*cursor == '-' || *cursor == '+')
            negative = *cursor++ == '-';
        value = 0;
        while (*cursor >= '0' && *cursor <= '9')
            value = value * 10 + *cursor++ - '0';
        exponent += negative ? -value : value;
    }
    if (*cursor == 'f' || *cursor == 'F' || *cursor == 'l' || *cursor == 'L')
        cursor++;
    scale = __utof(mantissa);
    if (exponent > 0) {
        if (exponent > 38)
            exponent = 38;
        while (exponent--)
            scale = __fmul(scale, ten);
    } else if (exponent < 0) {
        value = 0;
        negative = 0x3F800000;
        for (value = 0; value < -exponent && value < 45; value++)
            negative = __fmul(negative, ten);
        scale = __fdiv(scale, negative);
    }
    token_value = scale;
    token_kind = KNUM;
    token_unsigned = 0;
    token_float = 1;
    token_text[0] = 0;
}
void next_token(void)
{
    int c;
    token_serial++;
    int i;
    int length;
    int macro;
    char *p;
    for (;;) {
        refill();
        c = *cursor;
        if (!c) {
            if (input_depth > 1) {
                pop_input();
                continue;
            }
            token_kind = KEOF;
            token_text[0] = 0;
            return;
        }
        if (c == '\n') {
            if (!macro_depth)
                line++;
            cursor++;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            cursor++;
            continue;
        }
        if (c == '/' && cursor[1] == '/') {
            skip_line();
            continue;
        }
        if (c == '/' && cursor[1] == '*') {
            cursor += 2;
            for (;;) {
                refill();
                if (!*cursor || (*cursor == '*' && cursor[1] == '/'))
                    break;
                if (*cursor == '\n')
                    line++;
                cursor++;
            }
            if (*cursor)
                cursor += 2;
            continue;
        }
        if (c == '#') {
            cursor++;
            handle_directive();
            continue;
        }
        break;
    }
    token_length = 0;
    token_float = 0;
    if ((c >= '0' && c <= '9') || (c == '.' && cursor[1] >= '0' && cursor[1] <= '9')) {
        p = cursor;
        if (!(c == '0' && (cursor[1] == 'x' || cursor[1] == 'X'))) {
            while (*p >= '0' && *p <= '9')
                p++;
            if (*p == '.' || ((*p == 'e' || *p == 'E') &&
                              ((p[1] >= '0' && p[1] <= '9') || p[1] == '-' || p[1] == '+')))
                token_float = 1;
        }
        if (token_float) {
            read_float_literal();
            return;
        }
        int radix = 10;
        token_value = 0;
        token_unsigned = 0;
        token_kind = KNUM;
        if (c == '0') {
            radix = 8;
            cursor++;
            if (*cursor == 'x' || *cursor == 'X') {
                radix = 16;
                cursor++;
            }
        }
        while (digit_value(*cursor) < radix)
            token_value = token_value * radix + digit_value(*cursor++);
        while (*cursor == 'u' || *cursor == 'U' || *cursor == 'l' || *cursor == 'L') {
            if (*cursor == 'u' || *cursor == 'U')
                token_unsigned = 1;
            cursor++;
        }
        if (token_value < 0 && radix != 10)
            token_unsigned = 1;
        token_text[0] = 0;
        return;
    }
    if (is_identifier_char(c)) {
        while (is_identifier_char(*cursor) && token_length < 255)
            token_text[token_length++] = *cursor++;
        token_text[token_length] = 0;
        if (token_text[0] == '_' && token_text[1] == '_' && string_equal(token_text, "__LINE__")) {
            token_kind = KNUM;
            token_value = line;
            token_unsigned = 0;
            token_text[0] = 0;
            return;
        }
        if (token_text[0] == '_' && token_text[1] == '_' && string_equal(token_text, "__FILE__")) {
            for (token_length = 0; file_name[token_length] && token_length < 250; token_length++)
                token_text[token_length] = file_name[token_length];
            token_text[token_length] = 0;
            token_kind = KSTR;
            return;
        }
        macro = find_macro(token_text);
        if (macro >= 0 && macro_params[macro]) {
            if (expand_function_macro(macro)) {
                next_token();
                return;
            }
        } else if (macro >= 0) {
            push_input(macro_body[macro], 0);
            next_token();
            return;
        }
        token_kind = KID;
        return;
    }
    if (c == '\'') {
        cursor++;
        token_value = read_char();
        cursor++;
        token_kind = KNUM;
        token_unsigned = 0;
        token_text[0] = 0;
        return;
    }
    if (c == '"') {
        cursor++;
        while (*cursor && *cursor != '"') {
            if (token_length >= TOKEN_MAX - 1)
                compile_error("string too long");
            token_text[token_length++] = read_char();
        }
        cursor++;
        token_text[token_length] = 0;
        token_kind = KSTR;
        return;
    }
    token_kind = KPUNCT;
    for (i = 0; i < 22; i++) {
        p = punctuators[i];
        length = 0;
        while (p[length] && cursor[length] == p[length])
            length++;
        if (!p[length]) {
            for (i = 0; i < length; i++)
                token_text[i] = *cursor++;
            token_text[length] = 0;
            return;
        }
    }
    token_text[0] = *cursor++;
    token_text[1] = 0;
}
int token_is(char *s)
{
    return (token_kind == KPUNCT || token_kind == KID) && token_text[0] == s[0] &&
           string_equal(token_text, s);
}
int accept(char *s)
{
    if (token_is(s)) {
        next_token();
        return 1;
    }
    return 0;
}
void expect(char *s)
{
    if (!accept(s)) {
        error_detail("expected '");
        error_detail(s);
        error_detail("' before '");
        error_detail(token_text);
        error_detail("': ");
        compile_error("syntax error");
    }
}
/* ----- spooled sections ----- */
char spool_path_buffer[256];
char *spool_path(struct Spool *s)
{
    int n = 0;
    int i;
    while (output_path[n] && n < 250) {
        spool_path_buffer[n] = output_path[n];
        n++;
    }
    for (i = 0; s->suffix[i]; i++)
        spool_path_buffer[n++] = s->suffix[i];
    spool_path_buffer[n] = 0;
    return spool_path_buffer;
}
void spool_write(struct Spool *s, char *bytes, int n)
{
    if (s->fd < 0)
        s->fd = open(spool_path(s), OUTPUT_FLAGS, 420);
    if (s->fd < 0 || write(s->fd, bytes, n) != n)
        compile_error("cannot write a temporary file");
    s->flushed += n;
}
/* makes data[offset - flushed] valid; the window slides forward by halves */
int window_index(struct Spool *s, char *window, int capacity, int offset)
{
    int i;
    int half = capacity / 2;
    while (offset - s->flushed >= capacity) {
        spool_write(s, window, half);
        for (i = 0; i < half; i++) {
            window[i] = window[i + half];
            window[i + half] = 0;
        }
    }
    if (offset < s->flushed)
        compile_error("initializer designator reaches back too far");
    return offset - s->flushed;
}
void set_data(int offset, int value)
{
    data[window_index(&data_spool, data, DATA_MAX, offset)] = value;
}
void add_string_byte(int value)
{
    int i = window_index(&string_spool, strings, STRING_MAX, string_size);
    strings[i] = value;
    string_size++;
}
/* adjacent literals are concatenated into the string section; returns the offset */
int add_string_literal(int *length)
{
    int start = string_size;
    int i;
    while (token_kind == KSTR) {
        for (i = 0; i < token_length; i++)
            add_string_byte(token_text[i]);
        next_token();
    }
    add_string_byte(0);
    *length = string_size - start;
    while (string_size & 3)
        add_string_byte(0);
    return start;
}
void init_lexer(void)
{
    char **p = punctuators;
    int i = 0;
    p[i++] = "<<=";
    p[i++] = ">>=";
    p[i++] = "...";
    p[i++] = "->";
    p[i++] = "++";
    p[i++] = "--";
    p[i++] = "<<";
    p[i++] = ">>";
    p[i++] = "<=";
    p[i++] = ">=";
    p[i++] = "==";
    p[i++] = "!=";
    p[i++] = "&&";
    p[i++] = "||";
    p[i++] = "+=";
    p[i++] = "-=";
    p[i++] = "*=";
    p[i++] = "/=";
    p[i++] = "%=";
    p[i++] = "&=";
    p[i++] = "|=";
    p[i++] = "^=";
    data_spool.suffix = ".td";
    data_spool.fd = -1;
    string_spool.suffix = ".ts";
    string_spool.fd = -1;
    reloc_spool.suffix = ".tr";
    reloc_spool.fd = -1;
    define_macro("__SH4CC__", "1");
    define_macro("__FLAT__", "1");        /* flat memory model: Borland headers and samples test for it */
#ifdef SH4CC_LINUX_TARGET
    define_macro("__linux__", "1");
    define_macro("__sh__", "1");
#else
    define_macro("__NEPTUNE__", "1");
#endif
}
