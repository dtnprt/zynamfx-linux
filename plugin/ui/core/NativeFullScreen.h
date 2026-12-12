// Real full screen for the standalone window. JUCE's setFullScreen only
// maximises on Linux (it keeps the title bar and panels); this asks the
// window manager for _NET_WM_STATE_FULLSCREEN instead. Elsewhere it reports
// false and the caller falls back to JUCE.
#pragma once

namespace t3k::ui::native {

// nativeHandle is ComponentPeer::getNativeHandle() of the top-level window.
// Returns false when not supported (non-X11 platforms, no display).
bool toggleFullScreen(void* nativeHandle);

}  // namespace t3k::ui::native
