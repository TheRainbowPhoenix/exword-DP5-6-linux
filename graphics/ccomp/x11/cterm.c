/* SPDX-License-Identifier: MIT */
/* Small conventional Xlib client. A PTY terminal and a separate info tile. */
#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#define CMAX 66
#define RMAX 40
static Display *d;
static Window w;
static GC gc;
static XFontStruct *font;
static int cols=40,rows=20,x,y,pty=-1,info,done,fw,fh,ascent;
static char cells[RMAX][CMAX],old[RMAX][CMAX];
static char title[96];
static unsigned long fg,bg;
static void reset(void){memset(cells,' ',sizeof cells);memset(old,0,sizeof old);x=y=0;}
static void line(void)
{
    x=0;
    if(++y==rows){
        memmove(cells,cells+1,(rows-1)*CMAX);
        memset(cells[rows-1],' ',CMAX);y--;
    }
}
static void put(unsigned char c)
{
    static int esc;
    if(esc==1){esc=c=='['?2:0;return;}
    if(esc==2){if(c>=0x40&&c<=0x7e)esc=0;return;}
    if(c==27){esc=1;return;}
    if(c=='\r'){x=0;return;}
    if(c=='\n'){line();return;}
    if(c==8||c==127){if(x)x--;return;}
    if(c=='\t'){do put(' ');while(x%4&&x<cols);return;}
    if(c<32||c>126)return;
    if(x>=cols)line();
    cells[y][x++]=c;
}
static void str(const char *s){while(*s)put(*s++);}
static void paint(void)
{
    for(int r=0;r<rows;r++){
        int l=cols,e=0;
        for(int i=0;i<cols;i++)if(cells[r][i]!=old[r][i]){if(i<l)l=i;e=i+1;}
        if(l<e){
            XDrawImageString(d,w,gc,4+l*fw,4+r*fh+ascent,cells[r]+l,e-l);
            memcpy(old[r]+l,cells[r]+l,e-l);
        }
    }
    XFlush(d);
}
static void resize(int ww,int hh)
{
    int c=(ww-8)/fw,r=(hh-8)/fh;
    if(c<1)c=1;if(r<1)r=1;
    if(c>CMAX)c=CMAX;if(r>RMAX)r=RMAX;
    cols=c;rows=r;
    if(x>cols)x=cols;
    if(y>=rows)y=rows-1;
    memset(old,0,sizeof old);
    if(pty>=0){
        struct winsize sz={.ws_row=rows,.ws_col=cols};
        ioctl(pty,TIOCSWINSZ,&sz);
    }
}
static int shell(pid_t *child)
{
    int fd=posix_openpt(O_RDWR|O_NOCTTY|O_CLOEXEC);
    if(fd<0)return -1;
    if(grantpt(fd)||unlockpt(fd)){close(fd);return -1;}
    char *name=ptsname(fd);if(!name){close(fd);return -1;}
    *child=fork();
    if(*child<0){close(fd);return -1;}
    if(!*child){
        setsid();
        int slave=open(name,O_RDWR);
        if(slave<0)_exit(127);
        ioctl(slave,TIOCSCTTY,0);
        dup2(slave,0);dup2(slave,1);dup2(slave,2);
        if(slave>2)close(slave);
        close(fd);close(ConnectionNumber(d));
        setenv("TERM","dumb",1);
        execl("/bin/sh","sh","-i",(char*)0);_exit(127);
    }
    return fd;
}
static void send_keys(XKeyEvent *ev)
{
    char b[32];KeySym k;
    int n=XLookupString(ev,b,sizeof b,&k,NULL);
    if(!n){
        const char *s=k==XK_Up?"\033[A":k==XK_Down?"\033[B":k==XK_Right?"\033[C":k==XK_Left?"\033[D":NULL;
        if(s){strcpy(b,s);n=3;}
    }
    if(info){
        static char proof[9];
        static unsigned used;
        for(int i=0;i<n;i++){
            put(b[i]);
            if(used<sizeof(proof)-1)proof[used++]=b[i];
            else {memmove(proof,proof+1,sizeof(proof)-2);proof[sizeof(proof)-2]=b[i];}
            if(!strcmp(proof,"cc proof")){
                puts("X11 INPUT PROOF cc proof");fflush(stdout);
            }
        }
    }else if(n>0&&pty>=0){
        for(int i=0;i<n;i++){
            ssize_t k;
            do k=write(pty,b+i,1);while(k<0&&errno==EINTR);
            if(k!=1){done=1;break;}
        }
    }
}
int main(int argc,char **argv)
{
    info=argc>1&&!strcmp(argv[1],"--info");
    snprintf(title,sizeof title,"%s",info?"ccomp status":"ccomp terminal");
    d=XOpenDisplay(NULL);if(!d){fprintf(stderr,"cterm: no X11 display\n");return 1;}
    int s=DefaultScreen(d);
    bg=info?0x263e4d:0x10232b;fg=0xf5f5ee;
    w=XCreateSimpleWindow(d,RootWindow(d,s),10,10,250,250,1,0x557180,bg);
    XStoreName(d,w,title);
    XSelectInput(d,w,ExposureMask|KeyPressMask|StructureNotifyMask);
    font=XLoadQueryFont(d,"fixed");if(!font){fprintf(stderr,"cterm: no fixed font\n");return 1;}
    fw=font->max_bounds.width;ascent=font->ascent;fh=ascent+font->descent;
    if(fw<1||fh<1)return 1;
    gc=XCreateGC(d,w,0,NULL);XSetFont(d,gc,font->fid);XSetForeground(d,gc,fg);XSetBackground(d,gc,bg);
    reset();
    XMapWindow(d,w);XFlush(d);
    pid_t child=-1;
    if(info)str("CCOMP / X11\n\nCATWM tiling\nTinyX server\nAzur damage output\n\nAUDIO: symbols\nNEXT: focus\n\nInput: ");
    else if((pty=shell(&child))<0){perror("cterm pty");return 1;}
    while(!done){
        while(XPending(d)){
            XEvent e;XNextEvent(d,&e);
            if(e.type==Expose){memset(old,0,sizeof old);}
            else if(e.type==ConfigureNotify)resize(e.xconfigure.width,e.xconfigure.height);
            else if(e.type==KeyPress)send_keys(&e.xkey);
            else if(e.type==DestroyNotify)done=1;
        }
        paint();
        struct pollfd f[2]={{ConnectionNumber(d),POLLIN,0},{pty,POLLIN,0}};
        int n=poll(f,2,-1);
        if(n<0){if(errno==EINTR)continue;break;}
        if(f[0].revents&(POLLHUP|POLLERR))break;
        if(pty>=0&&f[1].revents&POLLIN){
            unsigned char b[512];ssize_t k=read(pty,b,sizeof b);
            if(k<=0)break;
            for(int i=0;i<k;i++)put(b[i]);
        }else if(pty>=0&&f[1].revents&(POLLHUP|POLLERR))break;
    }
    if(pty>=0)close(pty);
    if(child>0){kill(child,SIGHUP);waitpid(child,NULL,0);}
    XCloseDisplay(d);return 0;
}
