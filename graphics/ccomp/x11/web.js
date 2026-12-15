/* Text-only HTTP viewer: never evaluates downloaded code. */
var g=gint,url=scriptArgs[0]||"http://192.168.77.1:8081/";
var body=net.get(url);
print(body);
var txt=body.replace(/<[^>]*>/g," ").replace(/\s+/g," "), offset=0,dirty=true,oldW=0,oldH=0;
for (;;) {
  var cols=Math.max(8,((g.width()-16)/6)|0), rows=Math.max(1,((g.height()-32)/12)|0);
  var w=g.width(),h=g.height();
  if(typeof g.redraw==="function"?g.redraw():true)dirty=true;
  if(dirty||w!==oldW||h!==oldH){
    g.dclear(g.C_WHITE);
    g.dtext(8,14,g.C_BLUE,"HTTP text viewer");
    for(var i=0;i<rows;i++)g.dtext(8,28+i*12,g.C_BLACK,txt.substring(offset+i*cols,offset+(i+1)*cols));
    g.dupdate();dirty=false;oldW=w;oldH=h;
  }
  var e=g.getkeyevent(100);
  if(e.type===g.KEYEV_DOWN){
    if(e.key===g.KEY_EXIT)break;
    if(e.key===g.KEY_DOWN)offset=Math.min(Math.max(0,txt.length-cols),offset+cols);
    if(e.key===g.KEY_UP)offset=Math.max(0,offset-cols);
  }
  if(e.type===g.KEYEV_TOUCH_DOWN)offset=e.y>g.height()/2?Math.min(Math.max(0,txt.length-cols),offset+cols):Math.max(0,offset-cols);
  if(e.type===g.KEYEV_TOUCH_DOWN||e.type===g.KEYEV_DOWN)dirty=true;
}
