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

Linux runtime additions: read/write/open/close/unlink/lseek/exit, basic
string and memory routines, atoi, and unsigned/hex formatting. open takes
three explicit arguments; syscall errors are negative Linux errno values,
not a complete libc errno interface. The initramfs adds arrays.c (sort,
recursion), fileio.c (create/write/seek/read/unlink), args.c (argc/argv,
string and numeric conversion). All are compiled and run on the guest,
and their exact output is checked in CI. The Buildroot compiler is
already configured for big-endian no-FPU SH4A; do not pass explicit
-m4a-nofpu/-mb when linking its default musl sysroot.

The Linux runtime also includes sys/socket.h and netinet/in.h and direct
socket/bind/connect/listen/accept/shutdown syscalls (Linux SH numbers
340/341/342/343/344/352). read/write/close handle socket descriptors.
The address structures are IPv4, big endian SH4A only. The echo-server.c
example is a one-client binary echo on 192.168.77.2:9090. No automatic
server, full libc, DNS API or TLS is implied.
