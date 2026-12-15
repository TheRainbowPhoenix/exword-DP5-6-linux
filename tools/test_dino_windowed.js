/* Exercise the exact packaged Dino script in deterministic virtual time.
   This supplements, not replaces, the real ExQlem pixel/touch test. */
const assert=require("node:assert/strict"),fs=require("node:fs"),vm=require("node:vm");
let now=0,reads=0,updates=0,active=[],over=false,jump=false,marks=[],touch=false;
const g={C_WHITE:65535,C_BLACK:0,C_GREEN:2016,KEYEV_NONE:0,KEYEV_DOWN:1,KEYEV_TOUCH_DOWN:5,
 KEY_EXIT:116,KEY_ACON:100,KEY_EXE:21,KEY_5:50,KEY_UP:134,KEY_8:66,KEY_DOWN:117,KEY_2:34,
 image_rgb565:()=>1,width:()=>200,height:()=>152,ticks:()=>now,keydown:()=>0,
 getkeyevent:()=>{
   reads++;
   // Ten immediately returned events/iterations for each 50ms tick.
   if(reads%10===0)now+=50;
   if(reads===1)return {type:5};
   if(reads===100)return {type:5};
   if(reads>2500)return {type:1,key:116};
   return {type:0};
 },
 pollevent:()=>({type:0}),dclear:()=>{touch=false;marks=[];},
 drect:(x,y,r,b,c)=>{if(c===2016)touch=true;},
 dline:(x,y,x2,y2)=>{if(y===119)marks.push(x);},
 dimage:(x,y)=>{if(x===25&&y<94)jump=true;},
 dtext:(x,y,c,s)=>{if(s==="GAME OVER")over=true;},
 dupdate:()=>{updates++;if(touch)active.push({now,marks:marks.join(",")});}
};
vm.runInNewContext(fs.readFileSync(process.argv[2],"utf8"),{gint:g,Math},{timeout:2000});
assert(active.length>100,"game did not run");
assert(active[0].now===0,"touch did not start game");
assert(active.every((x,i)=>i===0||x.now-active[i-1].now>=50),"physics ran ahead of clock");
assert(active.some((x,i)=>i>0&&x.marks!==active[i-1].marks),"ground did not animate");
assert(jump,"touch jump was not applied");
assert(over,"obstacle collision no longer works");
console.log("DP5 DINO FIXED CLOCK, TOUCH START/JUMP, ANIMATION AND COLLISION PASS");
