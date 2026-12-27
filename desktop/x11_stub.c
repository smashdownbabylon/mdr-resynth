/* Only to link against: the names the Linux view takes from the system's libX11.so.6. Not shipped. */
#define F(n) void n(void) {}
F(XInitThreads) F(XOpenDisplay) F(XCloseDisplay) F(XCreateSimpleWindow) F(XGetWindowAttributes) F(XCreateGC) F(XFreeGC) F(XSelectInput)
F(XMapWindow) F(XFlush) F(XPutImage) F(XPending) F(XNextEvent) F(XLookupString) F(XSetInputFocus) F(XCreateImage) F(XResizeWindow)
