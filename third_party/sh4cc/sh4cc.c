/* SH4CC: a self-hosting C-subset compiler for SuperH SH4AL-DSP (no FPU).
 *
 *   sh4cc file.c -o file.obj      then   shlink -o program.edl edlrt.obj file.obj
 *
 * Output: a relocatable big-endian ELF32 SH object.
 * ABI:    arguments in r4-r7 then on the stack, result in r0, r8-r14 callee saved.
 * Stages: lexer/preprocessor -> typed trees -> three-address IR -> register allocation -> SH4.
 */
#include "rt/host.h"
#include "rt/rsp.h"

#include "src/common.h"
#include "rt/softfp.c"
#include "src/lexer.c"
#include "src/types.c"
#include "src/expr.c"
#include "src/decl.c"
#include "asm/sh4enc.c"
#include "src/encode.c"
#include "src/irgen.c"
#include "src/regalloc.c"
#include "src/select.c"
#include "asm/elf.c"
#include "src/output.c"

/* diagnostics: -map prints "offset name" per function, -list prints .text as an ASMSH LIS file */
void print_number(int fd, unsigned int value, int width, int radix)
{
    char text[16];
    int i = 15;
    int digit;
    text[15] = 0;
    do {
        digit = value % radix;
        text[--i] = digit < 10 ? '0' + digit : 'A' + digit - 10;
        value /= radix;
    } while (value);
    while (15 - i < width)
        text[--i] = radix == 16 ? '0' : ' ';
    write(fd, text + i, string_length(text + i));
}
void print_to(int fd, char *s)
{
    write(fd, s, string_length(s));
}
void write_map(void)
{
    struct Sym *s;
    for (s = globals; s; s = s->next)
        if (s->kind == SFUNC && s->defined) {
            print_number(1, s->offset, 8, 16);
            print_to(1, " ");
            print_to(1, s->name);
            print_to(1, "\n");
        }
    print_to(2, "text ");
    print_number(2, code_pos, 0, 10);
    print_to(2, " rodata ");
    print_number(2, string_size, 0, 10);
    print_to(2, " data ");
    print_number(2, data_size, 0, 10);
    print_to(2, " bss ");
    print_number(2, bss_size, 0, 10);
    print_to(2, " bytes\n");
}
void write_listing(char *path)
{
    int fd;
    int i;
    int word;
    fd = open(path, OUTPUT_FLAGS, 420);
    if (fd < 0)
        compile_error("cannot write listing");
    print_to(fd, "ASMSH-PY LISTING\n\n");
    for (i = 0; i < code_pos; i += 2) {
        word = get16(i);
        print_number(fd, i / 2 + 1, 5, 10);
        print_to(fd, " ");
        print_number(fd, i, 8, 16);
        print_to(fd, " ");
        print_number(fd, word, 4, 16);
        print_to(fd, " ");
        print_number(fd, i / 2 + 1, 5, 10);
        print_to(fd, " .word 0x");
        print_number(fd, word, 4, 16);
        print_to(fd, "\n");
    }
    close(fd);
}
static int tool_main(int argc, char **argv)
{
    int i;
    char *input = 0;
    char *output = 0;
    char *arg;
    char *listing = 0;
    int map = 0;
    init_types();
    init_lexer();
#ifdef SH4CC_LINUX_TARGET
    include_dirs[include_dir_count++] = "/include";
#elif defined(__SH4CC__)
    include_dirs[include_dir_count++] = "\\TC\\INCLUDE"; /* Neptune: headers live in \TC\INCLUDE */
#endif
    for (i = 1; i < argc; i++) {
        arg = argv[i];
        if (string_equal(arg, "-o") && i + 1 < argc)
            output = argv[++i];
        else if (string_equal(arg, "-map"))
            map = 1;
        else if (arg[0] == '-' && arg[1] == 'D') {
            /* -Dname or -Dname=value */
            char *spec = arg[2] ? arg + 2 : argv[++i];
            int n = 0;
            while (spec[n] && spec[n] != '=')
                n++;
            define_macro(intern_string(spec, n), spec[n] ? intern_string(spec + n + 1, string_length(spec + n + 1)) : "1");
        } else if (string_equal(arg, "-list") && i + 1 < argc)
            listing = argv[++i];
        else if (arg[0] == '-' && arg[1] == 'I') {
            if (include_dir_count >= 16)
                compile_error("too many -I options");
            include_dirs[include_dir_count++] = arg[2] ? arg + 2 : argv[++i];
        } else if (arg[0] == '-' && arg[1] != 'c') {
            error_detail(arg);
            compile_error(": unknown option");
        } else if (arg[0] != '-')
            input = arg;
    }
    if (!input || !output) {
        print_text("usage: sh4cc [-I dir] [-map] [-list file.lis] input.c -o output.obj\n");
        return 2;
    }
    output_path = output;
    if (!open_source(input)) {
        print_text("cannot open ");
        print_text(input);
        print_text("\n");
        return 1;
    }
    compile_unit();
    write_object(output);
    if (listing)
        write_listing(listing);
    if (map)
        write_map();
    return 0;
}

int main(int argc, char **argv)
{
    argv = rsp_expand(argc, argv);
    return tool_main(rsp_count, argv);
}
