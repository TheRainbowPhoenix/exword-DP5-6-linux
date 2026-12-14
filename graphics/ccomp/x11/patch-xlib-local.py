#!/usr/bin/env python3
"""Skip credential discovery only for the explicit owner-only DP5 local display.

Preserve Xlib/XCB protocol and remote authentication. This is not a
general no-auth Xlib build. Work on the verified libX11 release source.
"""
from pathlib import Path
import sys
root = Path(sys.argv[1])
p = root / "src/xcb_disp.c"
s = p.read_text()
marker = "/* DP5_LOCAL_EXPLICIT_AUTH */"
if marker not in s:
    old = """	if(xauth.name && xauth.data)
		c = xcb_connect_to_display_with_auth_info(display, &xauth, NULL);
	else
		c = xcb_connect(display, NULL);"""
    new = """	/* DP5_LOCAL_EXPLICIT_AUTH */
	if (xauth.name && xauth.data)
		c = xcb_connect_to_display_with_auth_info(display, &xauth, NULL);
	else {
		const char *chosen = display && *display ? display : getenv("DISPLAY");
		const char *authority = getenv("XAUTHORITY");
		const char *local = getenv("DP5_X11_LOCAL_NOAUTH");
		if (chosen && !strcmp(chosen, ":0") &&
		    authority && !strcmp(authority, "/dev/null") &&
		    local && !strcmp(local, "1")) {
			xcb_auth_info_t empty = {0};
			c = xcb_connect_to_display_with_auth_info(display, &empty, NULL);
		} else
			c = xcb_connect(display, NULL);
	}"""
    assert s.count(old) == 1, "unexpected Xlib connection path"
    s = s.replace(old, new)
    # XOpenDisplay can call cleanup even if allocating dpy->xcb failed.
    old = "void _XFreeX11XCBStructure(Display *dpy)\n{"
    assert s.count(old) == 1
    s = s.replace(old, old + "\n\tif (!dpy->xcb)\n\t\treturn;")
    old = "\tdpy->fd = xcb_get_file_descriptor(c);"
    new = """\tif (xcb_connection_has_error(c)) {
\t\tfprintf(stderr, "DP5 XCB connection error %d\\\\n", xcb_connection_has_error(c));
\t\tdpy->xcb->connection = c;
\t\treturn 0;
\t}
\tdpy->fd = xcb_get_file_descriptor(c);"""
    assert s.count(old) == 1
    s = s.replace(old, new)
    p.write_text(s)
p = root / "src/OpenDis.c"
s = p.read_text()
old = "xcb_connection_t *connection = dpy->xcb->connection;"
new = "xcb_connection_t *connection = dpy->xcb ? dpy->xcb->connection : NULL;"
if new not in s:
    assert s.count(old) == 1, "unexpected Xlib OOM cleanup"
    p.write_text(s.replace(old, new))
