/* SPDX-License-Identifier: MIT */
/* On-demand X11 launcher, shares ccapps' file-backed Xlib. No daemon. */
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static const struct {const char *name,*program,*arg;} entries[]={
    {"Terminal","st",NULL},
    {"JS line","mqjs","/apps/dp5x11/line.js"},
    {"Dino run","mqjs","/apps/dp5x11/dino.js"},
    {"Text web","mqjs","/apps/dp5x11/web.js"},
    {"Analog clock","mqjs","/apps/dp5x11/clock.js"},
};
enum { ENTRY_COUNT=sizeof entries/sizeof entries[0] };
int main(void)
{
    Display *d=XOpenDisplay(NULL);
    if(!d)return 1;
    int s=DefaultScreen(d),w=240,h=240,selected=0;
    Window win=XCreateSimpleWindow(d,RootWindow(d,s),0,0,w,h,0,BlackPixel(d,s),WhitePixel(d,s));
    Atom close=XInternAtom(d,"WM_DELETE_WINDOW",False);
    Atom protocols=XInternAtom(d,"WM_PROTOCOLS",False);
    XSetWMProtocols(d,win,&close,1);
    XStoreName(d,win,"DP5 launcher");
    XSelectInput(d,win,ExposureMask|StructureNotifyMask|KeyPressMask|ButtonPressMask);
    GC gc=XCreateGC(d,win,0,NULL);
    XFontStruct *font=XLoadQueryFont(d,"fixed");
    if(font)XSetFont(d,gc,font->fid);
    XMapWindow(d,win);
    for(;;){
        XEvent e;int redraw=0,chosen=-1;
        XNextEvent(d,&e);
        if(e.type==ConfigureNotify){w=e.xconfigure.width;h=e.xconfigure.height;redraw=1;}
        if(e.type==Expose)redraw=1;
        if(e.type==ClientMessage&&e.xclient.message_type==protocols&&(Atom)e.xclient.data.l[0]==close)break;
        if(e.type==KeyPress){
            KeySym k=XLookupKeysym(&e.xkey,0);
            if(k==XK_Escape)break;
            if(k==XK_Up){selected=(selected+ENTRY_COUNT-1)%ENTRY_COUNT;redraw=1;}
            if(k==XK_Down){selected=(selected+1)%ENTRY_COUNT;redraw=1;}
            if(k==XK_Return)chosen=selected;
        }
        if(e.type==ButtonPress&&e.xbutton.y>=0&&e.xbutton.y<h)chosen=e.xbutton.y*ENTRY_COUNT/h;
        if(chosen>=0&&chosen<ENTRY_COUNT){
            if(chosen && access("/bin/mqjs",X_OK)) {selected=chosen;redraw=1;}
            else {
                if(font)XFreeFont(d,font);
                XFreeGC(d,gc);XDestroyWindow(d,win);XSync(d,False);XCloseDisplay(d);
                if(entries[chosen].arg)execlp(entries[chosen].program,entries[chosen].program,entries[chosen].arg,(char *)0);
                else execlp(entries[chosen].program,entries[chosen].program,(char *)0);
                perror("launcher");return 1;
            }
        }
        if(redraw){
            for(int i=0;i<ENTRY_COUNT;i++){
                int y=i*h/ENTRY_COUNT,hh=(i+1)*h/ENTRY_COUNT-y;
                XSetForeground(d,gc,i==selected?BlackPixel(d,s):WhitePixel(d,s));
                XFillRectangle(d,win,gc,0,y,w,hh);
                XSetForeground(d,gc,i==selected?WhitePixel(d,s):BlackPixel(d,s));
                const char *name=i&&access("/bin/mqjs",X_OK)?"JS not installed":entries[i].name;
                int len=0;while(name[len])len++;
                XDrawString(d,win,gc,8,y+hh/2+4,name,len);
                XDrawLine(d,win,gc,0,y,w,y);
            }
            XFlush(d);
        }
    }
    if(font)XFreeFont(d,font);
    XFreeGC(d,gc);XCloseDisplay(d);
    return 0;
}
