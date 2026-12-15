#!/usr/bin/env python3
"""Reuse the pinned Edelweiss ROM builder, with a Linux-specific GC thread tag."""
import pathlib,sys,re
fork,engine,out=map(pathlib.Path,sys.argv[1:])
sys.path.insert(0,str(fork/"tools"))
import make_stdlib as m
supported=set("dclear dtext drect dpixel dline dupdate getkeyevent pollevent keydown width height wait ticks image_rgb565 dimage".split())
m.GINT_PROPS="\n".join(line for line in m.GINT_PROPS.splitlines()
    if not (match:=re.search(r'JS_CFUNC_DEF\("([^"]+)"',line)) or match[1] in supported)
needle="    JS_PROP_END,\n};\nstatic const JSClassDef exword_gint_obj"
assert m.GINT_PROPS.count(needle)==1
m.GINT_PROPS=m.GINT_PROPS.replace(needle,
    '    JS_CFUNC_DEF("redraw", 0, js_gint_redraw),\n'
    '    JS_CFUNC_DEF("walltime", 0, js_gint_walltime),\n'+needle)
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
# The DP5 windowed game uses the same upstream sprites and controls,
# but a fixed-time simulation and small-window layout. Keep it as a
# real JS source file so the host can execute it in regression tests.
d=pathlib.Path(__file__).resolve().parents[1]/"graphics/ccomp/x11/dino.js"
(out/"DINO.JS").write_bytes(d.read_bytes())
