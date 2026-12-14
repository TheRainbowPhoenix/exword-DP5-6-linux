/* SPDX-License-Identifier: MIT */
/* Independent X11 client: verify real server geometry and CATWM layout. */
#include <X11/Xlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(void)
{
    Display *d=XOpenDisplay(NULL);
    if(!d)return 1;
    int s=DefaultScreen(d),sw=DisplayWidth(d,s),sh=DisplayHeight(d,s);
    Visual *v=DefaultVisual(d,s);
    if(DefaultDepth(d,s)==16 && v->red_mask==0xf800 &&
       v->green_mask==0x07e0 && v->blue_mask==0x001f)
        puts("X11 RGB565 ROOT PASS");
    else if(DefaultDepth(d,s)==8 && v->red_mask==0xe0 &&
       v->green_mask==0x1c && v->blue_mask==0x03)
        puts("X11 RGB332 ROOT PASS");
    else {
        fprintf(stderr,"X11 root has unsupported visual\n"); XCloseDisplay(d); return 7;
    }
    XFontStruct *fixed=XLoadQueryFont(d,"fixed");
    if(!fixed || fixed->min_byte1!=0 || fixed->max_byte1!=0 || fixed->max_char_or_byte2>255) {
        fputs("X11 fixed font is not bounded to Latin-1\n",stderr);
        if(fixed)XFreeFont(d,fixed);
        XCloseDisplay(d);return 8;
    }
    XFreeFont(d,fixed);
    puts("X11 LATIN1 FONT PASS");
    Window root=RootWindow(d,s),rr,p,*children=NULL;
    unsigned n=0;XWindowAttributes a[2];int found=0; Window focus; int revert; Window editor=0;
    if(sw!=528||sh!=320||!XQueryTree(d,root,&rr,&p,&children,&n))return 2;
    for(unsigned i=0;i<n;i++){
        char *name=NULL;
        if(XFetchName(d,children[i],&name)&&name){
            int k=!strcmp(name,"DP5 terminal")?0:!strcmp(name,"DP5 vi")?1:-1;
            if(k>=0&&XGetWindowAttributes(d,children[i],&a[k])&&a[k].map_state==IsViewable){
                found|=1<<k; if(k==1)editor=children[i];
                printf("%s %d,%d %dx%d border=%d\n",name,a[k].x,a[k].y,a[k].width,a[k].height,a[k].border_width);
            }
            XFree(name);
        }
    }
    XGetInputFocus(d,&focus,&revert);
    if(children)XFree(children);
    XCloseDisplay(d);
    if(found!=3||focus!=editor)return 3;
    int aw=a[0].width+2*a[0].border_width,bw=a[1].width+2*a[1].border_width;
    int ah=a[0].height+2*a[0].border_width,bh=a[1].height+2*a[1].border_width;
    if(a[0].x<0||a[1].x<0||a[0].y<0||a[1].y<0||
       a[0].x+aw>sw||a[1].x+bw>sw||a[0].y+ah>sh||a[1].y+bh>sh)return 4;
    if(a[0].x+aw>a[1].x&&a[1].x+bw>a[0].x&&a[0].y+ah>a[1].y&&a[1].y+bh>a[0].y)return 5;
    if(a[0].width<150||a[1].width<100||a[0].height<200||a[1].height<200)return 6;
    puts("CCOMP X11 CATWM GEOMETRY PASS");
    return 0;
}
