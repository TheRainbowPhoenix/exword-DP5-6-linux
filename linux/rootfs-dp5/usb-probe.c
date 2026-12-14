/* SPDX-License-Identifier: GPL-2.0-only */
/* Native CGI for the storage profile: no shell or uname/cat subprocess. */
#include <sys/utsname.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int output(const char *p, size_t n)
{
    while (n) {
        ssize_t written = write(STDOUT_FILENO, p, n);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return -1;
        p += written;
        n -= written;
    }
    return 0;
}
static int text(const char *s) { return output(s, strlen(s)); }

int main(void)
{
    struct utsname u;
    char buf[512];
    const char *nonce = getenv("QUERY_STRING");
    int fd;
    ssize_t n;
    /* Require real kernel UTS information before emitting a success body. */
    if (uname(&u) || (fd = open("/proc/net/dev", O_RDONLY)) < 0) {
        text("Status: 500 Internal Server Error\r\nContent-Type: text/plain\r\n\r\nDP5 USB PROBE FAILED\n");
        return 1;
    }
    if (text("Content-Type: text/plain\r\n\r\nDP5 USB HTTP\nnonce=") ||
        text(nonce ? nonce : "") || text("\nmachine=") ||
        text(u.machine) || text("\n")) {
        close(fd);
        return 1;
    }
    for (;;) {
        n = read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0 || output(buf, n)) break;
    }
    close(fd);
    return n == 0 ? 0 : 1;
}
