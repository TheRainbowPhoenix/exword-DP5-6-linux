/* shlink: a small static linker for SH4 ELF32 big-endian objects, small enough to run on device.
 *
 *   shlink [-f edl|bin|exe|linux] [-e symbol] [-base address] [-map] [-M mapfile] -o output input.obj ...
 *
 * -f edl (default): Edelweiss payload. A static ELF executable with .edl.reloc and the
 *      relocation sections, so the loader can move it into its arena.
 * -f exe: SH4 big-endian PE for NTOS (headers little-endian, code and data big-endian), with
 *         base relocations; entry _ntos_entry (rt/ntrt.c) or else _main.
 * -f bin: flat image with bss included as zeros, entered at offset 0 (host simulator).
 * Understands R_SH_DIR32 and R_SH_REL32; common symbols go to bss.
 */
#include "rt/host.h"
#include "rt/rsp.h"
#include "asm/elf.c"

#define ARENA_MAX 786432 /* all input files */
#define OBJECT_MAX 32
#define GLOBAL_MAX 2048
#define EDL_ORIGIN 0x8C700000
#define EDL_LENGTH 0x000F0000
#define PE_IMAGE_BASE 0x00400000
#define PE_FIRST_SECTION 0x200
#define PE_IMAGE_WARN 0x000EA000 /* what the NTOS EX-word arena leaves for one image */
#define SHN_ABSOLUTE 0xFFF1
#define SHN_COMMON_BLOCK 0xFFF2

char arena[ARENA_MAX];
int arena_used;
char *objects[OBJECT_MAX];
char *object_names[OBJECT_MAX];
int object_count;
char *global_name[GLOBAL_MAX];
char global_lib[GLOBAL_MAX]; /* defined by a -l library object: a program's own definition wins */
char object_lib[OBJECT_MAX];
char *global_entry[GLOBAL_MAX];
int global_count;
int pe;
int linux_output;
int *sites;
int site_count;
int site_capacity;
int base;
int text_end;
int data_start;
int data_end;
int image_end;
int stub;

void say(char *s)
{
    int n = 0;
    while (s[n])
        n++;
    write(diag_fd, s, n);
}
void fail(char *message, char *detail)
{
    say("shlink: ");
    say(message);
    if (detail) {
        say(": ");
        say(detail);
    }
    say("\n");
    exit(1);
}
int same(char *a, char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
int get_half(char *p)
{
    return ((p[0] & 255) << 8) | (p[1] & 255);
}
int get_word(char *p)
{
    return (get_half(p) << 16) | get_half(p + 2);
}
void set_half(char *p, int v)
{
    p[0] = v >> 8;
    p[1] = v;
}
void set_word(char *p, int v)
{
    set_half(p, v >> 16);
    set_half(p + 2, v);
}
int round_up(int v, int a)
{
    if (a < 2)
        return v;
    return (v + a - 1) & ~(a - 1);
}

/* section header i of an object, and its fields */
char *section_header(char *object, int i)
{
    return object + get_word(object + 32) + 40 * i;
}
int section_count(char *object)
{
    return get_half(object + 48);
}

void load_object(char *path)
{
    int fd;
    int n;
    char *p;
    int start;
    int size;
    if (object_count >= OBJECT_MAX)
        fail("too many objects", 0);
    arena_used = round_up(arena_used, 4);
    start = arena_used;
    fd = open(path, 0, 0);
    if (fd < 0)
        fail("cannot open", path);
    while (arena_used < ARENA_MAX && (n = read(fd, arena + arena_used, ARENA_MAX - arena_used)) > 0)
        arena_used += n;
    close(fd);
    if (arena_used >= ARENA_MAX)
        fail("input too large", path);
    p = arena + start;
    size = arena_used - start;
    if (size < 52 || p[0] != 127 || p[1] != 'E' || p[4] != 1 || p[5] != 2 ||
        get_half(p + 16) != ELF_REL || get_half(p + 18) != ELF_SH)
        fail("not a big-endian SH ELF object", path);
    if (get_half(p + 46) != 40 || get_word(p + 32) < 0 ||
        get_word(p + 32) + 40 * get_half(p + 48) > size)
        fail("damaged object", path);
    objects[object_count] = p;
    object_names[object_count++] = path;
}
/* 0 text, 1 read-only, 2 data, 3 bss, -1 not loaded */
int section_class(char *header)
{
    int type = get_word(header + 4);
    int flags = get_word(header + 8);
    if (!(flags & SHF_ALLOC))
        return -1;
    if (type == SHT_NOBITS)
        return 3;
    if (flags & SHF_EXECINSTR)
        return 0;
    return flags & SHF_WRITE ? 2 : 1;
}
/* symbol table of an object: returns the number of symbols */
char *symbol_table;
char *symbol_names;
int find_symbol_table(char *object)
{
    int i;
    char *h;
    for (i = 0; i < section_count(object); i++) {
        h = section_header(object, i);
        if (get_word(h + 4) == SHT_SYMTAB) {
            symbol_table = object + get_word(h + 16);
            symbol_names = object + get_word(section_header(object, get_word(h + 24)) + 16);
            return get_word(h + 20) / 16;
        }
    }
    return 0;
}
int find_global(char *name)
{
    int i;
    for (i = 0; i < global_count; i++)
        if (global_name[i][0] == name[0] && same(global_name[i], name))
            return i;
    return -1;
}
/* assigns an address to every loaded section (kept in its sh_addr field) */
void layout(void)
{
    int address = base + stub;
    int cls;
    int o;
    int i;
    char *h;
    int align;
    for (cls = 0; cls < 4; cls++) {
        if (cls == 2) {
            address = round_up(address, 4);
            text_end = address;
            if (pe)
                address = round_up(address, PE_FIRST_SECTION);
            if (linux_output)
                address = round_up(address, 4096);
            data_start = address;
        }
        if (cls == 3) {
            address = round_up(address, 4);
            data_end = address;
        }
        for (o = 0; o < object_count; o++)
            for (i = 0; i < section_count(objects[o]); i++) {
                h = section_header(objects[o], i);
                if (section_class(h) != cls)
                    continue;
                align = get_word(h + 32);
                address = round_up(address, align);
                set_word(h + 12, address);
                address += get_word(h + 20);
            }
    }
    image_end = round_up(address, 4);
}
/* collects definitions, then rewrites every symbol to its final address */
void resolve_symbols(void)
{
    int o;
    int i;
    int n;
    char *s;
    int section;
    int bind;
    int g;
    int size;
    for (o = 0; o < object_count; o++) {
        n = find_symbol_table(objects[o]);
        for (i = 1; i < n; i++) {
            s = symbol_table + 16 * i;
            section = get_half(s + 14);
            bind = (s[12] & 255) >> 4;
            if (section == SHN_COMMON_BLOCK)
                continue;
            if (section && section != SHN_ABSOLUTE) {
                if (section >= section_count(objects[o]))
                    fail("damaged symbol table", object_names[o]);
                set_word(s + 4,
                         get_word(s + 4) + get_word(section_header(objects[o], section) + 12));
            }
            if (!section || !bind)
                continue;
            g = find_global(symbol_names + get_word(s));
            if (g >= 0) {
                if (bind == 2 || object_lib[o])
                    continue;
                if (global_lib[g]) {
                    global_entry[g] = s;
                    global_lib[g] = 0;
                    continue;
                }
                fail("symbol defined twice", symbol_names + get_word(s));
            }
            if (global_count >= GLOBAL_MAX)
                fail("too many symbols", 0);
            global_name[global_count] = symbol_names + get_word(s);
            global_lib[global_count] = object_lib[o];
            global_entry[global_count++] = s;
        }
    }
    /* common blocks without a real definition get space after bss */
    for (o = 0; o < object_count; o++) {
        n = find_symbol_table(objects[o]);
        for (i = 1; i < n; i++) {
            s = symbol_table + 16 * i;
            if (get_half(s + 14) != SHN_COMMON_BLOCK ||
                find_global(symbol_names + get_word(s)) >= 0)
                continue;
            size = get_word(s + 8);
            image_end = round_up(image_end, get_word(s + 4));
            set_word(s + 4, image_end);
            image_end = round_up(image_end + size, 4);
            set_half(s + 14, 1);
            if (global_count >= GLOBAL_MAX)
                fail("too many symbols", 0);
            global_name[global_count] = symbol_names + get_word(s);
            global_entry[global_count++] = s;
        }
    }
    /* references copy the definition */
    for (o = 0; o < object_count; o++) {
        n = find_symbol_table(objects[o]);
        for (i = 1; i < n; i++) {
            s = symbol_table + 16 * i;
            section = get_half(s + 14);
            if (section && section != SHN_COMMON_BLOCK)
                continue;
            g = find_global(symbol_names + get_word(s));
            if (g < 0)
                fail("undefined symbol", symbol_names + get_word(s));
            set_word(s + 4, get_word(global_entry[g] + 4));
            set_half(s + 14, get_half(global_entry[g] + 14) == SHN_ABSOLUTE ? SHN_ABSOLUTE : 1);
        }
    }
}
/* Walks every relocation of one loaded section class group.
 * mode 0: apply; mode 1: count those the loader must adjust; mode 2: write them out.
 * data_places selects relocations located in data instead of in text. */
int walk_relocations(int mode, int data_places)
{
    int o;
    int i;
    int j;
    int count;
    int total = 0;
    char *h;
    char *target;
    char *r;
    char *s;
    char *place;
    int type;
    int offset;
    int address;
    int value;
    int info;
    int symbols;
    int cls;
    int section;
    int section_index;
    int section_value;
    for (o = 0; o < object_count; o++) {
        symbols = find_symbol_table(objects[o]);
        for (i = 0; i < section_count(objects[o]); i++) {
            h = section_header(objects[o], i);
            type = get_word(h + 4);
            if (type == SHT_REL)
                fail("REL sections are not supported", object_names[o]);
            if (type != SHT_RELA)
                continue;
            target = section_header(objects[o], get_word(h + 28));
            cls = section_class(target);
            if (cls < 0 || cls == 3)
                continue;
            if (mode && (cls == 2) != data_places)
                continue;
            count = get_word(h + 20) / 12;
            for (j = 0; j < count; j++) {
                r = objects[o] + get_word(h + 16) + 12 * j;
                offset = get_word(r);
                info = get_word(r + 4);
                type = info & 255;
                if (!type)
                    continue;
                if (type != R_SH_DIR32 && type != R_SH_REL32)
                    fail("unsupported relocation type", object_names[o]);
                if ((info >> 8 & 0xFFFFFF) >= symbols || offset < 0 ||
                    offset + 4 > get_word(target + 20))
                    fail("damaged relocation", object_names[o]);
                s = symbol_table + 16 * (info >> 8 & 0xFFFFFF);
                place = objects[o] + get_word(target + 16) + offset;
                address = get_word(target + 12) + offset;
                section = get_half(s + 14);
                if (!mode) {
                    value = get_word(place) + get_word(s + 4) + get_word(r + 8);
                    if (type == R_SH_REL32)
                        value -= address;
                    set_word(place, value);
                    continue;
                }
                /* PC-relative and absolute targets survive being moved */
                if (type != R_SH_DIR32 || section == SHN_ABSOLUTE)
                    continue;
                if (address & 3)
                    fail("misaligned relocation", object_names[o]);
                total++;
                if (mode == 3) {
                    if (site_count >= site_capacity)
                        fail("too many relocations", object_names[o]);
                    sites[site_count++] = address;
                }
                if (mode == 2) {
                    value = get_word(place);
                    section_index = 1;
                    section_value = base;
                    if (get_word(s + 4) - data_end >= 0) {
                        section_index = 3;
                        section_value = data_end;
                    } else if (get_word(s + 4) - data_start >= 0) {
                        section_index = 2;
                        section_value = data_start;
                    }
                    if (value - base < 0 || value - image_end > 0)
                        fail("pointer constant outside the image", object_names[o]);
                    elf_rela(address, section_index, R_SH_DIR32, value - section_value);
                }
            }
        }
    }
    return total;
}
/* the contents of text (cls 0,1) or data (cls 2) in address order */
void write_contents(int from_class, int to_class, int file_base)
{
    int cls;
    int o;
    int i;
    char *h;
    for (cls = from_class; cls <= to_class; cls++)
        for (o = 0; o < object_count; o++)
            for (i = 0; i < section_count(objects[o]); i++) {
                h = section_header(objects[o], i);
                if (section_class(h) != cls)
                    continue;
                elf_pad(file_base + get_word(h + 12) - base);
                elf_bytes(objects[o] + get_word(h + 16), get_word(h + 20));
            }
}
void write_edl(int entry)
{
    int text_count;
    int data_count;
    int text_size;
    int data_size;
    int file_data_end;
    int rela_text;
    int rela_data;
    int symtab;
    int strtab;
    int marker;
    int names;
    int shoff;
    char *section_names;
    /* .text .data .bss .rela.text .rela.data .symtab .strtab .edl.reloc .shstrtab */
    section_names = "\0.rela.text\0.rela.data\0.bss\0.symtab\0.strtab\0.edl.reloc\0.shstrtab";
    text_count = walk_relocations(1, 0);
    data_count = walk_relocations(1, 1);
    if (!(text_count + data_count))
        fail("an EDL needs at least one relocation", 0);
    if (text_count + data_count > 65536)
        fail("too many relocations", 0);
    text_size = data_start - base;
    data_size = data_end - data_start;
    file_data_end = 96 + text_size + data_size;
    rela_text = file_data_end;
    rela_data = rela_text + 12 * text_count;
    symtab = rela_data + 12 * data_count;
    strtab = symtab + 64;
    marker = strtab + 4;
    names = marker + 12;
    shoff = round_up(names + 65, 4);
    elf_header(ELF_EXEC, entry, 52, 1, shoff, 10, 9);
    elf_word(1);
    elf_word(96);
    elf_word(base);
    elf_word(base);
    elf_word(text_size + data_size);
    elf_word(image_end - base);
    elf_word(7);
    elf_word(4);
    elf_pad(96);
    write_contents(0, 1, 96);
    elf_pad(96 + text_size);
    write_contents(2, 2, 96);
    elf_pad(file_data_end);
    walk_relocations(2, 0);
    walk_relocations(2, 1);
    elf_symbol(0, 0, 0, 0, 0);
    elf_symbol(0, base, 0, 3, 1);
    elf_symbol(0, data_start, 0, 3, 2);
    elf_symbol(0, data_end, 0, 3, 3);
    elf_word(0);
    elf_word(0x45445231);
    elf_word(base);
    elf_word(EDL_LENGTH);
    elf_bytes(section_names, 65);
    elf_pad(shoff);
    elf_section(0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    elf_section(6, SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, base, 96, text_size, 0, 0, 4, 0);
    elf_section(17, SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, data_start, 96 + text_size, data_size, 0,
                0, 4, 0);
    elf_section(23, SHT_NOBITS, SHF_ALLOC | SHF_WRITE, data_end, file_data_end,
                image_end - data_end, 0, 0, 4, 0);
    elf_section(1, SHT_RELA, SHF_INFO_LINK, 0, rela_text, 12 * text_count, 6, 1, 4, 12);
    elf_section(12, SHT_RELA, SHF_INFO_LINK, 0, rela_data, 12 * data_count, 6, 2, 4, 12);
    elf_section(28, SHT_SYMTAB, 0, 0, symtab, 64, 7, 4, 4, 16);
    elf_section(36, SHT_STRTAB, 0, 0, strtab, 1, 0, 0, 1, 0);
    elf_section(44, SHT_PROGBITS, 0, 0, marker, 12, 0, 0, 4, 0);
    elf_section(55, SHT_STRTAB, 0, 0, names, 65, 0, 0, 1, 0);
}
/* Native Linux ET_EXEC: page-aligned RX text and RW data/bss. The ELF
 * header is mapped at base-4096, so AT_PHDR is valid. No EDL metadata. */
void linux_segment(int offset, int address, int filesz, int memsz, int flags)
{
    elf_word(1); /* PT_LOAD */
    elf_word(offset);
    elf_word(address);
    elf_word(address);
    elf_word(filesz);
    elf_word(memsz);
    elf_word(flags);
    elf_word(4096);
}
void write_linux(int entry)
{
    int rw_offset = 4096 + data_start - base;
    int have_rw = image_end > data_start;
    elf_exec_flags = 0x11; /* EF_SH4A_NOFPU */
    elf_header(ELF_EXEC, entry, 52, 1 + have_rw, 0, 0, 0);
    linux_segment(0, base - 4096, 4096 + text_end - base,
                  4096 + text_end - base, 5);
    if (have_rw)
        linux_segment(rw_offset, data_start, data_end - data_start,
                      image_end - data_start, 6);
    elf_pad(4096);
    write_contents(0, 1, 4096);
    elf_pad(4096 + text_end - base);
    if (have_rw) {
        elf_pad(rw_offset);
        write_contents(2, 2, 4096);
        elf_pad(4096 + data_end - base);
    }
}
void write_flat(int entry)
{
    elf_half(0xD001);
    elf_half(0x402B);
    elf_half(0x0009);
    elf_half(0x0009);
    elf_word(entry);
    write_contents(0, 2, 0);
    elf_pad(image_end - base);
}
/* ---- PE output: every header field is little-endian ---- */
void le16(int v)
{
    elf_byte(v & 255);
    elf_byte((v >> 8) & 255);
}
void le32(int v)
{
    le16(v & 65535);
    le16((v >> 16) & 65535);
}
void set_le32(char *p, int v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}
void sort_sites(void)
{
    int gap;
    int i;
    int j;
    int v;
    for (gap = site_count / 2; gap > 0; gap = gap / 2)
        for (i = gap; i < site_count; i++) {
            v = sites[i];
            for (j = i; j >= gap && sites[j - gap] - v > 0; j -= gap)
                sites[j] = sites[j - gap];
            sites[j] = v;
        }
}
/* the .reloc blocks, one per 4 KB page: returns their size, writes them when emit is set */
int pe_relocations(int emit)
{
    int i;
    int j;
    int page;
    int count;
    int size;
    int total = 0;
    for (i = 0; i < site_count; i = j) {
        page = (sites[i] - PE_IMAGE_BASE) & ~4095;
        for (j = i; j < site_count && ((sites[j] - PE_IMAGE_BASE) & ~4095) == page; j++)
            ;
        count = j - i;
        size = 8 + 2 * (count + (count & 1));
        total += size;
        if (!emit)
            continue;
        le32(page);
        le32(size);
        for (count = i; count < j; count++)
            le16(0x3000 | ((sites[count] - PE_IMAGE_BASE) & 4095));
        if ((j - i) & 1)
            le16(0);
    }
    if (!site_count) {
        total = 8;
        if (emit) {
            le32(0);
            le32(8);
        }
    }
    return total;
}
void pe_section(char *name, int vsize, int rva, int raw_size, int raw_offset, int flags)
{
    int i = 0;
    while (i < 8 && name[i]) {
        elf_byte(name[i]);
        i++;
    }
    while (i < 8) {
        elf_byte(0);
        i++;
    }
    le32(vsize);
    le32(rva);
    le32(raw_size);
    le32(raw_offset);
    le32(0);
    le32(0);
    le32(0);
    le32(flags);
}
/* the EX-word loader refuses images holding the address of the CP400 API window */
void check_loader_pattern(void)
{
    int o;
    int i;
    int k;
    int n;
    int cls;
    int window;
    char *h;
    char *p;
    for (o = 0; o < object_count; o++)
        for (i = 0; i < section_count(objects[o]); i++) {
            h = section_header(objects[o], i);
            cls = section_class(h);
            if (cls < 0 || cls == 3)
                continue;
            p = objects[o] + get_word(h + 16);
            n = get_word(h + 20);
            window = -1;
            for (k = 0; k < n; k++) {
                window = (window << 8) | (p[k] & 255);
                if (((window >> 16) & 65535) == 0x0810 && !(window & 65535))
                    say("shlink: warning: bytes 08 10 00 00 present; the NTOS EX-word loader will "
                        "reject this image\n");
            }
        }
}
/* rt/ntrt.c reads its arguments from <name>.ARG: put the output name into _rt_name */
void patch_program_name(char *output)
{
    int g;
    int o;
    int i;
    int n;
    int start = 0;
    int address;
    char *h;
    char *p;
    char c;
    g = find_global("_rt_name");
    if (g < 0)
        return;
    address = get_word(global_entry[g] + 4);
    for (i = 0; output[i]; i++)
        if (output[i] == '/' || output[i] == '\\')
            start = i + 1;
    for (o = 0; o < object_count; o++)
        for (i = 0; i < section_count(objects[o]); i++) {
            h = section_header(objects[o], i);
            if (section_class(h) != 2 && section_class(h) != 1)
                continue;
            if (address - get_word(h + 12) < 0 ||
                address + 16 - get_word(h + 12) - get_word(h + 20) > 0)
                continue;
            p = objects[o] + get_word(h + 16) + (address - get_word(h + 12));
            if (p[0] != '@')
                return;
            for (n = 0; n < 15 && output[start + n] && output[start + n] != '.'; n++) {
                c = output[start + n];
                if (c >= 'a' && c <= 'z')
                    c -= 32;
                p[n] = c;
            }
            while (n < 16)
                p[n++] = 0;
            return;
        }
}
void write_exe(int entry)
{
    int text_rva;
    int text_size;
    int data_rva;
    int data_size;
    int data_memory;
    int reloc_rva;
    int reloc_size;
    int data_file;
    int reloc_file;
    int image_size;
    int i;
    char optional[224];
    sites = (int *)(arena + round_up(arena_used, 4));
    site_count = 0;
    site_capacity = (ARENA_MAX - round_up(arena_used, 4)) / 4;
    walk_relocations(3, 0);
    walk_relocations(3, 1);
    sort_sites();
    text_rva = base - PE_IMAGE_BASE;
    text_size = text_end - base;
    data_rva = data_start - PE_IMAGE_BASE;
    data_size = data_end - data_start;
    data_memory = image_end - data_start;
    reloc_rva = round_up(image_end - PE_IMAGE_BASE, 0x200);
    reloc_size = pe_relocations(0);
    data_file = 0x200 + round_up(text_size, 0x200);
    reloc_file = data_file + round_up(data_size, 0x200);
    image_size = round_up(reloc_rva + reloc_size, 0x200);
    if (image_size > 0x100000)
        fail("image exceeds the 1 MB NTOS module limit", 0);
    if (image_size > PE_IMAGE_WARN)
        say("shlink: warning: image may not fit the NTOS EX-word arena (936 KB)\n");
    check_loader_pattern();
    elf_byte('M');
    elf_byte('Z');
    elf_pad(0x3C);
    le32(0x40);
    elf_byte('P');
    elf_byte('E');
    le16(0);
    le16(0x01A8);
    le16(3);
    le32(0);
    le32(0);
    le32(0);
    le16(224);
    le16(0x0106);
    for (i = 0; i < 224; i++)
        optional[i] = 0;
    set_le32(optional, 0x0009010B);
    set_le32(optional + 4, text_size);
    set_le32(optional + 16, entry - PE_IMAGE_BASE);
    set_le32(optional + 28, PE_IMAGE_BASE);
    set_le32(optional + 32, 0x200);
    set_le32(optional + 36, 0x200);
    set_le32(optional + 40, 2);
    set_le32(optional + 48, 2);
    set_le32(optional + 56, image_size);
    set_le32(optional + 60, 0x200);
    set_le32(optional + 68, find_global("_WinMain") >= 0 ? 9 : 3);   /* GUI when it has WinMain, else console */
    set_le32(optional + 72, 0xC000);       /* 48 KiB: what a Neptune thread has */
    set_le32(optional + 76, 0x1000);
    set_le32(optional + 80, 0x10000);
    set_le32(optional + 84, 0x1000);
    set_le32(optional + 92, 16);
    set_le32(optional + 136, reloc_rva);
    set_le32(optional + 140, reloc_size);
    elf_bytes(optional, 224);
    pe_section(".text", text_size, text_rva, text_size, 0x200, 0x60000020);
    pe_section(".data", data_memory, data_rva, data_size, data_file, 0xC0000040);
    pe_section(".reloc", reloc_size, reloc_rva, reloc_size, reloc_file, 0x42000040);
    elf_pad(0x200);
    write_contents(0, 1, 0x200);
    elf_pad(data_file);
    write_contents(2, 2, 0x200);
    elf_pad(reloc_file);
    pe_relocations(1);
    elf_pad(reloc_file + round_up(reloc_size, 0x200));
}
int map_fd = 1;
void print_hex(int v)
{
    char t[9];
    int i;
    for (i = 0; i < 8; i++)
        t[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    write(map_fd, t, 8);
}
void print_map(void)
{
    int i;
    int n;
    for (i = 0; i < global_count; i++) {
        print_hex(get_word(global_entry[i] + 4));
        write(map_fd, " ", 1);
        for (n = 0; global_name[i][n]; n++)
            ;
        write(map_fd, global_name[i], n);
        write(map_fd, "\n", 1);
    }
}
int parse_address(char *s)
{
    int v = 0;
    int radix = 10;
    int d;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        radix = 16;
        s += 2;
    }
    while (*s) {
        d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10;
        if (d < 0 || d >= radix)
            fail("bad address", s);
        v = v * radix + d;
        s++;
    }
    return v;
}
static int tool_main(int argc, char **argv)
{
    int i;
    char *output = 0;
    char *entry_name = 0;
    int flat = 0;
    int map = 0;
    char *mapname = 0;
    int have_base = 0;
    int g;
    int entry;
    for (i = 1; i < argc; i++) {
        if (same(argv[i], "-o") && i + 1 < argc)
            output = argv[++i];
        else if (same(argv[i], "-e") && i + 1 < argc)
            entry_name = argv[++i];
        else if (same(argv[i], "-f") && i + 1 < argc) {
            i++;
            if (same(argv[i], "bin"))
                flat = 1;
            else if (same(argv[i], "exe"))
                pe = 1;
            else if (same(argv[i], "linux"))
                linux_output = 1;
            else if (!same(argv[i], "edl") && !same(argv[i], "elf"))
                fail("unknown format", argv[i]);
        } else if (same(argv[i], "-base") && i + 1 < argc) {
            base = parse_address(argv[++i]);
            have_base = 1;
        } else if (same(argv[i], "-map"))
            map = 1;
        else if (same(argv[i], "-M") && i + 1 < argc) {   /* the map goes to a file: "address name" lines, for the debugger */
            map = 2;
            mapname = argv[++i];
        }
        else if (same(argv[i], "-l") && i + 1 < argc) {
            load_object(argv[++i]);
            object_lib[object_count - 1] = 1;
        } else if (argv[i][0] == '-')
            fail("unknown option", argv[i]);
        else
            load_object(argv[i]);
    }
    if (!output || !object_count) {
        say("usage: shlink [-f edl|bin|exe|linux] [-e symbol] [-base address] [-map] -o output input.obj "
            "...\n");
        return 2;
    }
    if (!have_base)
        base = linux_output ? 0x00400000 : flat ? 0x8C000000 : pe ? PE_IMAGE_BASE + PE_FIRST_SECTION : EDL_ORIGIN;
    if (linux_output && (flat || pe || (base & 4095) || base < 0x10000 || base > 0x70000000))
        fail("invalid Linux output base or mixed formats", 0);
    if (pe && base != PE_IMAGE_BASE + PE_FIRST_SECTION)
        fail("-base does not apply to exe output", 0);
    if (base & 3)
        fail("base must be 4-byte aligned", 0);
    stub = flat ? 12 : 0;
    layout();
    resolve_symbols();
    if (!flat && !pe && !linux_output && image_end - base > EDL_LENGTH)
        fail("image exceeds the 960 KB Edelweiss arena", 0);
    if (entry_name)
        g = find_global(entry_name);
    else if (linux_output)
        g = find_global("_linux_start");
    else if (pe) {
        g = find_global("_ntos_entry");
        if (g < 0)
            g = find_global("_main");
    } else {
        g = find_global("_edl_entry");
        if (g < 0)
            g = find_global("_edl_main");
    }
    if (g < 0)
        fail("no entry symbol", entry_name ? entry_name
                                : pe       ? "_ntos_entry or _main"
                                           : "_edl_entry or _edl_main");
    entry = get_word(global_entry[g] + 4);
    if (pe)
        patch_program_name(output);
    walk_relocations(0, 0);
    if (!elf_open(output))
        fail("cannot open output", output);
    if (flat)
        write_flat(entry);
    else if (pe)
        write_exe(entry);
    else if (linux_output)
        write_linux(entry);
    else
        write_edl(entry);
    if (!elf_close())
        fail("cannot write output", output);
    if (map == 2) {
        map_fd = open(mapname, OUTPUT_FLAGS, 420);
        if (map_fd < 0)
            fail("cannot open map file", mapname);
    }
    if (map)
        print_map();
    if (map == 2)
        close(map_fd);
    return 0;
}

int main(int argc, char **argv)
{
    argv = rsp_expand(argc, argv);
    return tool_main(rsp_count, argv);
}
