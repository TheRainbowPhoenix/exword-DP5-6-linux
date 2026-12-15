var g=gint,dirty=true,oldW=0,oldH=0;
for (;;) {
  var e=g.getkeyevent(100);
  if(e.type===g.KEYEV_DOWN&&e.key===g.KEY_EXIT)break;
  var w=g.width(),h=g.height();
  if(typeof g.redraw==="function"?g.redraw():true)dirty=true;
  if(w!==oldW||h!==oldH)dirty=true;
  if(!dirty)continue;
  g.dclear(g.C_BLACK);
  g.dline(4,4,w-5,h-5,g.C_RED);
  g.dline(4,h-5,w-5,4,g.C_GREEN);
  g.dtext(8,18,g.C_WHITE,"MicroQuickJS X11");
  g.dupdate();dirty=false;oldW=w;oldH=h;
}
