var g=gint;
for (;;) {
  g.dclear(g.C_BLACK);
  g.dline(4,4,g.width()-5,g.height()-5,g.C_RED);
  g.dline(4,g.height()-5,g.width()-5,4,g.C_GREEN);
  g.dtext(8,18,g.C_WHITE,"MicroQuickJS X11");
  g.dupdate();
  var e=g.getkeyevent(100);
  if(e.type===g.KEYEV_DOWN&&e.key===g.KEY_EXIT)break;
}
