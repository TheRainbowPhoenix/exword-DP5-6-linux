#!/usr/bin/env python3
"""Reuse the pinned Edelweiss ROM builder, with a Linux-specific GC thread tag."""
import pathlib,sys,re
fork,engine,out=map(pathlib.Path,sys.argv[1:])
sys.path.insert(0,str(fork/"tools"))
import make_stdlib as m
supported=set("dclear dtext drect dpixel dline dupdate getkeyevent pollevent keydown width height wait image_rgb565 dimage".split())
m.GINT_PROPS="\n".join(line for line in m.GINT_PROPS.splitlines()
    if not (match:=re.search(r'JS_CFUNC_DEF\("([^"]+)"',line)) or match[1] in supported)
m.GINT_PROPS += """
static const JSPropDef linux_net_props[] = {
    JS_CFUNC_DEF("get", 1, js_net_get),
    JS_PROP_END,
};
static const JSClassDef linux_net_obj = JS_OBJECT_DEF("net", linux_net_props);
"""
out.mkdir(parents=True,exist_ok=True)
p=out/"port_stdlib.c"
m.prepare(engine/"mqjs_stdlib.c",p)
s=p.read_text()
marker='JS_PROP_CLASS_DEF("gint", &exword_gint_obj),'
assert s.count(marker)==1
p.write_text(s.replace(marker,marker+'\n    JS_PROP_CLASS_DEF("net", &linux_net_obj),'))
s=(engine/"mquickjs.c").read_text()
a=s.index("static JSValue js_value_from_pval(")
b=s.index("static void gc_thread_pointer(",a)
preamble=s[a:b]
assert "return JS_VALUE_FROM_PTR(pval);" in preamble and "return JS_VALUE_TO_PTR(val);" in preamble
# On 32-bit big-endian Linux, user pointers have bit 31 clear.
# The GC's temporary reference chain must use the native gc_mark bit,
# not the low pointer tag (which can also occur in a block header).
preamble=preamble.replace("return JS_VALUE_FROM_PTR(pval);",
    "assert(!((uintptr_t)pval & 0x80000000u));\n    return JS_VALUE_FROM_PTR(pval) | 0x80000000u;")
preamble=preamble.replace("return JS_VALUE_TO_PTR(val);","return JS_VALUE_TO_PTR(val & 0x7fffffffu);")
s=s[:a]+preamble+s[b:]
a=s.index("static void gc_update_threaded_pointers(")
b=s.index("\n}",a)+2
part=s[a:b]
assert part.count("JS_IsPtr(val)")==2
s=s[:a]+part.replace("JS_IsPtr(val)","(val & 0x80000000u)")+s[b:]
(out/"mquickjs.c").write_text(s)
d=(fork/"examples/DINO.JS").read_text()
d=d.replace("g.DWIDTH","g.width()").replace("g.DHEIGHT","g.height()")
d=d.replace("while(running){","while(running){\n  ground=g.height()-40;")
d=d.replace("if(ev.type===g.KEYEV_DOWN){","if(ev.type===g.KEYEV_TOUCH_DOWN){if(state!==1)doStart=true;else doJump=true;}\n    if(ev.type===g.KEYEV_DOWN){")
d=d.replace("EXE to start | EXIT quits","Tap to start | F4 quits")
(out/"DINO.JS").write_text(d)
