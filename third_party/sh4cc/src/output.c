/* Writes the translation unit as a relocatable ELF32 SH object (big-endian).
 * C names get a leading underscore. Addends are stored in the section (GNU SH style). */
enum {
    SECTION_TEXT = 1,
    SECTION_RELA_TEXT,
    SECTION_RODATA,
    SECTION_DATA,
    SECTION_RELA_DATA,
    SECTION_BSS,
    SECTION_SYMTAB,
    SECTION_STRTAB,
    SECTION_NAMES,
    SECTION_COUNT
};
/* local symbols 1..4 stand for the four content sections */
enum { SYMBOL_TEXT = 1, SYMBOL_RODATA, SYMBOL_DATA, SYMBOL_BSS, SYMBOL_FIRST };

int needs_symbol(struct Sym *s)
{
    if (s->kind == SFUNC)
        return s->defined || s->uses;
    if (s->kind != SGLOBAL)
        return 0;
    return s->defined || !s->value || s->uses;
}
int is_local_symbol(struct Sym *s)
{
    return s->is_static && (s->kind == SFUNC ? s->defined : !s->value);
}
int symbol_section(struct Sym *s)
{
    if (s->kind == SFUNC)
        return s->defined ? SECTION_TEXT : 0;
    if (s->defined)
        return SECTION_DATA;
    return s->value ? 0 : SECTION_BSS;
}
int section_symbol(int kind)
{
    if (kind == REL_TEXT)
        return SYMBOL_TEXT;
    if (kind == REL_STRING)
        return SYMBOL_RODATA;
    if (kind == REL_DATA)
        return SYMBOL_DATA;
    return SYMBOL_BSS;
}
int record_word(char *p)
{
    return ((p[0] & 255) << 24) | ((p[1] & 255) << 16) | ((p[2] & 255) << 8) | (p[3] & 255);
}
void write_text_relocations(void)
{
    int i;
    /* the addend is already in the section contents */
    for (i = 0; i < fixup_count; i++)
        elf_rela(fixup_pos[i],
                 fixup_kind[i] == REL_SYMBOL ? fixup_symbol[i]->index
                                             : section_symbol(fixup_kind[i]),
                 R_SH_DIR32, 0);
}
void write_data_record(char *p)
{
    int kind = record_word(p + 4);
    elf_rela(record_word(p),
             kind == REL_SYMBOL ? symbols[record_word(p + 8)].index : section_symbol(kind),
             R_SH_DIR32, 0);
}
/* copies a temporary file into the object, in chunks of whole relocation records */
void copy_spool(struct Spool *s, int relocations)
{
    char chunk[384];
    int fd;
    int n;
    int got;
    int want;
    int i;
    int left = s->flushed;
    if (s->fd < 0)
        return;
    close(s->fd);
    fd = open(spool_path(s), 0, 0);
    if (fd < 0)
        compile_error("cannot reread a temporary file");
    while (left > 0) {
        want = left < 384 ? left : 384;
        for (n = 0; n < want; n += got) {
            got = read(fd, chunk + n, want - n);
            if (got <= 0)
                compile_error("temporary file truncated");
        }
        if (relocations)
            for (i = 0; i < n; i += 12)
                write_data_record(chunk + i);
        else
            elf_bytes(chunk, n);
        left -= n;
    }
    close(fd);
    unlink(spool_path(s));
    s->fd = -1;
}
void write_section(struct Spool *s, char *window, int capacity, int size)
{
    int rest = size - s->flushed;
    int start = elf_position;
    copy_spool(s, 0);
    elf_bytes(window, rest < capacity ? rest : capacity);
    elf_pad(start + size);
}
void write_data_relocations(void)
{
    int i;
    int rest = reloc_count % RELOC_BUFFER;
    if (!rest && reloc_count)
        rest = RELOC_BUFFER;
    copy_spool(&reloc_spool, 1);
    for (i = 0; i < rest; i++)
        write_data_record(reloc_records + 12 * i);
}
void write_object(char *path)
{
    struct Sym *s;
    int i;
    int pass;
    int count;
    int names;
    int first_global;
    int offset;
    int j;
    int text_at;
    int rela_text_at;
    int rodata_at;
    int data_at;
    int rela_data_at;
    int symtab_at;
    int strtab_at;
    int shstr_at;
    int shoff;
    char *section_names;
    while (code_pos & 3)
        emit_nop();
    data_size = align_up(data_size, 4);
    while (string_size & 3)
        add_string_byte(0);
    /* uninitialized named objects are placed after the static locals */
    for (s = globals; s; s = s->next)
        if (needs_symbol(s) && s->kind == SGLOBAL && !s->defined && !s->value) {
            bss_size = align_up(bss_size, 4);
            s->offset = bss_size;
            bss_size += s->type->size;
        }
    bss_size = align_up(bss_size, 4);
    /* number the symbols: locals first, as ELF requires */
    count = SYMBOL_FIRST;
    names = 1;
    first_global = SYMBOL_FIRST;
    for (pass = 0; pass < 2; pass++) {
        for (s = globals; s; s = s->next)
            if (needs_symbol(s) && is_local_symbol(s) != pass) {
                s->index = count++;
                names += string_length(s->name) + 2;
            }
        if (!pass)
            first_global = count;
    }
    /* ".data" shares the tail of ".rela.data" and ".text" of ".rela.text" */
    section_names = "\0.rela.text\0.rodata\0.rela.data\0.bss\0.symtab\0.strtab\0.shstrtab";
    text_at = 52;
    rela_text_at = text_at + code_pos;
    rodata_at = rela_text_at + 12 * fixup_count;
    data_at = rodata_at + string_size;
    rela_data_at = data_at + data_size;
    symtab_at = rela_data_at + 12 * reloc_count;
    strtab_at = symtab_at + 16 * count;
    shstr_at = strtab_at + names;
    shoff = align_up(shstr_at + 62, 4);
    if (!elf_open(path))
        compile_error("cannot open output");
    elf_header(ELF_REL, 0, 0, 0, shoff, SECTION_COUNT, SECTION_NAMES);
    elf_bytes((char *)code, code_pos);
    write_text_relocations();
    write_section(&string_spool, strings, STRING_MAX, string_size);
    write_section(&data_spool, data, DATA_MAX, data_size);
    write_data_relocations();
    elf_symbol(0, 0, 0, 0, 0);
    elf_symbol(0, 0, 0, 3, SECTION_TEXT);
    elf_symbol(0, 0, 0, 3, SECTION_RODATA);
    elf_symbol(0, 0, 0, 3, SECTION_DATA);
    elf_symbol(0, 0, 0, 3, SECTION_BSS);
    offset = 1;
    for (pass = 0; pass < 2; pass++)
        for (s = globals; s; s = s->next)
            if (needs_symbol(s) && is_local_symbol(s) != pass) {
                j = symbol_section(s);
                elf_symbol(offset, j ? s->offset : 0, s->kind == SGLOBAL ? s->type->size : 0,
                           (pass ? 16 : 0) + (s->kind == SFUNC ? 2 : 1), j);
                offset += string_length(s->name) + 2;
            }
    elf_byte(0);
    for (pass = 0; pass < 2; pass++)
        for (s = globals; s; s = s->next)
            if (needs_symbol(s) && is_local_symbol(s) != pass) {
                elf_byte('_');
                elf_bytes(s->name, string_length(s->name) + 1);
            }
    elf_bytes(section_names, 62);
    elf_pad(shoff);
    elf_section(0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    elf_section(6, SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, 0, text_at, code_pos, 0, 0, 4, 0);
    elf_section(1, SHT_RELA, SHF_INFO_LINK, 0, rela_text_at, 12 * fixup_count, SECTION_SYMTAB,
                SECTION_TEXT, 4, 12);
    elf_section(12, SHT_PROGBITS, SHF_ALLOC, 0, rodata_at, string_size, 0, 0, 4, 0);
    elf_section(25, SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, 0, data_at, data_size, 0, 0, 4, 0);
    elf_section(20, SHT_RELA, SHF_INFO_LINK, 0, rela_data_at, 12 * reloc_count, SECTION_SYMTAB,
                SECTION_DATA, 4, 12);
    elf_section(31, SHT_NOBITS, SHF_ALLOC | SHF_WRITE, 0, symtab_at, bss_size, 0, 0, 4, 0);
    elf_section(36, SHT_SYMTAB, 0, 0, symtab_at, 16 * count, SECTION_STRTAB, first_global, 4, 16);
    elf_section(44, SHT_STRTAB, 0, 0, strtab_at, names, 0, 0, 1, 0);
    elf_section(52, SHT_STRTAB, 0, 0, shstr_at, 62, 0, 0, 1, 0);
    if (!elf_close())
        compile_error("cannot write output");
}
void compile_unit(void)
{
    signed_div = new_global_symbol("__sdiv", SFUNC, type_int);
    unsigned_div = new_global_symbol("__udiv", SFUNC, type_int);
    next_token();
    for (int pg = -1; token_kind != KEOF; need_progress(&pg))
        parse_toplevel();
    file_name = 0;
    line = 0;
    /* divide helpers are private to the object and only present when used */
    if (signed_div->uses) {
        signed_div->offset = code_pos;
        signed_div->defined = 1;
        signed_div->is_static = 1;
        signed_div->next = globals;
        globals = signed_div;
        emit_divide_helper(0);
    }
    if (unsigned_div->uses) {
        unsigned_div->offset = code_pos;
        unsigned_div->defined = 1;
        unsigned_div->is_static = 1;
        unsigned_div->next = globals;
        globals = unsigned_div;
        emit_divide_helper(1);
    }
}
