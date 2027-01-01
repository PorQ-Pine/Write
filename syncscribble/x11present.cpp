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

static Display* xdpy = NULL;
static GC xgc = NULL;
static bool useShm = false;
static int shmEventBase = -1;
static ShmBuffer bufs[2] = {};
static const int nbuf = 2;
static int nextbuf = 0;
static int shmw = 0, shmh = 0;

static void initXPresenter()
{
  if(xdpy) return;
  xdpy = XOpenDisplay(NULL);
  if(!xdpy) return;
  xgc = DefaultGC(xdpy, DefaultScreen(xdpy));
  useShm = XShmQueryExtension(xdpy);
  shmEventBase = useShm ? XShmGetEventBase(xdpy) : -1;
}

static void waitShmBuffer(int idx)
{
  while(bufs[idx].busy) {
    XEvent ev;
    XNextEvent(xdpy, &ev);
    if(ev.type == shmEventBase + ShmCompletion) {
      const XShmCompletionEvent* se = (const XShmCompletionEvent*)&ev;
      for(int i = 0; i < nbuf; ++i) {
        if(bufs[i].img && bufs[i].info.shmseg == se->shmseg) { bufs[i].busy = false; }
      }
    }
  }
}

// move the already-presented part of the window when the view pans (server-side copy)
void scrollX11SW(int x, int y, int w, int h, int dx, int dy)
{
  unsigned long win = (unsigned long)platformGetNativeWindow();
  if(!win) return;
  initXPresenter();
  if(!xdpy) return;
  if(dy != 0 && dx == 0) {
    int copyH = h - (dy < 0 ? -dy : dy);
    if(copyH <= 0) return;
    int sy = y + (dy > 0 ? 0 : -dy);
    int ty = y + (dy > 0 ? dy : 0);
    XCopyArea(xdpy, win, win, xgc, x, sy, w, copyH, x, ty);
  }
  else if(dx != 0 && dy == 0) {
    int copyW = w - (dx < 0 ? -dx : dx);
    if(copyW <= 0) return;
    int sx = x + (dx > 0 ? 0 : -dx);
    int tx = x + (dx > 0 ? dx : 0);
    XCopyArea(xdpy, win, win, xgc, sx, y, copyW, h, tx, y);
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
  initXPresenter();
  if(!xdpy) return;

  if(useShm) {
    if(shmw != fb.width || shmh != fb.height) {
      if(shmw > 0) {
        XSync(xdpy, False);  // old buffers may still be in use
        for(int i = 0; i < nbuf; ++i) {
          if(!bufs[i].img) continue;
          XShmDetach(xdpy, &bufs[i].info);
          bufs[i].img->data = NULL;  // data is shmaddr, not malloc'd by Xlib
          XDestroyImage(bufs[i].img);
          shmdt(bufs[i].info.shmaddr);
          bufs[i].img = NULL;
        }
      }
      for(int i = 0; i < nbuf; ++i) {
        XImage* img = XShmCreateImage(xdpy, DefaultVisual(xdpy, DefaultScreen(xdpy)),
            DefaultDepth(xdpy, DefaultScreen(xdpy)), ZPixmap, NULL, &bufs[i].info, fb.width, fb.height);
        bufs[i].img = img;
        bufs[i].info.shmid = shmget(IPC_PRIVATE, size_t(img->bytes_per_line)*img->height, IPC_CREAT | 0777);
        bufs[i].info.shmaddr = img->data = (char*)shmat(bufs[i].info.shmid, 0, 0);
        bufs[i].info.readOnly = False;
        XShmAttach(xdpy, &bufs[i].info);
        shmctl(bufs[i].info.shmid, IPC_RMID, 0);  // removed when detached
        bufs[i].busy = false;
      }
      shmw = fb.width;  shmh = fb.height;
      nextbuf = 0;
    }
    int i = nextbuf;
    nextbuf = (nextbuf + 1) % nbuf;
    waitShmBuffer(i);
    // copy only the dirty rect into the shared-memory image
    XImage* img = bufs[i].img;
    for(int row = y0; row < y1; ++row) {
      memcpy(img->data + size_t(row)*img->bytes_per_line + size_t(x0)*4,
          (const char*)fb.pixels + (size_t(row)*fb.width + x0)*4, size_t(x1 - x0)*4);
    }
    XShmPutImage(xdpy, win, xgc, img, x0, y0, x0, y0, x1 - x0, y1 - y0, True);
    bufs[i].busy = true;
    XFlush(xdpy);
  }
  else {
    static XImage* putImg = NULL;
    static int putw = 0, puth = 0;
    if(!putImg || putw != fb.width || puth != fb.height) {
      if(putImg) { putImg->data = NULL; XDestroyImage(putImg); }
      putImg = XCreateImage(xdpy, DefaultVisual(xdpy, DefaultScreen(xdpy)),
          DefaultDepth(xdpy, DefaultScreen(xdpy)), ZPixmap, 0, NULL, fb.width, fb.height, 32, 0);
      putw = fb.width;  puth = fb.height;
    }
    putImg->data = (char*)fb.pixels;
    XPutImage(xdpy, win, xgc, putImg, x0, y0, x0, y0, x1 - x0, y1 - y0);
    XFlush(xdpy);
    putImg->data = NULL;
  }
}
#endif
