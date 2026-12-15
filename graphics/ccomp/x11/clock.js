/* Analog UTC clock in one ordinary X11 window. */
var g=gint, W=g.C_WHITE, B=g.C_BLACK, R=g.C_RED, BLUE=g.C_BLUE;
var start=g.ticks(), initial=scriptArgs.length?+scriptArgs[0]:0;
var last=-1, oldW=0,oldH=0,dirty=true;
function seconds(){
    // Optional seed supports replay on old native Linux interpreters.
    // On DP5 default to the kernel's actual UTC wall clock.
    return typeof g.walltime==="function" ? g.walltime() :
      (initial+Math.floor(((g.ticks()-start)>>>0)/1000))%86400;
}
function point(cx,cy,r,a){
    return [(cx+r*Math.sin(a))|0,(cy-r*Math.cos(a))|0];
}
function hand(cx,cy,r,a,color){
    var p=point(cx,cy,r,a);
    g.dline(cx,cy,p[0],p[1],color);
}
function pad(n){return n<10?"0"+n:""+n;}
function draw(s,w,h){
    g.dclear(W);
    var cx=w/2|0,cy=(h-24)/2|0,r=Math.max(8,Math.min(cx-7,cy-5));
    var pi=2*Math.PI;
    for(var i=0;i<60;i++){
        var a=i*pi/60, p=point(cx,cy,r,a);
        var q=point(cx,cy,r-(i%5===0?6:2),a);
        g.dline(p[0],p[1],q[0],q[1],B);
    }
    var hh=(s/3600|0)%24,mm=(s/60|0)%60,ss=s%60;
    hand(cx,cy,r*.48,(s%43200)*pi/43200,B);
    hand(cx,cy,r*.72,(s%3600)*pi/3600,BLUE);
    hand(cx,cy,r*.90,ss*pi/60,R);
    g.drect(cx-1,cy-1,cx+1,cy+1,B);
    g.dtext(Math.max(2,cx-37),h-19,B,pad(hh)+":"+pad(mm)+":"+pad(ss)+" UTC");
    g.dupdate();
}
for(;;){
    var e=g.getkeyevent(100);
    if(e.type===g.KEYEV_DOWN&&e.key===g.KEY_EXIT)break;
    var w=g.width(),h=g.height(),s=seconds();
    if(typeof g.redraw==="function"&&g.redraw())dirty=true;
    if(e.type===8||e.type===9)dirty=true;
    if(dirty||s!==last||w!==oldW||h!==oldH){
        draw(s,w,h);dirty=false;last=s;oldW=w;oldH=h;
    }
}
