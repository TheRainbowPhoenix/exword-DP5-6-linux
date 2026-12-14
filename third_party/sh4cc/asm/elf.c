/* Big-endian ELF32 helpers and buffered output, shared by sh4cc, asmsh_lite and shlink. */
enum { ELF_REL = 1, ELF_EXEC = 2, ELF_SH = 42 };
enum {
    SHT_PROGBITS = 1,
    SHT_SYMTAB = 2,
    SHT_STRTAB = 3,
    SHT_RELA = 4,
    SHT_NOBITS = 8,
    SHT_REL = 9
};
enum { SHF_WRITE = 1, SHF_ALLOC = 2, SHF_EXECINSTR = 4, SHF_INFO_LINK = 64 };
enum { R_SH_DIR32 = 1, R_SH_REL32 = 2 };

#define ELF_BUFFER 1024
char elf_buffer[ELF_BUFFER];
int elf_fd;
int elf_fill;
int elf_position;
int elf_failed;

void elf_flush(void)
{
    if (elf_fill && write(elf_fd, elf_buffer, elf_fill) != elf_fill)
        elf_failed = 1;
    elf_fill = 0;
}
int elf_open(char *path)
{
    elf_fd = open(path, OUTPUT_FLAGS, 420);
    elf_fill = 0;
    elf_position = 0;
    elf_failed = 0;
    return elf_fd >= 0;
}
int elf_close(void)
{
    elf_flush();
    if (close(elf_fd) < 0)
        elf_failed = 1;
    return !elf_failed;
}
void elf_byte(int v)
{
    elf_buffer[elf_fill++] = v;
    elf_position++;
    if (elf_fill == ELF_BUFFER)
        elf_flush();
}
void elf_half(int v)
{
    elf_byte((v >> 8) & 255);
    elf_byte(v & 255);
}
void elf_word(int v)
{
    elf_half((v >> 16) & 65535);
    elf_half(v & 65535);
}
void elf_bytes(char *p, int n)
{
    int i;
    for (i = 0; i < n; i++)
        elf_byte(p[i]);
}
void elf_pad(int offset)
{
    while (elf_position < offset)
        elf_byte(0);
}

int elf_exec_flags = 9;

void elf_header(int type, int entry, int phoff, int phnum, int shoff, int shnum, int names)
{
    int i;
    elf_byte(127);
    elf_byte('E');
    elf_byte('L');
    elf_byte('F');
    elf_byte(1);
    elf_byte(2);
    elf_byte(1);
    for (i = 7; i < 16; i++)
        elf_byte(0);
    elf_half(type);
    elf_half(ELF_SH);
    elf_word(1);
    elf_word(entry);
    elf_word(phoff);
    elf_word(shoff);
    elf_word(type == ELF_EXEC ? elf_exec_flags : 0); /* e_flags: SH4 for executables */
    elf_half(52);
    elf_half(phnum ? 32 : 0);
    elf_half(phnum);
    elf_half(40);
    elf_half(shnum);
    elf_half(names);
}
void elf_section(int name, int type, int flags, int address, int offset, int size, int link,
                 int info, int align, int entsize)
{
    elf_word(name);
    elf_word(type);
    elf_word(flags);
    elf_word(address);
    elf_word(offset);
    elf_word(size);
    elf_word(link);
    elf_word(info);
    elf_word(align);
    elf_word(entsize);
}
void elf_symbol(int name, int value, int size, int info, int section)
{
    elf_word(name);
    elf_word(value);
    elf_word(size);
    elf_byte(info);
    elf_byte(0);
    elf_half(section);
}
void elf_rela(int offset, int symbol, int type, int addend)
{
    elf_word(offset);
    elf_word((symbol << 8) | type);
    elf_word(addend);
}
