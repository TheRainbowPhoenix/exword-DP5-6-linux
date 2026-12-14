/* SPDX-License-Identifier: GPL-2.0-only */
/* ccomp: opaque tiled terminal + status + compact symbol keyboard. */
#define _GNU_SOURCE
#include "azrp.h"
#include "font8x8.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define COLS (CC_W/8)
#define ROWS (CC_H/8)
#define TC 46
#define TR 34
#define KROW 27
#define BG 0x10a3
#define PANEL 0x2127
#define HEADER 0x2b8c
#define FG 0xffff
#define MUTED 0xa5d4
#define ACCENT 0x05d5
#define KEY 0x3a4b
#define SELECT 0xfda0
struct cell { uint16_t bg, fg; uint8_t ch, pad; };
struct row_command { uint8_t shader, pad[3]; struct cell cells[COLS]; };
static struct cell scene[ROWS][COLS], sent[ROWS][COLS];
static char terminal[TR][TC];
static int tx, ty, osk, page, selected=30, done, demo, esc, shader;
static int lcd=-1, pty=-1;
static unsigned windows, pixels, total_windows, total_pixels;
static volatile sig_atomic_t stop;
int shell_touch_symbol(unsigned,unsigned,unsigned);

static void term_reset(void) { memset(terminal,' ',sizeof terminal); tx=ty=0; }
static void newline(void)
{
    tx=0;
    if (++ty == TR) {
        memmove(terminal,terminal+1,(TR-1)*TC);
        memset(terminal[TR-1],' ',TC);
        ty--;
    }
}
static void term_char(unsigned char ch)
{
    /* Minimal ASCII terminal: skip CSI sequences; no full VT emulation. */
    static int ansi;
    if (ansi==1) { ansi=ch=='['?2:0; return; }
    if (ansi==2) { if(ch>=0x40 && ch<=0x7e) ansi=0; return; }
    if (ch==27) { ansi=1; return; }
    if (ch=='\r') { tx=0; return; }
    if (ch=='\n') { newline(); return; }
    if (ch==8 || ch==127) { if(tx) tx--; return; }
    if (ch=='\t') { do { term_char(' '); } while(tx%4); return; }
    if(ch<32 || ch>126) return;
    if(tx==TC) newline();
    terminal[ty][tx++]=ch;
}
static void term_text(const char *s) { while(*s) term_char(*s++); }
static void tile(int x,int y,int w,int h,uint16_t bg)
{
    for(int j=y;j<y+h;j++) for(int i=x;i<x+w;i++)
        scene[j][i]=(struct cell){bg,FG,' ',0};
}
static void text(int x,int y,uint16_t fg,const char *s,int max)
{
    for(int i=0;s[i] && i<max && x+i<COLS;i++) {
        scene[y][x+i].fg=fg;
        scene[y][x+i].ch=s[i];
    }
}
static const char *control[]={"SPACE","TAB","BKSP","ENTER","PAGE","QUIT"};
static void keytile(int id,int x,int y,int w,int h,const char *s)
{
    int active=id==selected;
    tile(x,y,w-1,h,active?SELECT:KEY);
    text(x+(w-1-(int)strlen(s))/2,y,active?0x0000:FG,s,w-1);
}
static void compose(void)
{
    tile(0,0,COLS,ROWS,BG);
    tile(0,0,COLS,3,HEADER);
    text(1,1,FG,"ccomp / Azur fragment desktop",42);
    text(50,1,FG,"AUDIO: symbols",16);
    tile(0,3,48,2,PANEL);
    text(1,3,ACCENT,demo?"DEMO INPUT":"TERMINAL",30);
    tile(48,3,18,ROWS-3,PANEL);
    text(49,4,ACCENT,"SYSTEM",16);
    text(49,6,FG,"SH4A / Linux",16);
    text(49,8,FG,"RGB565 528x320",16);
    text(49,10,MUTED,"8-row fragments",16);
    text(49,12,MUTED,"Opaque tiles",16);
    text(49,14,MUTED,"USB 192.168.77.2",17);
    text(49,17,FG,"AUDIO toggles",16);
    text(49,18,FG,"symbol keyboard",16);
    text(49,21,MUTED,"No full VRAM",16);
    int visible=(osk?KROW:ROWS)-5;
    int first=ty>=visible?ty-visible+1:0;
    for(int y=0;y<visible && first+y<TR;y++) for(int x=0;x<TC;x++)
        scene[5+y][1+x]=(struct cell){BG,FG,(uint8_t)terminal[first+y][x],0};
    if(tx<TC && ty-first<visible) {
        scene[5+ty-first][1+tx].bg=ACCENT;
        scene[5+ty-first][1+tx].fg=0;
    }
    if(!osk) return;
    tile(0,KROW,COLS,ROWS-KROW,HEADER);
    text(1,KROW,FG,page?"SYMBOLS 2/2  |  arrows + ENTER":"SYMBOLS 1/2  |  arrows + ENTER",50);
    for(int row=0;row<3;row++) for(int col=0;col<10;col++) {
        char label[2]={(char)shell_touch_symbol(page,row,col),0};
        keytile(row*10+col,2+col*6,KROW+2+row*2,6,1,label);
    }
    for(int i=0;i<6;i++) keytile(30+i,2+i*10,KROW+9,10,2,control[i]);
    text(1,39,MUTED,"Physical letters still work. AUDIO closes keyboard.",64);
}

/* Custom opaque cell shader. Packed fragment stride is the damaged width.
 * Uniform-free, no blending, use paired 32-bit RGB565 stores.
 * All inputs are immutable across fragments. No privileged DSP state.
 */
static void row_shader(void *uniform,void *cmd,void *frag)
{
    (void)uniform;
    const struct row_command *c=cmd;
    uint16_t *dst=frag;
    int stride=azrp_right-azrp_left;
    for(int col=azrp_left/8;col<azrp_right/8;col++) {
        const struct cell *p=&c->cells[col];
        unsigned ch=p->ch>=32 && p->ch<=126?p->ch:'?';
        const unsigned char *glyph=dp5_font8x8[ch-32];
        int off=col*8-azrp_left;
        /* Four opaque pixel pairs, in native endian order. Avoid
         * per-pixel conditionals in the inner loop. Aligned longword
         * memcpy is inlined by GCC for SH4A and for the host test. */
        uint32_t palette[4];
        for(unsigned i=0;i<4;i++) {
            uint16_t pair[2]={i&2?p->fg:p->bg,i&1?p->fg:p->bg};
            memcpy(&palette[i],pair,4);
        }
        for(int y=0;y<8;y++) {
            uint16_t *d=dst+y*stride+off;
            unsigned bits=glyph[y];
            for(int x=0;x<8;x+=2)
                memcpy(d+x,&palette[(bits>>(6-x))&3],4);
        }
    }
}
static int render(int (*present)(int,int,int,int,const uint16_t *))
{
    compose();
    windows=pixels=0;
    azrp_clear_commands();
    for(int y=0;y<ROWS;y++) {
        int l=COLS,r=0;
        for(int x=0;x<COLS;x++) if(memcmp(&scene[y][x],&sent[y][x],sizeof(struct cell))) {
            if(x<l) l=x;
            r=x+1;
        }
        if(l>=r) { azrp_damage[y][0]=azrp_damage[y][1]=0; continue; }
        /* Round out to 32-byte DMA units. One window per damaged band. */
        azrp_damage[y][0]=(l&~1)*8;
        azrp_damage[y][1]=((r+1)&~1)*8;
        struct row_command *c=azrp_cmdq_command(sizeof *c,y,1);
        if(!c) return -1;
        c->shader=shader;
        memcpy(c->cells,scene[y],sizeof c->cells);
        windows++;
        pixels+=(azrp_damage[y][1]-azrp_damage[y][0])*8;
    }
    if(azrp_render_fragments(present)) return -1;
    memcpy(sent,scene,sizeof sent);
    total_windows+=windows;
    total_pixels+=pixels;
    return 0;
}

static struct { struct cc_window w; uint16_t pixels[CC_W*CC_FRAG]; } packet;
static int panel(int x,int y,int w,int h,const uint16_t *p)
{
    packet.w=(struct cc_window){x,y,w,h};
    memcpy(packet.pixels,p,w*h*2);
    size_t n=sizeof packet.w+w*h*2;
    ssize_t k;
    do k=write(lcd,&packet,n); while(k<0 && errno==EINTR);
    return k==(ssize_t)n?0:-1;
}

static void send_char(unsigned char c)
{
    if(demo) {
        if(c==127 && tx) terminal[ty][--tx]=' ';
        else if(c==3) done=1;
        else term_char(c);
    } else if(pty>=0) {
        if(write(pty,&c,1)<0 && errno!=EINTR) done=1;
    }
}
static void activate(void)
{
    if(selected<30) send_char(shell_touch_symbol(page,selected/10,selected%10));
    else switch(selected) {
        case 30: send_char(' '); break;
        case 31: send_char('\t'); break;
        case 32: send_char(127); break;
        case 33: send_char('\r'); if(demo) newline(); break;
        case 34: page^=1; break;
        case 35: done=1; break;
    }
}
static void arrow(int c)
{
    if(!osk) { send_char(27); send_char('['); send_char(c); return; }
    int row=selected<30?selected/10:3;
    int col=selected<30?selected%10:selected-30;
    if(c=='A'||c=='B') {
        int nr=(row+(c=='A'?3:1))%4;
        if(row==3&&nr!=3) col=col*10/6;
        if(row!=3&&nr==3) col=col*6/10;
        row=nr;
    } else if(c=='C'||c=='D') {
        int count=row==3?6:10;
        col=(col+(c=='C'?1:count-1))%count;
    }
    selected=row==3?30+col:row*10+col;
}
static void input(unsigned char c)
{
    if(c==CC_AUDIO) { osk^=1; esc=0; return; }
    if(esc==1) { esc=c=='['?2:0; if(!esc) { send_char(27); send_char(c); } return; }
    if(esc==2) { esc=0; if(c>='A'&&c<='D') arrow(c); return; }
    if(c==27) { esc=1; return; }
    if(osk&&(c=='\r'||c=='\n')) { activate(); return; }
    send_char(c);
}
static void sigstop(int sig) { (void)sig; stop=1; }
static int open_shell(pid_t *child)
{
    int fd=posix_openpt(O_RDWR|O_NOCTTY);
    if(fd<0) return -1;
    if(grantpt(fd)||unlockpt(fd)) { close(fd); return -1; }
    char *name=ptsname(fd);
    if(!name) { close(fd); return -1; }
    *child=fork();
    if(*child<0) { close(fd); return -1; }
    if(!*child) {
        struct winsize sz={.ws_row=TR,.ws_col=TC};
        setsid();
        int slave=open(name,O_RDWR);
        if(slave<0) _exit(127);
        ioctl(slave,TIOCSCTTY,0);
        ioctl(slave,TIOCSWINSZ,&sz);
        dup2(slave,0); dup2(slave,1); dup2(slave,2);
        if(slave>2) close(slave);
        close(fd);
        close(lcd);
        setenv("TERM","dumb",1);
        execl("/bin/sh","sh","-i",(char *)0);
        _exit(127);
    }
    return fd;
}

/* Host test sink is allocated only in --selftest. Reconstructs LCD for
 * pixel comparisons; production compositor never allocates full VRAM. */
static uint16_t *test_panel;
static int test_sink(int x,int y,int w,int h,const uint16_t *p)
{
    if(x<0||y<0||w<=0||h!=8||x+w>CC_W||y+h>CC_H||((x|w)&15)) return -1;
    for(int j=0;j<h;j++) memcpy(test_panel+(y+j)*CC_W+x,p+j*w,w*2);
    return 0;
}
static int ppm(const char *dir,const char *name)
{
    char path[512];
    snprintf(path,sizeof path,"%s/%s.ppm",dir,name);
    FILE *f=fopen(path,"wb");
    if(!f) return -1;
    fprintf(f,"P6\n%d %d\n255\n",CC_W,CC_H);
    for(int i=0;i<CC_W*CC_H;i++) {
        uint16_t p=test_panel[i];
        unsigned char rgb[3]={(unsigned char)((p>>11)*255/31),
            (unsigned char)(((p>>5)&63)*255/63),(unsigned char)((p&31)*255/31)};
        fwrite(rgb,1,3,f);
    }
    return fclose(f);
}
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"ccomp selftest line %d: %s\n",__LINE__,#x); return 1; } } while(0)
static int selftest(const char *dir)
{
    test_panel=calloc(CC_W*CC_H,sizeof *test_panel);
    CHECK(test_panel);
    demo=1;
    term_text("DP5 graphics test\nType: ");
    CHECK(!render(test_sink)&&pixels==CC_W*CC_H&&windows==40);
    CHECK(!ppm(dir,"desktop"));
    CHECK(!render(test_sink)&&!pixels&&!windows);
    printf("idle: %u windows %u pixels\n",windows,pixels);
    input(CC_AUDIO);
    CHECK(!render(test_sink)&&windows==13&&pixels<=CC_W*104);
    CHECK(!ppm(dir,"keyboard"));
    printf("keyboard: %u windows %u pixels\n",windows,pixels);
    input(27);input('[');input('C');
    CHECK(!render(test_sink)&&windows<=2&&pixels<CC_W*16);
    printf("selection: %u windows %u pixels\n",windows,pixels);
    arrow('D');
    CHECK(!render(test_sink));
    int old=tx;
    input('\n');
    CHECK(tx==old+1&&terminal[ty][old]==' ');
    CHECK(!render(test_sink)&&pixels<CC_W*8);
    printf("space: %u windows %u pixels\n",windows,pixels);
    input(CC_AUDIO);
    CHECK(!render(test_sink)&&windows==13);
    CHECK(!ppm(dir,"restored"));
    CHECK(!render(test_sink)&&!pixels&&!windows);
    free(test_panel);
    puts("CCOMP HOST FRAGMENTS DAMAGE KEYBOARD PASS");
    return 0;
}
int main(int argc,char **argv)
{
    struct termios original,raw;
    pid_t child=-1;
    int rc=0;
    const char *name=strrchr(argv[0],'/');
    name=name?name+1:argv[0];
    term_reset();
    if(!azrp_cmdq_setup(128,32768)) return 1;
    shader=azrp_register_shader(row_shader,NULL);
    if(shader<0) return 1;
    if(argc==3&&!strcmp(argv[1],"--selftest")) return selftest(argv[2]);
    demo=!strcmp(name,"ccompdemo")||(argc==2&&!strcmp(argv[1],"--demo"));
    if(tcgetattr(0,&original)) { perror("ccomp tty"); return 1; }
    raw=original;
    cfmakeraw(&raw);
    if(tcsetattr(0,TCSAFLUSH,&raw)) return 1;
    lcd=open("/dev/ccomp",O_WRONLY|O_CLOEXEC);
    if(lcd<0) { tcsetattr(0,TCSANOW,&original); perror("ccomp display"); return 1; }
    signal(SIGINT,sigstop); signal(SIGTERM,sigstop); signal(SIGHUP,sigstop);
    if(demo) term_text("DP5 graphics test\nType: ");
    else if((pty=open_shell(&child))<0) { rc=1; goto end; }
    while(!done&&!stop) {
        if(render(panel)) { rc=1; break; }
        struct pollfd f[2]={{0,POLLIN,0},{pty,POLLIN,0}};
        int n=poll(f,2,-1);
        if(n<0) { if(errno==EINTR) continue; rc=1; break; }
        unsigned char buf[512];
        if(f[0].revents&POLLIN) {
            ssize_t k=read(0,buf,sizeof buf);
            if(k<=0) break;
            for(int i=0;i<k;i++) input(buf[i]);
        } else if(f[0].revents&(POLLHUP|POLLERR)) break;
        if(pty>=0 && f[1].revents&POLLIN) {
            ssize_t k=read(pty,buf,sizeof buf);
            if(k<=0) break;
            for(int i=0;i<k;i++) term_char(buf[i]);
        } else if(pty>=0 && f[1].revents&(POLLHUP|POLLERR)) break;
    }
end:
    if(pty>=0) close(pty);
    if(child>0) { kill(child,SIGHUP); waitpid(child,NULL,0); }
    close(lcd);
    tcsetattr(0,TCSANOW,&original);
    printf("CCOMP EXIT %s windows=%u pixels=%u\n",rc?"ERROR":"OK",total_windows,total_pixels);
    return rc;
}
