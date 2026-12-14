/* Minimal freestanding Linux/SH runtime for programs built by sh4cc. */
int main(int argc, char **argv);
__asm__ void linux_start(void)
{
    "mov.l @r15,r4"
    "mov r15,r5"
    "add #4,r5"
    "mov.l @(entry,pc),r0"
    "jsr @r0"
    "nop"
    "mov r0,r4"
    "mov #1,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "loop: bra loop"
    "nop"
    " .align 4"
    "entry: .data.l _main"
}
__asm__ int write(int fd, const char *buf, int n)
{
    "mov #4,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
}
__asm__ int read(int fd, void *buf, int n)
{
    "mov #3,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
}
__asm__ int open(const char *path, int flags, int mode)
{
    "mov #5,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
}
__asm__ int close(int fd)
{
    "mov #6,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
}
__asm__ int unlink(const char *path)
{
    "mov #10,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
}
__asm__ int lseek(int fd, int offset, int whence)
{
    "mov #19,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
}
__asm__ void exit(int status)
{
    "mov #1,r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "loop: bra loop"
    "nop"
}
unsigned int strlen(const char *s)
{
    unsigned int n = 0;
    while (s[n]) n++;
    return n;
}
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
void *memcpy(void *dest, const void *src, unsigned int n)
{
    unsigned char *d = dest;
    const unsigned char *s = src;
    unsigned int i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dest;
}
void *memset(void *dest, int value, unsigned int n)
{
    unsigned char *d = dest;
    unsigned int i;
    for (i = 0; i < n; i++) d[i] = value;
    return dest;
}
int atoi(const char *s)
{
    int sign = 1, n = 0;
    while (*s == ' ' || *s == 9) s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { n = n * 10 + *s - '0'; s++; }
    return sign * n;
}
int putchar(int c)
{
    char v = c;
    if (write(1, &v, 1) != 1) return -1;
    return c;
}
static int putstr(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    if (write(1, s, n) != n) return -1;
    return n;
}
int puts(const char *s)
{
    int n = putstr(s);
    if (n < 0 || putchar(10) < 0) return -1;
    return n + 1;
}
/* A deliberately small printf: literal text, %% and %s/%c/%d/%u/%x. */
static int putnum(unsigned int u, int radix, int neg)
{
    char buf[12];
    int i = 12;
    int n;
    if (neg) u = 0u - u;
    do { buf[--i] = "0123456789abcdef"[u % radix]; u /= radix; } while (u);
    if (neg) buf[--i] = '-';
    n = 12 - i;
    if (write(1, buf + i, n) != n) return -1;
    return n;
}
int printf(const char *fmt, ...)
{
    char *args = __va_next;
    int count = 0;
    int n;
    while (*fmt) {
        if (*fmt != '%') {
            if (putchar(*fmt++) < 0) return -1;
            count++;
            continue;
        }
        fmt++;
        if (*fmt == '%') { n = putchar('%'); if (n >= 0) n = 1; }
        else if (*fmt == 's') { n = putstr(*(char **)args); args += 4; }
        else if (*fmt == 'd') { n = putnum(*(unsigned int *)args, 10, *(int *)args < 0); args += 4; }
        else if (*fmt == 'u') { n = putnum(*(unsigned int *)args, 10, 0); args += 4; }
        else if (*fmt == 'x') { n = putnum(*(unsigned int *)args, 16, 0); args += 4; }
        else if (*fmt == 'c') { n = putchar(*(int *)args); args += 4; if (n >= 0) n = 1; }
        else return -1;
        if (n < 0) return -1;
        count += n;
        fmt++;
    }
    return count;
}

/* Linux SH direct socket syscalls; no Neptune socket ABI. */
__asm__ int socket(int domain, int type, int protocol)
{
    "mov.l @(nr,pc),r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
    " .align 4"
    "nr: .data.l 340"
}
__asm__ int bind(int fd, const void *addr, unsigned int len)
{
    "mov.l @(nr,pc),r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
    " .align 4"
    "nr: .data.l 341"
}
__asm__ int connect(int fd, const void *addr, unsigned int len)
{
    "mov.l @(nr,pc),r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
    " .align 4"
    "nr: .data.l 342"
}
__asm__ int listen(int fd, int backlog)
{
    "mov.l @(nr,pc),r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
    " .align 4"
    "nr: .data.l 343"
}
__asm__ int accept(int fd, void *addr, unsigned int *len)
{
    "mov.l @(nr,pc),r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
    " .align 4"
    "nr: .data.l 344"
}
__asm__ int shutdown(int fd, int how)
{
    "mov.l @(nr,pc),r3"
    "trapa #31"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "or r0,r0"
    "rts"
    "nop"
    " .align 4"
    "nr: .data.l 352"
}
