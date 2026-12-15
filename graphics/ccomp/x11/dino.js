/* DINO.JS - Small ES5-friendly Dino Run using cached native RGB565 sprites.
   EXE/5 starts, UP/8 jumps, DOWN/2 ducks, EXIT quits. */
var g=gint,WHITE=g.C_WHITE,BLACK=g.C_BLACK;
var RUN1=["      #### ","      ## ##","      #####"," #   ##### "," ##########"," ##########","  ######## ","   #   #   ","   ##      "];
var RUN2=["      #### ","      ## ##","      #####"," #   ##### "," ##########"," ##########","  ######## ","   #   #   ","       ##  "];
var DUCK=["           ","           ","           ","      #####"," ##########","###########"," ##########","  #      # "];
var CACTUS=["  #  ","  # #","# # #","# # #","#####","  #  ","  #  "];
function sprite(rows,scale){
  var width=rows[0].length*scale,height=rows.length*scale,pixels=[];
  for(var y=0;y<height;y++)for(var x=0;x<width;x++)
    pixels.push(rows[(y/scale)|0].charAt((x/scale)|0)==="#"?BLACK:WHITE);
  return g.image_rgb565(width,height,pixels);
}
var run=[sprite(RUN1,2),sprite(RUN2,2)],duck=sprite(DUCK,2),cactus=sprite(CACTUS,2);
/* Windowed simulation: never advance physics merely because X11
   delivered another event. First obstacle has six seconds of grace. */
var frame=0,score=0,high=0,state=0;
var py=0,vy=0,jumping=false,obstacles=[],spawn=120,running=true;
var last=g.ticks(),jumpPending=false,STEP=50,oldW=0,oldH=0,dirty=true;
function reset(){
  state=1;score=0;py=0;vy=0;jumping=false;obstacles=[];
  spawn=120;frame=0;last=g.ticks();jumpPending=false;dirty=true;
}
function collision(ax,ay,aw,ah,bx,by,bw,bh){
  return ax<bx+bw&&ax+aw>bx&&ay<by+bh&&ay+ah>by;
}
// Preserve the static playfield; only erase old sprite bounds, then
// redraw sprites, track and changed score. Full clear only on exposure,
// resize, or state transition; no full-window backing pixmap.
var paintedState=-1,paintedW=0,paintedH=0,paintedScore=-1;
var oldY=0,oldHeight=0,oldObstacles=[];
function draw(w,h,ground,ducking,exposed){
  var full=exposed||state!==paintedState||w!==paintedW||h!==paintedH;
  if(full){g.dclear(WHITE);g.dline(0,ground,w-1,ground,BLACK);}
  else if(state===1){
    if(oldHeight)g.drect(25,oldY,46,oldY+oldHeight-1,WHITE);
    for(var k=0;k<oldObstacles.length;k++)
      g.drect(oldObstacles[k],ground-14,oldObstacles[k]+9,ground-1,WHITE);
    g.drect(0,ground+7,w-1,ground+7,WHITE);
  }
  if(state===0){
    g.dtext(Math.max(4,(w-48)/2|0),Math.max(14,(h/2|0)-18),BLACK,"DINO RUN");
    g.dtext(Math.max(4,(w-102)/2|0),Math.max(26,h/2|0),BLACK,"Tap to start");
  }else{
    if(state===1){
      g.drect(4,4,11,11,g.C_GREEN);
      for(var x=-(frame*3%24);x<w;x+=24)
        g.dline(x,ground+7,x+8,ground+7,BLACK);
    }
    var crouch=ducking&&!jumping;
    oldHeight=crouch?16:18;oldY=ground-oldHeight+(crouch?0:py);
    g.dimage(25,oldY,crouch?duck:run[(frame/5|0)%2]);
    for(var j=0;j<obstacles.length;j++)g.dimage(obstacles[j],ground-14,cactus);
    if(full||score!==paintedScore){
      g.drect(16,4,w-1,16,WHITE);
      g.dtext(16,4,BLACK,"Score: "+score);
    }
  }
  if(state===2){
    g.dtext(Math.max(4,(w-54)/2|0),Math.max(20,(h/2|0)-12),BLACK,"GAME OVER");
    g.dtext(4,Math.max(32,(h/2|0)+5),BLACK,"Tap to restart");
  }
  g.dupdate();
  oldObstacles=obstacles;paintedState=state;paintedW=w;paintedH=h;paintedScore=score;
}
while(running){
  var ev=g.getkeyevent(30),doJump=false,doStart=false;
  // Bound input draining so floods cannot starve the frame timer.
  for(var events=0;ev.type!==g.KEYEV_NONE&&events<32;events++){
    if(ev.type===g.KEYEV_TOUCH_DOWN){if(state!==1)doStart=true;else doJump=true;}
    if(ev.type===g.KEYEV_DOWN){
      if(ev.key===g.KEY_EXIT||ev.key===g.KEY_ACON)running=false;
      if(ev.key===g.KEY_EXE||ev.key===g.KEY_5)doStart=true;
      if(ev.key===g.KEY_UP||ev.key===g.KEY_8)doJump=true;
    }
    ev=g.pollevent();
  }
  if(!running)break;
  if(state!==1&&doStart)reset();
  if(state===1&&doJump)jumpPending=true;
  var w=g.width(),h=g.height(),ground=Math.max(24,h-40);
  if(w!==oldW||h!==oldH){oldW=w;oldH=h;dirty=true;}
  var ducking=g.keydown(g.KEY_DOWN)||g.keydown(g.KEY_2);
  var now=g.ticks();
  if(state===1&&((now-last)>>>0)>=STEP){
    // No catch-up burst after a pause or blocking X request.
    last=now;frame++;dirty=true;
    if(jumpPending&&!jumping){vy=-11;jumping=true;}
    jumpPending=false;
    py+=vy;
    if(py<0)vy+=1;else{py=0;vy=0;jumping=false;}
    if(--spawn<=0){obstacles.push(w);spawn=45+((Math.random()*35)|0);}
    var remaining=[];
    for(var k=0;k<obstacles.length;k++){
      var ox=obstacles[k]-4,ph=ducking&&!jumping?16:18;
      if(collision(25,ground-ph+py,20,ph,ox,ground-14,10,14)){
        state=2;if(score>high)high=score;
      }
      if(ox>-24)remaining.push(ox);else score++;
    }
    obstacles=remaining;
  }
  // Redraw a stopped game too, so exposure after overlapping windows
  // is repaired even with the legacy API's non-expose event interface.
  var exposed=typeof g.redraw==="function"?g.redraw():state!==1;
  if(exposed)dirty=true;
  if(dirty){draw(w,h,ground,ducking,exposed);dirty=false;}
}
