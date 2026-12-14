/* Limits, shared data structures and global state. */
/* Sized so the compiler (code, data and bss) fits the 960 KB Edelweiss payload arena.
 * Functions are compiled one at a time; their nodes, types and local symbols are released. */
#ifdef SH4CC_BIG
/* host-only build for stress tests: sh4cc-big */
#define SOURCE_MAX 262144
#define CODE_MAX 600000
#define DATA_MAX 65536
#define STRING_MAX 65536
#define POOL_MAX 200000
#define NODE_MAX 40000
#define TYPE_MAX 8000
#define SYMBOL_MAX 8000
#define MACRO_MAX 2000
#define MAXIR 30000
#define MAXARG 8000
#define MAXV 8192
#define SWITCH_MAX 8000
#define MAXW 256
#define MAXB 8000
#define SETS 200000
#define MATRIX 2000000
#define FIXUP_MAX 40000
#define JUMP_MAX 8000
#define TABLE_FIX_MAX 12000
#else
/* Device limits: code, data and bss fit the 960 KB Edelweiss payload arena.
 * Functions are compiled one at a time; their nodes, types and local symbols are released.
 * Sources are read through windows, and initialized data goes through temporary files. */
#define SOURCE_MAX 49152 /* one 8 KB window per open file */
#define CODE_MAX 65536   /* .text of one object */
#define DATA_MAX 16384   /* window on .data */
#define STRING_MAX 8192  /* window on string literals */
#define POOL_MAX 28672
#define NODE_MAX 3600 /* per function */
#define TYPE_MAX 1100
#define SYMBOL_MAX 1100
#define MACRO_MAX 1000
#define MAXIR 2000
#define MAXARG 1000
#define MAXV 1100
#define SWITCH_MAX 800
#define MAXW 35 /* MAXV / 32, rounded up */
#define MAXB 400
#define SETS 8192
#define MATRIX 32768
#define FIXUP_MAX 2800
#define JUMP_MAX 600
#define TABLE_FIX_MAX 800
#endif
#define WINDOW 8192
#define EXPAND_MAX 12288 /* text of macro invocations being expanded */
#define RELOC_BUFFER 128
#define INPUT_MAX 32
#define FILE_DEPTH 12
#define TOKEN_MAX 2048

enum { TVOID, TCHAR, TSHORT, TINT, TPTR, TARR, TSTRUCT, TFUNC, TFLOAT };
enum { SLOCAL, SGLOBAL, SFUNC, SENUM, STYPEDEF, STAG, SMEMBER };
enum { KEOF, KNUM, KID, KSTR, KPUNCT };
/* what a relocation refers to: a named symbol or one of this object's sections */
enum { REL_NONE, REL_SYMBOL, REL_TEXT, REL_STRING, REL_DATA, REL_BSS };
/* expression nodes, then statement nodes */
enum {
    NNUM = 1,
    NVAR,
    NSTR,
    NADD,
    NSUB,
    NMUL,
    NDIV,
    NMOD,
    NAND,
    NOR,
    NXOR,
    NSHL,
    NSHR,
    NEQ,
    NNE,
    NLT,
    NLE,
    NLAND,
    NLOR,
    NNOT,
    NBNOT,
    NNEG,
    NASSIGN,
    NOPASSIGN,
    NPOSTINC,
    NADDR,
    NDEREF,
    NMEMBER,
    NCALL,
    NCOND,
    NCOMMA,
    NCAST,
    NFUNCADDR,
    NCOPY,
    SEXPR,
    SIF,
    SFOR,
    SDO,
    SRET,
    SBLOCK,
    SBREAK,
    SCONT,
    SSWITCH,
    SCASE,
    SDEFAULT,
    SASM,
    SLABEL,
    SGOTO
};

struct Type {
    int kind;
    int size;
    int align;
    int uns;
    struct Type *base;
    struct Sym *members;
};
struct Sym {
    char *name;
    struct Type *type;
    struct Sym *next;
    int kind;
    int offset;
    int vreg;
    int uses;
    int address_taken;
    int value;
    struct Node *body;
    struct Sym *params;
    struct Sym *locals;
    struct Sym *next_local;
    /* globals: section (REL_SYMBOL for named ones), linkage, definition state and ELF index */
    int section;
    int is_static;
    int defined;
    int index;
    int byref; /* parameters: a struct passed by value arrives as a pointer to the caller's copy */
    char *sig; /* functions: one letter per parameter, f = float, i = anything else, . = variable arguments */
};
struct Node {
    int op;
    int value;
    struct Type *type;
    struct Node *lhs;
    struct Node *rhs;
    struct Node *third;
    struct Node *body;
    struct Node *next;
    struct Sym *sym;
};
/* a suspended input: the text to return to after an #include or macro expansion */
struct Input {
    char *resume;
    char *file_name;
    int line;
    int is_file;
    int source_mark;
    int expand_mark;
};

char source_arena[SOURCE_MAX];
int source_used;
char pool[POOL_MAX];
int pool_used;
struct Node nodes[NODE_MAX];
int node_count;
struct Type types[TYPE_MAX];
int type_count;
struct Sym symbols[SYMBOL_MAX];
int symbol_count;
struct Sym *globals;
struct Sym *locals;
struct Sym *tags;
struct Sym *current_function;
struct Type *type_void;
struct Type *type_char;
struct Type *type_int;
struct Type *type_uint;
struct Type *type_float;
unsigned char code[CODE_MAX];
int code_pos;
/* a section that may be larger than its buffer: older bytes are in a temporary file */
struct Spool {
    char *suffix;
    int fd;
    int flushed;
};
char data[DATA_MAX];
int data_size;
int bss_size;
struct Spool data_spool;
char strings[STRING_MAX];
int string_size;
struct Spool string_spool;
char reloc_records[RELOC_BUFFER * 12];
int reloc_count;
struct Spool reloc_spool;
char *output_path;
/* while a function is compiled its temporaries grow downwards from the end of the arrays */
int in_function;
int local_symbols;
int local_types;
int local_pool;
/* source lines of __asm__ functions, each function's list ends with 0 */
#define ASM_LINE_MAX 400
char *asm_lines[ASM_LINE_MAX];
int asm_line_count;
int declared_asm;
