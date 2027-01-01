// Dirty-rect software present for X11 (ugui platformPresent() blits the entire framebuffer every frame)
#include "ugui/svggui_platform.h"
#include "ulib/platformutil.h"

#if PLATFORM_LINUX
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <sys/ipc.h>
#include <sys/shm.h>

struct ShmBuffer { XImage* img; XShmSegmentInfo info; bool busy; };

static void waitShmBuffer(Display* dpy, int eventBase, ShmBuffer* bufs, int nbuf, int idx)
{
  while(bufs[idx].busy) {
    XEvent ev;
    XNextEvent(dpy, &ev);
    if(ev.type == eventBase + ShmCompletion) {
      const XShmCompletionEvent* se = (const XShmCompletionEvent*)&ev;
      for(int i = 0; i < nbuf; ++i) {
        if(bufs[i].img && bufs[i].info.shmseg == se->shmseg) { bufs[i].busy = false; }
      }
    }
  }
}

void presentX11SW(int x, int y, int w, int h)
{
  unsigned long win = (unsigned long)platformGetNativeWindow();
  PlatformFramebuffer fb = platformGetSWFramebuffer();
  if(!win || !fb.pixels || w <= 0 || h <= 0) {  // headless (WriteTest)
    platformPresent();
    return;
  }
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + w > fb.width ? fb.width : x + w;
  int y1 = y + h > fb.height ? fb.height : y + h;
  if(x1 <= x0 || y1 <= y0) return;

  static Display* dpy = NULL;
  static GC gc = NULL;
  static bool useShm = false;
  static int eventBase = -1;
  static ShmBuffer bufs[2] = {};
  static int nbuf = 2;
  static int nextbuf = 0;
  static int shmw = 0, shmh = 0;
  if(!dpy) {
    dpy = XOpenDisplay(NULL);
    gc = DefaultGC(dpy, DefaultScreen(dpy));
    useShm = XShmQueryExtension(dpy);
    eventBase = useShm ? XShmGetEventBase(dpy) : -1;
  }

  if(useShm) {
    if(shmw != fb.width || shmh != fb.height) {
      if(shmw > 0) {
        XSync(dpy, False);  // old buffers may still be in use
        for(int i = 0; i < nbuf; ++i) {
          if(!bufs[i].img) continue;
          XShmDetach(dpy, &bufs[i].info);
          bufs[i].img->data = NULL;  // data is shmaddr, not malloc'd by Xlib
          XDestroyImage(bufs[i].img);
          shmdt(bufs[i].info.shmaddr);
          bufs[i].img = NULL;
        }
      }
      for(int i = 0; i < nbuf; ++i) {
        XImage* img = XShmCreateImage(dpy, DefaultVisual(dpy, DefaultScreen(dpy)),
            DefaultDepth(dpy, DefaultScreen(dpy)), ZPixmap, NULL, &bufs[i].info, fb.width, fb.height);
        bufs[i].img = img;
        bufs[i].info.shmid = shmget(IPC_PRIVATE, size_t(img->bytes_per_line)*img->height, IPC_CREAT | 0777);
        bufs[i].info.shmaddr = img->data = (char*)shmat(bufs[i].info.shmid, 0, 0);
        bufs[i].info.readOnly = False;
        XShmAttach(dpy, &bufs[i].info);
        shmctl(bufs[i].info.shmid, IPC_RMID, 0);  // removed when detached
        bufs[i].busy = false;
      }
      shmw = fb.width;  shmh = fb.height;
      nextbuf = 0;
    }
    int i = nextbuf;
    nextbuf = (nextbuf + 1) % nbuf;
    waitShmBuffer(dpy, eventBase, bufs, nbuf, i);
    // copy only the dirty rect into the shared-memory image
    XImage* img = bufs[i].img;
    for(int row = y0; row < y1; ++row) {
      memcpy(img->data + size_t(row)*img->bytes_per_line + size_t(x0)*4,
          (const char*)fb.pixels + (size_t(row)*fb.width + x0)*4, size_t(x1 - x0)*4);
    }
    XShmPutImage(dpy, win, gc, img, x0, y0, x0, y0, x1 - x0, y1 - y0, True);
    bufs[i].busy = true;
    XFlush(dpy);
  }
  else {
    static XImage* putImg = NULL;
    static int putw = 0, puth = 0;
    if(!putImg || putw != fb.width || puth != fb.height) {
      if(putImg) { putImg->data = NULL; XDestroyImage(putImg); }
      putImg = XCreateImage(dpy, DefaultVisual(dpy, DefaultScreen(dpy)),
          DefaultDepth(dpy, DefaultScreen(dpy)), ZPixmap, 0, NULL, fb.width, fb.height, 32, 0);
      putw = fb.width;  puth = fb.height;
    }
    putImg->data = (char*)fb.pixels;
    XPutImage(dpy, win, gc, putImg, x0, y0, x0, y0, x1 - x0, y1 - y0);
    XFlush(dpy);
    putImg->data = NULL;
  }
}
#endif
