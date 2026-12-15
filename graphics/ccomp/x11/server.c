/* SPDX-License-Identifier: GPL-3.0-only */
/* ccomp X11 host: TinyX owns X windows; Azur presents damage to R61523. */
#define _GNU_SOURCE
#include "tinyx.h"
#include "tinyx-display.h"
#include "azrp.h"
#include "font8x8_basic.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS 5
#define OSK_Y 216
#define IO_SIZE 512
#define PRESENT_INTERVAL_MS 33
#define CHECK(call) do { if ((call)!=TINYX_OK) goto fail; } while (0)
static tinyx_server *server;
static tinyx_framebuffer_info fb;
static int lcd=-1, shader, keyboard, selected=30, page, escaped;
static int headless, want_dump, listen_fd=-1;
static unsigned long windows,pixels,frames;
static volatile sig_atomic_t stopped;
static uint16_t *test_panel; /* allocated only for --headless */
static const char *dump_path;
static char socket_path[sizeof(((struct sockaddr_un*)0)->sun_path)];
static int socket_bound;
struct peer {
    int fd;
    tinyx_client *client;
    unsigned char in[IO_SIZE], out[IO_SIZE];
    size_t in_off,in_len,out_off,out_len;
};
static struct peer peers[MAX_CLIENTS];
static const char *controls[]={"SPACE","TAB","BKSP","ENTER","PAGE","NEXT","ESC","QUIT"};
/* Independent two-page symbol layout; no GPL-2-only console font. */
static int shell_touch_symbol(unsigned page,unsigned row,unsigned col)
{
    static const char *const layouts[2][3]={
        {"1234567890",".,/-\\:;?=+","!@#$%^&*()"},
        {"1234567890","[]{}<>|'\"\x60","_%~!@#$^&*"}
    };
    return page<2&&row<3&&col<10?layouts[page][row][col]:0;
}
static void sig_stop(int s){(void)s;stopped=1;}
static uint32_t now_ms(void *p)
{
    struct timespec t;
    (void)p;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint32_t)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000);
}
static void logger(void *p,tinyx_log_level level,const char *s)
{
    (void)p; (void)level;
    fprintf(stderr,"TinyX: %s\n",s);
}
static void damage(int x,int y,int w,int h)
{
    if(w<=0||h<=0||x>=CC_W||y>=CC_H||x+w<=0||y+h<=0) return;
    int x2=x+w,y2=y+h;
    if(x<0)x=0;
    if(y<0)y=0;
    if(x2>CC_W)x2=CC_W;
    if(y2>CC_H)y2=CC_H;
    x&=~15; x2=(x2+15)&~15;
    for(int j=y/CC_FRAG;j<=(y2-1)/CC_FRAG;j++) {
        if(azrp_damage[j][0]>=azrp_damage[j][1]) {
            azrp_damage[j][0]=x;azrp_damage[j][1]=x2;
        } else {
            if(x<azrp_damage[j][0])azrp_damage[j][0]=x;
            if(x2>azrp_damage[j][1])azrp_damage[j][1]=x2;
        }
    }
}
/* Directly rasterize contiguous keys: no cell cache or help strip.
 * Three 24px symbol rows and a 32px control row use all 104px. */
static void key_box(int id,int *x,int *y,int *w,int *h)
{
    int cols=id<30?10:8,col=id<30?id%10:id-30;
    *x=col*CC_W/cols; *w=(col+1)*CC_W/cols-*x;
    *y=id<30?(id/10)*24:72; *h=id<30?24:32;
}
static void key_damage(int id)
{
    int x,y,w,h;key_box(id,&x,&y,&w,&h);
    damage(x,OSK_Y+y,w,h);
}
static int key_at(int x,int y)
{
    int row=(y-OSK_Y)/24;
    if(x<0||x>=CC_W||y<OSK_Y||y>=CC_H)return -1;
    if(row>=3)return 30+((x+1)*8-1)/CC_W;
    return row*10+((x+1)*10-1)/CC_W;
}
static uint16_t osk_pixel(int x,int y)
{
    int id=key_at(x,y),kx,ky,w,h;
    if(id<0)return 0;
    key_box(id,&kx,&ky,&w,&h);
    x-=kx; y-=OSK_Y+ky;
    if(x==0||y==0)return 0x2b8c;
    uint16_t bg=id==selected?0xfda0:0x3a4b,fg=id==selected?0:0xffff;
    char one[2]={(char)shell_touch_symbol(page,id/10,id%10),0};
    const char *s=id<30?one:controls[id-30];
    int n=id<30?1:(int)strlen(s);
    x-=(w-n*8)/2; y-=(h-8)/2;
    if(x>=0&&x<n*8&&y>=0&&y<8 &&
       (font8x8_basic[(unsigned char)s[x/8]][y]&(1u<<(x%8))))return fg;
    return bg;
}
struct command {uint8_t shader;};
static void shade(void *u,void *c,void *fragment)
{
    (void)u;(void)c;
    uint16_t *dst=fragment;
    int y0=azrp_fragment*CC_FRAG;
    for(int y=y0;y<y0+CC_FRAG;y++){
        const unsigned char *src=(const unsigned char*)fb.pixels+y*fb.stride_bytes;
        if(keyboard&&y>=OSK_Y){
            for(int x=azrp_left;x<azrp_right;x++)*dst++=osk_pixel(x,y);
        } else {
#ifdef TINYX_DP5_RGB332
            for(int x=azrp_left;x<azrp_right;x++) {
                unsigned v=src[x], r=v>>5, g=(v>>2)&7, b=v&3;
                *dst++=(((r<<2)|(r>>1))<<11) |
                       (((g<<3)|g)<<5) | ((b<<3)|(b<<1)|(b>>1));
            }
#else
            size_t n=(size_t)(azrp_right-azrp_left);
            memcpy(dst,((const uint16_t*)src)+azrp_left,n*sizeof(*dst));
            dst+=n;
#endif
        }
    }
}
static struct {struct cc_window w;uint16_t data[CC_W*CC_FRAG];} packet;
static int present(int x,int y,int w,int h,const uint16_t *p)
{
    if(headless){
        if(test_panel)for(int j=0;j<h;j++)memcpy(test_panel+(y+j)*CC_W+x,p+j*w,w*2);
    }else{
        packet.w=(struct cc_window){x,y,w,h};
        memcpy(packet.data,p,w*h*2);
        size_t n=sizeof packet.w+w*h*2;
        ssize_t k;
        do k=write(lcd,&packet,n);while(k<0&&errno==EINTR);
        if(k!=(ssize_t)n)return -1;
    }
    windows++;pixels+=w*h;return 0;
}
static void dump(void)
{
    if(!dump_path||!test_panel)return;
    char tmp[512];
    if(snprintf(tmp,sizeof tmp,"%s.tmp",dump_path)>=(int)sizeof tmp)return;
    FILE *f=fopen(tmp,"wb");if(!f)return;
    fprintf(f,"P6\n%d %d\n255\n",CC_W,CC_H);
    for(int i=0;i<CC_W*CC_H;i++){
        uint16_t p=test_panel[i];
        unsigned char rgb[3]={(p>>11)*255/31,((p>>5)&63)*255/63,(p&31)*255/31};
        fwrite(rgb,1,3,f);
    }
    if(!fclose(f))rename(tmp,dump_path);
}
static int repaint(void)
{
    tinyx_damage_rect rects[64];size_t n=0;
    if(tinyx_server_take_damage(server,rects,64,&n)!=TINYX_OK)return -1;
    for(size_t i=0;i<n;i++){
        int h=rects[i].height;
        if(keyboard&&rects[i].y+h>OSK_Y)h=OSK_Y-rects[i].y;
        damage(rects[i].x,rects[i].y,rects[i].width,h);
    }
    azrp_clear_commands();
    int dirty=0;
    for(int j=0;j<AZRP_FRAGS;j++)if(azrp_damage[j][0]<azrp_damage[j][1]){
        struct command *c=azrp_cmdq_command(sizeof *c,j,1);
        if(!c)return -1;
        c->shader=shader;dirty=1;
    }
    if(!dirty)return 0;
    if(tinyx_server_get_framebuffer(server,&fb)!=TINYX_OK||
        fb.width!=CC_W||fb.height!=CC_H||
        fb.depth!=TINYX_MEMORY_DISPLAY_DEPTH||
        fb.bits_per_pixel!=TINYX_MEMORY_DISPLAY_BITS_PER_PIXEL||
        fb.red_mask!=TINYX_MEMORY_DISPLAY_RED_MASK||
        fb.green_mask!=TINYX_MEMORY_DISPLAY_GREEN_MASK||
        fb.blue_mask!=TINYX_MEMORY_DISPLAY_BLUE_MASK||
        fb.stride_bytes<CC_W*TINYX_MEMORY_DISPLAY_BYTES_PER_PIXEL)return -1;
    if(azrp_render_fragments(present))return -1;
    memset(azrp_damage,0,sizeof azrp_damage);frames++;
    if(want_dump)dump();
    return 0;
}
static void key(unsigned evdev,int down){tinyx_key(server,evdev+8,down);}
static void tap(unsigned k,int shift,int ctrl,int alt)
{
    if(shift)key(42,1);
    if(ctrl)key(29,1);
    if(alt)key(56,1);
    key(k,1);key(k,0);
    if(alt)key(56,0);
    if(ctrl)key(29,0);
    if(shift)key(42,0);
}
static void ascii(unsigned char c)
{
    static const char lo[]="1234567890-=qwertyuiop[]asdfghjkl;'\\zxcvbnm,./\x60";
    static const char hi[]="!@#$%^&*()_+QWERTYUIOP{}ASDFGHJKL:\"|ZXCVBNM<>?~";
    static const unsigned char code[]={2,3,4,5,6,7,8,9,10,11,12,13,
        16,17,18,19,20,21,22,23,24,25,26,27,
        30,31,32,33,34,35,36,37,38,39,40,43,
        44,45,46,47,48,49,50,51,52,53,41};
    if(c==' '){tap(57,0,0,0);return;}
    if(c=='\r'||c=='\n'){tap(28,0,0,0);return;}
    if(c=='\t'){tap(15,0,0,0);return;}
    if(c==8||c==127){tap(14,0,0,0);return;}
    if(c==27){tap(1,0,0,0);return;}
    int ctrl=c>0&&c<27;if(ctrl)c+='a'-1;
    const char *p=strchr(lo,c);
    if(p&&*p){tap(code[p-lo],0,ctrl,0);return;}
    p=strchr(hi,c);
    if(p&&*p)tap(code[p-hi],1,ctrl,0);
}
static void activate_key(int id)
{
    if(id<0||id>=38)return;
    if(id<30)ascii(shell_touch_symbol(page,id/10,id%10));
    else switch(id){
        case 30:ascii(' ');break;case 31:ascii('\t');break;
        case 32:ascii(127);break;case 33:ascii('\r');break;
        case 34:page^=1;damage(0,OSK_Y,CC_W,CC_H-OSK_Y);break;
        case 35:tap(15,0,0,1);break;case 36:ascii(27);break;case 37:stopped=1;break;
    }
}
static void touch_input(const struct cc_touch *t)
{
    static int held, osk_held;
    if(t->down){
        if(!held){
            osk_held=keyboard&&t->y>=OSK_Y;
            if(osk_held){
                int old=selected;
                selected=key_at(t->x,t->y);
                if(selected>=0){key_damage(old);key_damage(selected);activate_key(selected);}
            }
        }
        if(!osk_held){
            tinyx_pointer_motion_absolute(server,t->x,t->y);
            if(!held)tinyx_pointer_button(server,1,1);
        }
    }else if(held&&!osk_held){
        tinyx_pointer_button(server,1,0);
    }
    held=!!t->down;
}
static void input(unsigned char c)
{
    if(c==CC_AUDIO){
        keyboard^=1;escaped=0;damage(0,OSK_Y,CC_W,CC_H-OSK_Y);return;
    }
    if(escaped==1){escaped=c=='['?2:c=='O'?3:0;if(!escaped){ascii(27);ascii(c);}return;}
    if(escaped==3){escaped=0;if(c>='P'&&c<='S')tap(59+c-'P',0,0,0);return;}
    if(escaped==2){
        escaped=0;
        if(c<'A'||c>'D')return;
        if(!keyboard){unsigned keys[]={103,108,106,105};tap(keys[c-'A'],0,0,0);return;}
        int old=selected,row=selected<30?selected/10:3,col=selected<30?selected%10:selected-30;
        if(c=='A'||c=='B'){
            int nr=(row+(c=='A'?3:1))%4;
            if(row==3&&nr!=3)col=col*10/8;
            if(row!=3&&nr==3)col=col*8/10;
            row=nr;
        }else{int count=row==3?8:10;col=(col+(c=='C'?1:count-1))%count;}
        selected=row==3?30+col:row*10+col;
        key_damage(old);key_damage(selected);return;
    }
    if(c==27){escaped=1;return;}
    if(keyboard&&(c=='\r'||c=='\n')){activate_key(selected);return;}
    ascii(c);
}
static void drop(struct peer *p)
{
    if(p->fd>=0)close(p->fd);
    if(p->client)tinyx_client_destroy(p->client);
    memset(p,0,sizeof *p);p->fd=-1;
}
static int open_socket(int display)
{
    struct sockaddr_un a={.sun_family=AF_UNIX};
    if(mkdir("/tmp/.X11-unix",0700)&&errno!=EEXIST)return -1;
    if(snprintf(socket_path,sizeof socket_path,"/tmp/.X11-unix/X%d",display)>=(int)sizeof socket_path)return -1;
    strcpy(a.sun_path,socket_path);
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    if(bind(fd,(void*)&a,sizeof a)){close(fd);return -1;}
    socket_bound=1;
    if(chmod(socket_path,0600)||listen(fd,MAX_CLIENTS)){close(fd);return -1;}
    return fd;
}
static void accept_peer(void)
{
    int fd=accept4(listen_fd,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
    if(fd<0)return;
    for(int i=0;i<MAX_CLIENTS;i++)if(peers[i].fd<0){
        tinyx_client_config c;tinyx_client_config_init(&c);
        c.input_buffer_limit=16*1024;c.output_buffer_limit=32*1024;
        if(tinyx_client_open(server,&c,&peers[i].client)==TINYX_OK){peers[i].fd=fd;return;}
        break;
    }
    close(fd);
}
static int pump(struct peer *p,short events)
{
    if(events&(POLLERR|POLLNVAL))return -1;
    if((events&(POLLIN|POLLHUP))&&!p->in_len){
        ssize_t n=read(p->fd,p->in,sizeof p->in);
        if(n==0)return -1;
        if(n<0&&errno!=EAGAIN&&errno!=EINTR)return -1;
        if(n>0){p->in_off=0;p->in_len=n;}
    }
    if(p->in_len){
        size_t n=0;
        tinyx_status s=tinyx_client_send(p->client,p->in+p->in_off,p->in_len,&n);
        if(s!=TINYX_OK&&s!=TINYX_ERROR_WOULD_BLOCK)return -1;
        p->in_off+=n;p->in_len-=n;
    }
    if(!p->out_len){
        size_t n=0;
        tinyx_status s=tinyx_client_receive(p->client,p->out,sizeof p->out,&n);
        if(s!=TINYX_OK&&s!=TINYX_ERROR_WOULD_BLOCK&&s!=TINYX_ERROR_CLOSED)return -1;
        p->out_off=0;p->out_len=n;
    }
    if(p->out_len){
        ssize_t n=write(p->fd,p->out+p->out_off,p->out_len);
        if(n<0&&errno!=EAGAIN&&errno!=EINTR)return -1;
        if(n>0){p->out_off+=n;p->out_len-=n;}
    }
    if(tinyx_client_is_closed(p->client)&&!p->out_len&&!tinyx_client_receive_pending(p->client))return -1;
    return 0;
}
int main(int argc,char **argv)
{
    int display=0,rc=1,tty=0;
    const char *stage="arguments";
    struct termios original,raw;
    for(int i=0;i<MAX_CLIENTS;i++)peers[i].fd=-1;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--headless"))headless=1;
        else if(!strcmp(argv[i],"--display")&&i+1<argc)display=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--dump")&&i+1<argc){dump_path=argv[++i];want_dump=1;}
        else{fprintf(stderr,"usage: ccomp-x11 [--headless] [--display N] [--dump PPM]\n");return 2;}
    }
    if(display<0||display>99)return 2;
    fprintf(stderr,"X11 SERVER ENTER\n");
    umask(077);
    signal(SIGPIPE,SIG_IGN);signal(SIGINT,sig_stop);signal(SIGTERM,sig_stop);signal(SIGHUP,sig_stop);
    if(!headless){
        stage="tcgetattr";
        if(tcgetattr(0,&original))goto fail;
        raw=original;cfmakeraw(&raw);
        stage="tcsetattr";
        if(tcsetattr(0,TCSAFLUSH,&raw))goto fail;
        tty=1;
        stage="open /dev/ccomp";
        lcd=open("/dev/ccomp",O_WRONLY|O_CLOEXEC);if(lcd<0)goto fail;
    }else if(want_dump){
        test_panel=calloc(CC_W*CC_H,2);if(!test_panel)goto fail;
    }
    stage="TinyX config";
    tinyx_screen_config screen;tinyx_screen_config_init(&screen);
    screen.framebuffer.width=CC_W;screen.framebuffer.height=CC_H;
#ifdef TINYX_DP5_RGB332
    static const tinyx_visual_config native={TINYX_VISUAL_TRUE_COLOR,3,8,0xe0,0x1c,0x03};
#else
    static const tinyx_visual_config native={TINYX_VISUAL_TRUE_COLOR,6,64,0xf800,0x07e0,0x001f};
#endif
    static const tinyx_depth_config depths[]={{1,1,NULL,0},
        {TINYX_MEMORY_DISPLAY_DEPTH,TINYX_MEMORY_DISPLAY_BITS_PER_PIXEL,&native,1}};
    screen.depths=depths;screen.depth_count=2;screen.root_depth_index=1;
    screen.root_visual_index=0;
    tinyx_config config;tinyx_config_init(&config);config.initial_screen=&screen;
    config.host.monotonic_time_ms=now_ms;config.host.log=logger;
    tinyx_error error;
    stage="TinyX create";
    fprintf(stderr,"X11 SERVER CREATE\n");
    if(tinyx_server_create(&config,&server,&error)!=TINYX_OK){fprintf(stderr,"TinyX: %s\n",error.message);goto fail;}
    stage="native framebuffer";
    if(tinyx_server_get_framebuffer(server,&fb)!=TINYX_OK ||
       fb.depth!=TINYX_MEMORY_DISPLAY_DEPTH ||
       fb.bits_per_pixel!=TINYX_MEMORY_DISPLAY_BITS_PER_PIXEL ||
       fb.stride_bytes!=CC_W*TINYX_MEMORY_DISPLAY_BYTES_PER_PIXEL)goto fail;
    fprintf(stderr,"TinyX depth %u framebuffer %zu bytes\n",(unsigned)fb.depth,fb.size);
    stage="Azur setup";
    if(!azrp_cmdq_setup(128,8192))goto fail;
    shader=azrp_register_shader(shade,NULL);if(shader<0)goto fail;
    stage="X11 socket";
    listen_fd=open_socket(display);if(listen_fd<0){perror("X11 socket");goto fail;}
    fprintf(stderr,"X11 SERVER LISTEN\n");
    damage(0,0,CC_W,CC_H);
    tinyx_step_result step={.immediate_work=1};
    int stdin_open=1, touch_open=!headless, touch_error=0;
    uint32_t last_touch=0;
    int touch_probed=0;
    uint32_t last_present=now_ms(NULL)-PRESENT_INTERVAL_MS;
    while(!stopped){
        struct pollfd f[2+MAX_CLIENTS]={{listen_fd,POLLIN,0},{stdin_open?0:-1,POLLIN,0}};
        int timeout=step.immediate_work?0:step.next_timeout_ms==TINYX_NO_TIMEOUT?-1:
            (step.next_timeout_ms>10000?10000:(int)step.next_timeout_ms);
        for(int i=0;i<MAX_CLIENTS;i++){
            struct peer *p=&peers[i];
            f[i+2]=(struct pollfd){p->fd,0,0};
            if(p->fd<0)continue;
            if(!p->in_len)f[i+2].events|=POLLIN;else timeout=0;
            if(p->out_len||tinyx_client_receive_pending(p->client))f[i+2].events|=POLLOUT;
        }
        if(touch_open&&(timeout<0||timeout>30))timeout=30;
        /* Coalesce LCD damage between dispatch rounds. All TinyX
         * damage stays queued until the next present; never discard a
         * client's update. The LCD DMA must not monopolize each round. */
        uint32_t elapsed=now_ms(NULL)-last_present;
        int until_present=elapsed>=PRESENT_INTERVAL_MS?0:PRESENT_INTERVAL_MS-elapsed;
        if(!until_present)until_present=PRESENT_INTERVAL_MS;
        if(timeout<0||timeout>until_present)timeout=until_present;
        stage="poll";
        if(poll(f,2+MAX_CLIENTS,timeout)<0&&errno!=EINTR)goto fail;
        if(f[0].revents&POLLIN)accept_peer();
        if(f[1].revents&POLLIN){
            unsigned char b[128];ssize_t n=read(0,b,sizeof b);
            if(n<=0)stdin_open=0;else for(int i=0;i<n;i++)input(b[i]);
        }else if(f[1].revents&(POLLHUP|POLLERR))stdin_open=0;
        for(int i=0;i<MAX_CLIENTS;i++)if(peers[i].fd>=0&&pump(&peers[i],f[i+2].revents))drop(&peers[i]);
        if(touch_open && (!touch_probed || (uint32_t)(now_ms(NULL)-last_touch)>=30)){
            struct cc_touch t;
            last_touch=now_ms(NULL);
            int ret=ioctl(lcd,CC_GET_TOUCH,&t);
            if(!touch_probed){
                fprintf(stderr,"DP5 touch ioctl 0x%08lx: %s\n",(unsigned long)CC_GET_TOUCH,
                        ret<0?strerror(errno):"ready");
                touch_probed=1;
            }
            if(!ret){touch_input(&t);touch_error=0;}
            else if(errno==ENOTTY)touch_open=0;
            else if(!touch_error++){fprintf(stderr,"DP5 touch sample failed: %s\n",strerror(errno));}
        }
        stage="TinyX step";
        CHECK(tinyx_server_step(server,128,&step));
        stage="Azur repaint";
        if((uint32_t)(now_ms(NULL)-last_present)>=PRESENT_INTERVAL_MS){
            last_present=now_ms(NULL);
            if(repaint())goto fail;
        }
    }
    rc=0;
fail:
    if(rc)fprintf(stderr,"CCOMP X11 failed at %s: errno=%d (%s); TinyX: %s\n",
        stage,errno,strerror(errno),server?tinyx_server_last_error(server):"-");
    for(int i=0;i<MAX_CLIENTS;i++)drop(&peers[i]);
    if(listen_fd>=0)close(listen_fd);
    if(socket_bound)unlink(socket_path);
    if(server)tinyx_server_destroy(server);
    if(lcd>=0)close(lcd);
    if(tty)tcsetattr(0,TCSANOW,&original);
    free(test_panel);
    printf("CCOMP X11 EXIT %s frames=%lu windows=%lu pixels=%lu\n",rc?"ERROR":"OK",frames,windows,pixels);
    return rc;
}
