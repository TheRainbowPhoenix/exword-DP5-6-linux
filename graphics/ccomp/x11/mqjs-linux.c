/* Linux/X11 adapter for Edelweiss MQuickJS. No full-size private framebuffer. */
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "mquickjs.h"

static Display *d;
static Window win;
static GC gc;
static Atom wm_delete;
static int w=240,h=200,closing,pen,redraw_needed=1;
static unsigned char held[256];
static struct {Pixmap p;int w,h;} sprites[24];
static unsigned nsprites, sprite_bytes;
static int args(JSContext *ctx,int n,JSValue *a,int *v,int count)
{
    if(n<count)return -1;
    for(int i=0;i<count;i++)if(JS_ToInt32(ctx,&v[i],a[i]))return -1;
    return 0;
}
static JSValue bad(JSContext *ctx){return JS_ThrowTypeError(ctx,"invalid gint arguments");}
static unsigned long pixel(int color)
{
    unsigned v=(unsigned)color&65535;
    Visual *vis=DefaultVisual(d,DefaultScreen(d));
    unsigned long masks[]={vis->red_mask,vis->green_mask,vis->blue_mask};
    unsigned vals[]={v>>11,(v>>5)&63,v&31},max[]={31,63,31};
    unsigned long p=0;
    for(int i=0;i<3;i++){
        unsigned long m=masks[i];int shift=0;
        if(!m)continue;
        while(!(m&1)){m>>=1;shift++;}
        p|=((vals[i]*m/max[i])<<shift)&masks[i];
    }
    return p;
}
static void color(int c){XSetForeground(d,gc,pixel(c));}
#define FN(name) static JSValue js_gint_##name(JSContext *ctx,JSValue *this_val,int argc,JSValue *argv)
FN(dclear){int v[1];if(args(ctx,argc,argv,v,1))return bad(ctx);color(v[0]);XFillRectangle(d,win,gc,0,0,w,h);return JS_UNDEFINED;}
FN(dline){int v[5];if(args(ctx,argc,argv,v,5))return bad(ctx);for(int i=0;i<4;i++)if(v[i]<-4096||v[i]>4096)return bad(ctx);color(v[4]);XDrawLine(d,win,gc,v[0],v[1],v[2],v[3]);return JS_UNDEFINED;}
FN(dpixel){int v[3];if(args(ctx,argc,argv,v,3))return bad(ctx);color(v[2]);XDrawPoint(d,win,gc,v[0],v[1]);return JS_UNDEFINED;}
FN(drect){int v[5];if(args(ctx,argc,argv,v,5))return bad(ctx);for(int i=0;i<4;i++)if(v[i]<-4096||v[i]>4096)return bad(ctx);if(v[2]>=v[0]&&v[3]>=v[1]){color(v[4]);XFillRectangle(d,win,gc,v[0],v[1],v[2]-v[0]+1,v[3]-v[1]+1);}return JS_UNDEFINED;}
FN(dtext){int v[3];if(argc<4||args(ctx,argc,argv,v,3))return bad(ctx);JSCStringBuf buf;size_t len;const char *s=JS_ToCStringLen(ctx,&len,argv[3],&buf);if(!s)return JS_EXCEPTION;color(v[2]);XDrawString(d,win,gc,v[0],v[1]+9,s,len>512?512:(int)len);return JS_UNDEFINED;}
/* Round trip provides bounded frame backpressure instead of building
 * unbounded queues while other clients are waiting for service. */
FN(dupdate){XSync(d,False);return JS_UNDEFINED;}
FN(redraw){int changed=redraw_needed;redraw_needed=0;return JS_NewBool(changed);}
FN(walltime){
    time_t now=time(NULL);struct tm tm;
    if(now==(time_t)-1||!gmtime_r(&now,&tm))return JS_ThrowTypeError(ctx,"guest clock unavailable");
    return JS_NewInt32(ctx,tm.tm_hour*3600+tm.tm_min*60+tm.tm_sec);
}
FN(width){return JS_NewInt32(ctx,w);}
FN(height){return JS_NewInt32(ctx,h);}
FN(ticks){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return JS_ThrowTypeError(ctx,"monotonic clock unavailable");
    return JS_NewInt32(ctx,(int32_t)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000));
}
FN(wait){int v[1];if(args(ctx,argc,argv,v,1)||v[0]<0||v[0]>10000)return bad(ctx);XFlush(d);poll(NULL,0,v[0]);return JS_UNDEFINED;}
static int mapkey(KeySym k)
{
    switch(k){case XK_Left:return 133;case XK_Up:return 134;case XK_Escape:return 116;case XK_Down:return 117;case XK_Right:return 118;case XK_Return:return 21;case XK_2:return 34;case XK_5:return 50;case XK_8:return 66;default:return 0;}
}
static JSValue event_obj(JSContext *ctx,int type,int key,int x,int y)
{
    JSGCRef ref;JSValue *o=JS_PushGCRef(ctx,&ref);*o=JS_NewObject(ctx);
    if(!JS_IsException(*o)){
        const char *names[]={"type","key","x","y"};int values[]={type,key,x,y};
        for(int i=0;i<4;i++)if(JS_IsException(JS_SetPropertyStr(ctx,*o,names[i],JS_NewInt32(ctx,values[i])))){*o=JS_EXCEPTION;break;}
    }
    return JS_PopGCRef(ctx,&ref);
}
static JSValue getevent(JSContext *ctx,int ms)
{
    XFlush(d);
    if(!closing&&!XPending(d)&&ms){struct pollfd p={ConnectionNumber(d),POLLIN,0};poll(&p,1,ms);}
    if(closing)return event_obj(ctx,0,0,0,0);
    for(int count=0;count<64&&XPending(d);count++){
        XEvent e;XNextEvent(d,&e);
        if(e.type==Expose){redraw_needed=1;continue;}
        if(e.type==ConfigureNotify){w=e.xconfigure.width;h=e.xconfigure.height;redraw_needed=1;continue;}
        if(e.type==ClientMessage&&(Atom)e.xclient.data.l[0]==wm_delete){closing=1;return event_obj(ctx,1,116,0,0);}
        if(e.type==DestroyNotify){closing=1;return event_obj(ctx,1,116,0,0);}
        if(e.type==KeyPress||e.type==KeyRelease){int k=mapkey(XLookupKeysym(&e.xkey,0));if(k){held[k]=e.type==KeyPress;return event_obj(ctx,held[k]?1:2,k,0,0);}}
        if(e.type==ButtonPress||e.type==ButtonRelease){pen=e.type==ButtonPress;return event_obj(ctx,pen?5:7,0,e.xbutton.x,e.xbutton.y);}
        if(e.type==MotionNotify&&pen)return event_obj(ctx,6,0,e.xmotion.x,e.xmotion.y);
    }
    return event_obj(ctx,0,0,0,0);
}
FN(getkeyevent){int v[1];if(args(ctx,argc,argv,v,1)||v[0]<0||v[0]>10000)return bad(ctx);return getevent(ctx,v[0]);}
FN(pollevent){return getevent(ctx,0);}
FN(keydown){int v[1];if(args(ctx,argc,argv,v,1)||v[0]<0||v[0]>255)return bad(ctx);return JS_NewInt32(ctx,held[v[0]]);}
FN(image_rgb565){
    int v[2];if(argc<3||args(ctx,argc,argv,v,2)||v[0]<1||v[1]<1||v[0]>128||v[1]>128||nsprites>=24||sprite_bytes+v[0]*v[1]*2>65536)return bad(ctx);
    Pixmap p=XCreatePixmap(d,win,v[0],v[1],DefaultDepth(d,DefaultScreen(d)));
    for(int y=0;y<v[1];y++)for(int x=0;x<v[0];x++){
        JSValue a=JS_GetPropertyUint32(ctx,argv[2],y*v[0]+x);int c;
        if(JS_IsException(a)||JS_ToInt32(ctx,&c,a)){XFreePixmap(d,p);return JS_EXCEPTION;}
        color(c);XDrawPoint(d,p,gc,x,y);
    }
    unsigned id=nsprites++;sprites[id].p=p;sprites[id].w=v[0];sprites[id].h=v[1];sprite_bytes+=v[0]*v[1]*2;
    return JS_NewInt32(ctx,id);
}
FN(dimage){int v[3];if(args(ctx,argc,argv,v,3)||v[2]<0||(unsigned)v[2]>=nsprites)return bad(ctx);XCopyArea(d,sprites[v[2]].p,win,gc,0,0,sprites[v[2]].w,sprites[v[2]].h,v[0],v[1]);return JS_UNDEFINED;}
static JSValue js_print(JSContext *ctx,JSValue *this_val,int argc,JSValue *argv)
{
    for(int i=0;i<argc;i++){JSCStringBuf b;size_t n;const char *s=JS_ToCStringLen(ctx,&n,argv[i],&b);if(!s)return JS_EXCEPTION;if(i)fputc(' ',stdout);fwrite(s,1,n,stdout);}
    puts("");fflush(stdout);return JS_UNDEFINED;
}
static JSValue js_net_get(JSContext *ctx,JSValue *this_val,int argc,JSValue *argv)
{
    JSCStringBuf b;size_t len;
    const char *url=argc?JS_ToCStringLen(ctx,&len,argv[0],&b):NULL;
    char host[256],path[512],service[8]="80",request[1024],*reply=NULL;
    int fd=-1;struct addrinfo hints={0},*res=NULL;JSValue result=JS_EXCEPTION;
    if(!url||len<8||len>700||strncmp(url,"http://",7)||strlen(url)!=len)goto invalid;
    const char *p=url+7,*slash=strchr(p,'/');size_t hn=slash?(size_t)(slash-p):strlen(p);
    if(!hn||hn>=sizeof(host))goto invalid;
    memcpy(host,p,hn);host[hn]=0;
    if(slash&&strlen(slash)>=sizeof(path))goto invalid;
    strcpy(path,slash?slash:"/");
    char *port=strchr(host,':');
    if(port){*port++=0;char *end;long v=strtol(port,&end,10);if(!*port||*end||v<1||v>65535)goto invalid;snprintf(service,sizeof(service),"%ld",v);}
    if(!host[0]||strspn(host,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-")!=strlen(host))goto invalid;
    for(p=path;*p;p++)if((unsigned char)*p<=32||(unsigned char)*p>=127)goto invalid;
    hints.ai_family=AF_INET;hints.ai_socktype=SOCK_STREAM;
    if(getaddrinfo(host,service,&hints,&res))goto fail;
    fd=socket(res->ai_family,res->ai_socktype,res->ai_protocol);if(fd<0)goto fail;
    if(fcntl(fd,F_SETFL,O_NONBLOCK)<0)goto fail;
    if(connect(fd,res->ai_addr,res->ai_addrlen)<0){
        if(errno!=EINPROGRESS)goto fail;
        struct pollfd f={fd,POLLOUT,0};int error=0;socklen_t n=sizeof(error);
        if(poll(&f,1,8000)<=0||getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&n)||error)goto fail;
    }
    if(fcntl(fd,F_SETFL,0)<0)goto fail;
    struct timeval tv={8,0};
    if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv))||setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv)))goto fail;
    int n=snprintf(request,sizeof(request),"GET %s HTTP/1.0\r\nHost: %s:%s\r\nConnection: close\r\nAccept: text/plain, text/html\r\n\r\n",path,host,service);
    if(n<0||n>=(int)sizeof(request))goto invalid;
    for(int sent=0;sent<n;){ssize_t k=send(fd,request+sent,n-sent,MSG_NOSIGNAL);if(k<=0)goto fail;sent+=k;}
    reply=malloc(16385);if(!reply)goto fail;
    size_t used=0;struct timespec begin,now;clock_gettime(CLOCK_MONOTONIC,&begin);
    for(;;){
        if(used==16384)goto fail;
        clock_gettime(CLOCK_MONOTONIC,&now);if(now.tv_sec-begin.tv_sec>15)goto fail;
        ssize_t k=recv(fd,reply+used,16384-used,0);if(k<0)goto fail;if(!k)break;used+=k;
    }
    reply[used]=0;
    char *body=strstr(reply,"\r\n\r\n");
    if(!body||strncmp(reply,"HTTP/1.",7)||reply[8]!=' '||reply[9]!='2')goto fail;
    body+=4;
    result=JS_NewStringLen(ctx,body,used-(body-reply));goto done;
invalid: result=JS_ThrowTypeError(ctx,"expected http://host[:port]/path");goto done;
fail: result=JS_ThrowTypeError(ctx,"HTTP request failed or exceeded 16 KiB"); 
done: if(fd>=0)close(fd);if(res)freeaddrinfo(res);free(reply);return result;
}
#include "mqjs_stdlib.h"
static void logfn(void *opaque,const void *buf,size_t len){fwrite(buf,1,len,stderr);}
int main(int argc,char **argv)
{
    if(argc<2){fprintf(stderr,"usage: mqjs script.js [args...]\n");return 2;}
    FILE *f=fopen(argv[1],"rb");if(!f){perror(argv[1]);return 2;}
    if(fseek(f,0,SEEK_END)){fclose(f);return 2;}long n=ftell(f);
    if(n<0||n>98304||fseek(f,0,SEEK_SET)){fclose(f);return 2;}
    char *source=malloc(n+1);void *mem=malloc(160*1024);
    if(!source||!mem||fread(source,1,n,f)!=(size_t)n){fclose(f);free(source);free(mem);return 2;}
    fclose(f);source[n]=0;
    d=XOpenDisplay(NULL);if(!d){fprintf(stderr,"cannot open DISPLAY\n");return 2;}
    int s=DefaultScreen(d);win=XCreateSimpleWindow(d,RootWindow(d,s),0,0,w,h,0,0,WhitePixel(d,s));
    XStoreName(d,win,"MicroQuickJS");wm_delete=XInternAtom(d,"WM_DELETE_WINDOW",False);XSetWMProtocols(d,win,&wm_delete,1);
    XSelectInput(d,win,ExposureMask|StructureNotifyMask|KeyPressMask|KeyReleaseMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask);
    gc=XCreateGC(d,win,0,NULL);XSetGraphicsExposures(d,gc,False);XFontStruct *font=XLoadQueryFont(d,"fixed");if(font)XSetFont(d,gc,font->fid);
    XMapWindow(d,win);XFlush(d);
    JSContext *ctx=JS_NewContext(mem,160*1024,&js_stdlib);if(!ctx)return 2;
    JS_SetLogFunc(ctx,logfn);
    JSGCRef ref;JSValue *arr=JS_PushGCRef(ctx,&ref);*arr=JS_NewArray(ctx,0);
    int rc=0;
    if(JS_IsException(*arr))rc=1;
    for(int i=2;!rc&&i<argc;i++){
        JSValue val=JS_NewString(ctx,argv[i]);
        if(JS_IsException(val)||JS_IsException(JS_SetPropertyUint32(ctx,*arr,i-2,val)))rc=1;
    }
    if(!rc&&JS_IsException(JS_SetPropertyStr(ctx,JS_GetGlobalObject(ctx),"scriptArgs",*arr)))rc=1;
    JS_PopGCRef(ctx,&ref);
    if(!rc&&JS_IsException(JS_Eval(ctx,source,n,argv[1],0)))rc=1;
    if(rc){
        fprintf(stderr,"MicroQuickJS script failed: ");
        JS_PrintValueF(ctx,JS_GetException(ctx),JS_DUMP_LONG);
        fputc('\n',stderr);
    }
    JS_FreeContext(ctx);free(mem);free(source);
    for(unsigned i=0;i<nsprites;i++)XFreePixmap(d,sprites[i].p);
    if(font)XFreeFont(d,font);XFreeGC(d,gc);XCloseDisplay(d);return rc;
}
