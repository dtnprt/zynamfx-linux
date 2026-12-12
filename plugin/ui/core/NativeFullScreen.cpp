// Kept free of JUCE headers: Xlib's macros (None, Bool, Status, ...) clash
// with JUCE's names.
#include "NativeFullScreen.h"

#if defined(__linux__)
#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <cstdint>

namespace t3k::ui::native {

bool toggleFullScreen(void* nativeHandle) {
  if (nativeHandle == nullptr) return false;
  Display* display = XOpenDisplay(nullptr);
  if (display == nullptr) return false;
  const auto window = static_cast<Window>(reinterpret_cast<std::uintptr_t>(nativeHandle));
  const Atom state = XInternAtom(display, "_NET_WM_STATE", False);
  const Atom fullScreen = XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False);

  // Is it full screen now?
  bool isFull = false;
  Atom type = 0;
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(display, window, state, 0, 64, False, XA_ATOM, &type, &format, &count, &after,
                         &data) == Success &&
      data != nullptr) {
    const auto* atoms = reinterpret_cast<const Atom*>(data);
    for (unsigned long i = 0; i < count; ++i)
      if (atoms[i] == fullScreen) isFull = true;
    XFree(data);
  }

  XEvent event{};
  event.xclient.type = ClientMessage;
  event.xclient.window = window;
  event.xclient.message_type = state;
  event.xclient.format = 32;
  event.xclient.data.l[0] = isFull ? 0 : 1;  // _NET_WM_STATE_REMOVE / _ADD
  event.xclient.data.l[1] = static_cast<long>(fullScreen);
  event.xclient.data.l[2] = 0;
  event.xclient.data.l[3] = 1;  // normal application
  XSendEvent(display, DefaultRootWindow(display), False, SubstructureRedirectMask | SubstructureNotifyMask,
             &event);
  XFlush(display);
  XCloseDisplay(display);
  return true;
}

}  // namespace t3k::ui::native

#else

namespace t3k::ui::native {
bool toggleFullScreen(void*) { return false; }
}  // namespace t3k::ui::native

#endif
