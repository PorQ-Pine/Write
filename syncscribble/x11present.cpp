// Dirty-rect software present for X11 (ugui platformPresent() blits the entire framebuffer every frame)
#include "ugui/svggui_platform.h"
#include "ulib/platformutil.h"

#if PLATFORM_LINUX
#include <X11/Xlib.h>
#include <X11/Xutil.h>

void presentX11SW(int x, int y, int w, int h)
{
  unsigned long win = (unsigned long)platformGetNativeWindow();
  PlatformFramebuffer fb = platformGetSWFramebuffer();
  if(!win || !fb.pixels) {  // headless (WriteTest)
    platformPresent();
    return;
  }
  static Display* dpy = NULL;
  static XImage* img = NULL;
  static int imgw = 0, imgh = 0;
  if(!dpy) { dpy = XOpenDisplay(NULL); }
  if(!img || imgw != fb.width || imgh != fb.height) {
    if(img) { img->data = NULL; XDestroyImage(img); }  // data owned by platform
    img = XCreateImage(dpy, DefaultVisual(dpy, DefaultScreen(dpy)),
        DefaultDepth(dpy, DefaultScreen(dpy)), ZPixmap, 0, NULL, fb.width, fb.height, 32, 0);
    imgw = fb.width;  imgh = fb.height;
  }
  img->data = (char*)fb.pixels;
  XPutImage(dpy, win, DefaultGC(dpy, DefaultScreen(dpy)), img, x, y, x, y, w, h);
  XFlush(dpy);
  img->data = NULL;
}
#endif
