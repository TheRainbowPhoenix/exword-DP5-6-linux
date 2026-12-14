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
/* A deliberately small printf: literal text, %% and %s/%c/%d. */
static int putnum(int v)
{
    char buf[12];
    unsigned int u = v;
    int i = 12;
    int n;
    if (v < 0) u = 0u - u;
    do { buf[--i] = '0' + u % 10u; u /= 10u; } while (u);
    if (v < 0) buf[--i] = '-';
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
        else if (*fmt == 'd') { n = putnum(*(int *)args); args += 4; }
        else if (*fmt == 'c') { n = putchar(*(int *)args); args += 4; if (n >= 0) n = 1; }
        else return -1;
        if (n < 0) return -1;
        count += n;
        fmt++;
    }
    return count;
}
