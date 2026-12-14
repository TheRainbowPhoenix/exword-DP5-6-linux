# SH4CC Linux userspace port

Imported from TheRainbowPhoenix/NTOS_SH4, neptune commit
1477c90611f70b4c6e8983b5854feb90c1706472, sh4cc/ (C compiler/linker only, upstream LICENSE retained).
Original source blobs are recorded in UPSTREAM.git-blobs.
The Linux port modifies sh4cc.c and src/lexer.c to select Linux include
paths/macros, and shlink.c and asm/elf.c to add static Linux ET_EXEC
output. Existing EDL/PE/flat targets are retained. The Linux runtime
uses the Linux SH syscall ABI (r3, trapa #31), not the Neptune ABI.
The small stdio subset supports puts, putchar and printf with literal
text, %%, %s, %c and %d. This is not a full libc or full ISO C compiler.
