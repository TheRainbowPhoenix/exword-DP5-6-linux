/* Share the VM between the native Java compiler and interpreter in one ELF. */
#include <string.h>
int sh4jc_main(int argc, char **argv);
int sh4jvm_main(int argc, char **argv);
int main(int argc, char **argv)
{
    const char *name = strrchr(argv[0], '/');
    name = name ? name + 1 : argv[0];
    if (!strcmp(name, "sh4jc") || !strcmp(name, "javac"))
        return sh4jc_main(argc, argv);
    return sh4jvm_main(argc, argv);
}
