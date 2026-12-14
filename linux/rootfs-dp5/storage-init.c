/* SPDX-License-Identifier: GPL-2.0-only */
/* Stage 1: a small static executable, not an embedded BusyBox archive. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

static void fatal(const char *what)
{
    dprintf(2, "DP5 STORAGE INIT FAILED: %s: %s\n", what, strerror(errno));
    /* PID 1 must not exit. Reboot with a recovery kernel/card to retry. */
    for (;;) pause();
}

int main(void)
{
    char cmd[1024], device[96] = "";
    char *arg, *save;
    int fd;
    ssize_t n;
    struct stat st;
    if (mount("proc", "/proc", "proc", 0, NULL) && errno != EBUSY)
        fatal("proc");
    if (mount("devtmpfs", "/dev", "devtmpfs", 0, NULL) && errno != EBUSY)
        fatal("devtmpfs");
    fd = open("/proc/cmdline", O_RDONLY);
    if (fd < 0) fatal("cmdline open");
    n = read(fd, cmd, sizeof(cmd)-1);
    close(fd);
    if (n < 0 || n == sizeof(cmd)-1) { errno = EINVAL; fatal("cmdline"); }
    cmd[n] = 0;
    for (arg = strtok_r(cmd, " \t\n", &save); arg;
         arg = strtok_r(NULL, " \t\n", &save)) {
        if (!strncmp(arg, "dp5.apps=/dev/", 14)) {
            if (strlen(arg+9) >= sizeof(device)) { errno = EINVAL; fatal("device name"); }
            strcpy(device, arg+9);
        }
    }
    if (!device[0]) { errno = EINVAL; fatal("missing dp5.apps=/dev/..."); }
    if (stat(device, &st)) fatal(device);
    if (!S_ISBLK(st.st_mode)) { errno = ENOTBLK; fatal(device); }
    if (mount(device, "/apps", "vfat", MS_RDONLY | MS_NODEV | MS_NOSUID,
              "uid=0,gid=0,fmask=0022,dmask=0022"))
        fatal("mount /apps");
    if (access("/apps/DP5X11/BUSYBOX.BIN", X_OK)) fatal("BUSYBOX.BIN");
    dprintf(1, "DP5 STORAGE INIT: file-backed BusyBox\n");
    /* Replace PID 1, dropping the bootstrap executable's working pages. */
    execl("/bin/sh", "sh", "/init-stage2", (char *)NULL);
    fatal("exec stage2");
}
