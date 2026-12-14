/* SPDX-License-Identifier: GPL-2.0-only */
/* Stage 1: a small static executable, not an embedded BusyBox archive. */
#define _GNU_SOURCE
#include <errno.h>
#include <dirent.h>
#include <stdint.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <unistd.h>

static void fatal(const char *what)
{
    dprintf(2, "DP5 STORAGE INIT FAILED: %s: %s\n", what, strerror(errno));
    /* PID 1 must not exit. Reboot with a recovery kernel/card to retry. */
    for (;;) pause();
}

/* Compact evidence from the actual mounted partition, not the host image.
 * For FAT12/16, print the first root/subdirectory SFNs and sector checksums.
 * FAT32 is still mountable but this diagnostic skips its cluster chain. */
static unsigned le16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}
static unsigned hash_sector(const unsigned char *p)
{
    unsigned h = 2166136261u;
    for (unsigned i=0;i<512;i++) h=(h^p[i])*16777619u;
    return h;
}
static int raw_probe(const char *device)
{
    unsigned char b[512];
    int fd=open(device,O_RDONLY);
    unsigned root, data, cluster=0, spc, entries, fatsz, bpb_hash, root_hash;
    int proof, rc=-1;
    if(fd<0) return -1;
    if(pread(fd,b,512,0)!=512) goto done;
    if(b[510]!=0x55 || b[511]!=0xaa) goto done;
    bpb_hash=hash_sector(b);
    spc=b[13]; entries=le16(b+17); fatsz=le16(b+22);
    if(le16(b+11)!=512 || !entries || !spc || !fatsz) goto done;
    root=le16(b+14)+b[16]*fatsz;
    data=root+(entries*32+511)/512;
    if(pread(fd,b,512,(off_t)root*512)!=512) goto done;
    root_hash=hash_sector(b);
    for(unsigned i=0;i<512;i+=32)
        if(!memcmp(b+i,"DP5X11     ",11)) {cluster=le16(b+i+26);break;}
    if(cluster<2) goto done;
    data+=(cluster-2)*spc;
    if(pread(fd,b,512,(off_t)data*512)!=512) goto done;
    /* Persist only the actual guest-read evidence, not the host hashes.
     * The console is 40 rows and can scroll during fast kernel boot. */
    proof=open("/tmp/sd-boot-proof",O_WRONLY|O_CREAT|O_TRUNC,0600);
    if(proof<0) goto done;
    if(dprintf(proof,"SD BPB hash=%08x sig=55aa\nSD ROOT lba=%u hash=%08x\nSD APPS lba=%u hash=%08x\n",
               bpb_hash,root,root_hash,data,hash_sector(b))>=0)
        rc=0;
    if(close(proof)) rc=-1;
done:
    close(fd);
    return rc;
}
static void list_dir(const char *path)
{
    DIR *d=opendir(path);
    struct dirent *e;
    unsigned n=0;
    if(!d) {
        dprintf(2,"DIR %s: %s\n",path,strerror(errno));
        return;
    }
    while(n++<16 && (e=readdir(d)))
        dprintf(1,"DIR %s: %.32s\n",path,e->d_name);
    closedir(d);
}

int main(void)
{
    char cmd[1024], device[96] = "";
    char *arg, *save;
    int fd, probe=0, swap=0, sdwrite=0, data2=0;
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
        if (!strcmp(arg,"dp5.sdprobe=1")) probe=1;
        if (!strcmp(arg,"dp5.sdwrite=1")) sdwrite=1;
        if (!strcmp(arg,"dp5.data=/dev/dp5sd2")) data2=1;
        if (!strncmp(arg,"dp5.swap=",9)) {
            if (strcmp(arg,"dp5.swap=/dev/dp5sd3")) {
                errno=EINVAL; fatal("swap must be /dev/dp5sd3");
            }
            swap=1;
        }
        if (!strncmp(arg, "dp5.apps=/dev/", 14)) {
            if (strlen(arg+9) >= sizeof(device)) { errno = EINVAL; fatal("device name"); }
            strcpy(device, arg+9);
        }
    }
    if (!device[0]) { errno = EINVAL; fatal("missing dp5.apps=/dev/..."); }
    if (!strncmp(device, "/dev/dp5sd", 10) &&
        access("/dev/dp5sdctl", F_OK) == 0) {
        dprintf(1, "DP5 SD REGISTER AFTER INITMEM\n");
        fd = open("/dev/dp5sdctl", O_RDONLY);
        if (fd < 0) fatal("dp5sdctl");
        close(fd);
    }
    if (stat(device, &st)) fatal(device);
    if (!S_ISBLK(st.st_mode)) { errno = ENOTBLK; fatal(device); }
    dprintf(1,"DP5 STORAGE DEVICE %s\n",device);
    if(probe && raw_probe(device)) { errno=EIO; fatal("SD sector probe"); }
    if (mount(device, "/apps", "vfat", MS_RDONLY | MS_NODEV | MS_NOSUID,
              "uid=0,gid=0,fmask=0022,dmask=0022,shortname=lower"))
        fatal("mount /apps");
    if (stat("/apps/dp5x11/busybox.bin",&st) || access("/apps/dp5x11/busybox.bin", X_OK)) {
        int saved=errno;
        list_dir("/apps");list_dir("/apps/dp5x11");
        errno=saved;fatal("busybox.bin");
    }
    if(probe) {
        fd=open("/tmp/sd-boot-proof",O_WRONLY|O_APPEND);
        if(fd<0) fatal("SD boot proof");
        if(dprintf(fd,"DP5 BUSYBOX bytes=%lu\n",(unsigned long)st.st_size)<0 || close(fd))
            fatal("SD boot proof write");
    }
    dprintf(1,"DP5 BUSYBOX bytes=%lu\n",(unsigned long)st.st_size);
    dprintf(1, "DP5 STORAGE INIT: file-backed BusyBox\n");
    /* Explicitly opt in to an independently formatted swap partition.
     * Never format, autodetect or use the apps/data volume as swap. */
    if (swap) {
        if (!sdwrite || !data2 || strcmp(device,"/dev/dp5sd1")) {
            errno=EINVAL; fatal("swap requires writable SD and separate apps/data");
        }
        if (stat("/dev/dp5sd3",&st)) fatal("swap partition");
        if (!S_ISBLK(st.st_mode)) { errno=EINVAL; fatal("swap not a block device"); }
        if (swapon("/dev/dp5sd3",0)) fatal("swapon /dev/dp5sd3");
        dprintf(1,"DP5 SD SWAP ACTIVE /dev/dp5sd3\n");
    }
    /* Replace PID 1, dropping the bootstrap executable's working pages. */
    execl("/bin/sh", "sh", "/init-stage2", (char *)NULL);
    fatal("exec stage2");
}
