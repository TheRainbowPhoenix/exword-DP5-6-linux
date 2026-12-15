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
// Keep the clock face static. Erase the previous hands only; their
// maximum radius stays strictly inside the tick ring.
var previous=-1;
function hands(s,cx,cy,r,erase){
    var pi=2*Math.PI;
    hand(cx,cy,r*.48,(s%43200)*pi/43200,erase?W:B);
    hand(cx,cy,r*.72,(s%3600)*pi/3600,erase?W:BLUE);
    hand(cx,cy,Math.max(1,r-8),(s%60)*pi/60,erase?W:R);
}
function draw(s,w,h,full){
    var cx=w/2|0,cy=(h-24)/2|0,r=Math.max(8,Math.min(cx-7,cy-5));
    if(full||previous<0){
        g.dclear(W);
        var pi=2*Math.PI;
        for(var i=0;i<60;i++){
            var a=i*pi/60,p=point(cx,cy,r,a);
            var q=point(cx,cy,r-(i%5===0?6:2),a);
            g.dline(p[0],p[1],q[0],q[1],B);
        }
    }else{
        hands(previous,cx,cy,r,true);
        g.drect(0,h-19,w-1,h-1,W);
    }
    hands(s,cx,cy,r,false);
    g.drect(cx-1,cy-1,cx+1,cy+1,B);
    var hh=(s/3600|0)%24,mm=(s/60|0)%60,ss=s%60;
    g.dtext(Math.max(2,cx-37),h-19,B,pad(hh)+":"+pad(mm)+":"+pad(ss)+" UTC");
    g.dupdate();previous=s;
}
for(;;){
    var e=g.getkeyevent(100);
    if(e.type===g.KEYEV_DOWN&&e.key===g.KEY_EXIT)break;
    var w=g.width(),h=g.height(),s=seconds();
    if(typeof g.redraw==="function"&&g.redraw())dirty=true;
    if(e.type===8||e.type===9)dirty=true;
    if(dirty||s!==last||w!==oldW||h!==oldH){
        draw(s,w,h,dirty||w!==oldW||h!==oldH);dirty=false;last=s;oldW=w;oldH=h;
    }
}
