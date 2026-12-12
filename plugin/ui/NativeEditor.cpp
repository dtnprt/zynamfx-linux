#include "NativeEditor.h"

#include "core/Fonts.h"
#include "core/NativeFullScreen.h"
#include "core/Theme.h"

namespace t3k::ui {

namespace {

// Bring-up trace lines share one prefix so a user's log can be grepped for
// the editor's stages next to the "[Processor]" / "[Restore]" ones.
void trace(const juce::String& message) { juce::Logger::writeToLog("[Editor] " + message); }

juce::String formatScale(double scale) { return juce::String(scale, 2) + "x"; }

// "Direct2D" / "Software Renderer" on Windows; the index is opaque without
// the peer's own names, so fall back to it only when the list is empty.
juce::String rendererName(const juce::ComponentPeer& peer) {
  const auto engines = const_cast<juce::ComponentPeer&>(peer).getAvailableRenderingEngines();
  const int index = peer.getCurrentRenderingEngine();
  if (juce::isPositiveAndBelow(index, engines.size())) return engines[index];
  return "engine " + juce::String(index) + " of " + juce::String(engines.size());
}

}  // namespace

NativeEditor::Trace::Trace(const TONE3000Processor& processor) {
  // Everything a Windows-10-vs-11 / host-specific report needs in one line:
  // OS, JUCE, plugin format + host, and the display scale the peer will be
  // created at (DPI is the usual suspect when only one machine crashes).
  juce::String line = "Constructing: " + juce::SystemStats::getOperatingSystemName() +
                      (juce::SystemStats::isOperatingSystem64Bit() ? " (64-bit)" : " (32-bit)") +
                      " | JUCE " + juce::SystemStats::getJUCEVersion().fromFirstOccurrenceOf("v", false, false) +
                      " | " + juce::AudioProcessor::getWrapperTypeDescription(processor.wrapperType) +
                      " in " + juce::String(juce::PluginHostType().getHostDescription());
  const auto& displays = juce::Desktop::getInstance().getDisplays();
  if (const auto* display = displays.getPrimaryDisplay()) {
    line << " | display " << juce::roundToInt(display->logicalBounds.getWidth()) << "x"
         << juce::roundToInt(display->logicalBounds.getHeight()) << " @ " << formatScale(display->scale)
         << " (dpi " << juce::roundToInt(display->dpi) << ")";
  } else {
    line << " | display: none";
  }
  line << " | displays " << displays.displays.size()
       << " | globalScale " << formatScale(juce::Desktop::getInstance().getGlobalScaleFactor());
  trace(line);
}

NativeEditor::FontsReady::FontsReady() {
  // Resolving these touches the OS font system (DirectWrite on Windows) and
  // decodes the embedded faces; if that is where a machine dies, the log
  // stops between "Constructing" and this line.
  const auto sans = Fonts::sans(14.0f);
  const auto mono = Fonts::mono(14.0f);
  trace("Fonts ready: sans=" + sans.getTypefaceName() +
        (sans.getTypefacePtr() != nullptr ? "" : " (NULL TYPEFACE)") + " | mono=" +
        mono.getTypefaceName() + (mono.getTypefacePtr() != nullptr ? "" : " (NULL TYPEFACE)"));
}

void NativeEditor::logPeerAttached() {
  // Once per native window: hosts can re-parent the editor (and the
  // standalone flips its title bar, see parentHierarchyChanged), each of
  // which may hand us a new peer with a different renderer or scale.
  auto* peer = getPeer();
  if (peer == nullptr || peer == loggedPeer_) return;
  const bool reattached = loggedPeer_ != nullptr;
  loggedPeer_ = peer;
  trace(juce::String(reattached ? "Peer re-attached" : "Peer attached") +
        ": renderer=" + rendererName(*peer) +
        " | platformScale " + formatScale(peer->getPlatformScaleFactor()) +
        " | editor " + juce::String(getWidth()) + "x" + juce::String(getHeight()) +
        " | peerBounds " + peer->getBounds().toString());
}

NativeEditor::NativeEditor(TONE3000Processor& owner)
    : AudioProcessorEditor(&owner),
      trace_(owner),
      processor_(owner),
      backend_(owner, *this),
      prefs_(&prefsFile_->file, &prefsFile_->lock),
      session_(backend_, prefs_, http_, Tone3000Session::Config::fromBuild()),
      services_(backend_, session_, *this, prefs_),
      root_(services_) {
  // Dark-theme every JUCE-drawn surface outside the root (standalone audio
  // settings dialog etc.). SharedResourcePointer keeps one instance across
  // plugin instances in the same process.
  juce::LookAndFeel::setDefaultLookAndFeel(&darkLookAndFeel_.get());
  setOpaque(true);
  addAndMakeVisible(root_);
  // Nothing polls or repaints while the window is minimised or the editor
  // hidden (isShowing covers both); visibilityChanged /
  // parentHierarchyChanged wake the clock when it is back.
  services_.clock.visible = [this] { return isShowing(); };
  // extraContentHeight_ is already set: the root reported its chrome from
  // its constructor (see setExtraContentHeight).

  services_.zoom.onRequest = [this](double zoom) { setZoom(zoom); };

#if JUCE_IOS
  // iOS gets one fixed, full-screen window: no corner drags, no host resize
  // request, no persisted scale. The kiosk window hands us its bounds and the
  // root letterboxes into them (see fitRoot).
  zoom_ = 1.0;
  setSize(design::kWidth, designHeight());
  setResizable(false, false);
#else
  setResizable(true, true);
  // The saved zoom (older sessions stored the window's scale, which is the
  // same thing for them), capped so the design box fits the screen.
  zoom_ = juce::jlimit(Zoom::kMin, juce::jmax(Zoom::kMin, maxFittingZoom()), processor_.editorScale.load());
  services_.zoom.setUser(zoom_);
  updateResizeConstraints();
  // The saved window size, at least the design box at this zoom; the
  // standalone also keeps it on screen.
  int w = processor_.editorWidth.load(), h = processor_.editorHeight.load();
  if (w <= 0 || h <= 0) {
    w = juce::roundToInt(design::kWidth * zoom_);
    h = juce::roundToInt(designHeight() * zoom_);
  }
  w = juce::jmax(w, juce::roundToInt(design::kWidth * zoom_));
  h = juce::jmax(h, juce::roundToInt(designHeight() * zoom_));
  if (const auto area = usableScreenArea(); !area.isEmpty()) {
    w = juce::jmin(w, area.getWidth());
    h = juce::jmin(h, area.getHeight());
  }
  restoringSize_ = true;
  setSize(w, h);
  restoringSize_ = false;
#endif
  // Separates a crash inside PluginRoot's construction (log stops at "Fonts
  // ready") from one in the host's window attach (stops here).
  trace("Constructed: " + juce::String(getWidth()) + "x" + juce::String(getHeight()));
}

NativeEditor::~NativeEditor() = default;

juce::Rectangle<int> NativeEditor::usableScreenArea() const {
  // In a DAW the host owns the plugin window.
  if (!StandaloneAudioSettings::isAvailable()) return {};
  const auto& displays = juce::Desktop::getInstance().getDisplays();
  const auto* display = isShowing() ? displays.getDisplayForRect(getScreenBounds()) : displays.getPrimaryDisplay();
  if (display == nullptr) return {};
  // Headroom for the native title bar (GitHub issue #43; Mutter's 2x title
  // bar is 37 logical px).
  constexpr int titleBarAllowance = 40;
  return display->userBounds.getSmallestIntegerContainer().withTrimmedTop(titleBarAllowance);
}

double NativeEditor::maxFittingZoom() const {
  const auto area = usableScreenArea();
  if (area.isEmpty()) return Zoom::kMax;
  const double fitW = area.getWidth() / static_cast<double>(design::kWidth);
  const double fitH = area.getHeight() / static_cast<double>(designHeight());
  return juce::jmin(Zoom::kMax, fitW, fitH);
}

void NativeEditor::updateResizeConstraints() {
  // Any size from the design box at the chosen zoom upwards: the root lays
  // out in the extra room (maximised, full screen or dragged larger).
  setResizeLimits(juce::roundToInt(design::kWidth * zoom_), juce::roundToInt(designHeight() * zoom_), 32768,
                  32768);
  getConstrainer()->setFixedAspectRatio(0.0);
}

void NativeEditor::setZoom(double zoom) {
#if JUCE_IOS
  juce::ignoreUnused(zoom);
#else
  zoom = juce::jlimit(Zoom::kMin, juce::jmax(Zoom::kMin, juce::jmin(Zoom::kMax, maxFittingZoom())), zoom);
  if (juce::approximatelyEqual(zoom, zoom_)) {
    services_.zoom.setUser(zoom_);
    return;
  }
  const double ratio = zoom / zoom_;
  zoom_ = zoom;
  services_.zoom.setUser(zoom_);
  processor_.editorScale.store(zoom_);
  updateResizeConstraints();

  // The window follows the zoom, so the same layout just gets bigger or
  // smaller. A window that fills the screen (maximised or full screen)
  // keeps its size and the layout reflows instead.
  const auto area = usableScreenArea();
  auto* peer = getPeer();
  const bool fillsScreen =
      (peer != nullptr && peer->isFullScreen()) ||
      (!area.isEmpty() && getWidth() >= area.getWidth() - 8 && getHeight() >= area.getHeight() - 8);
  int w = getWidth(), h = getHeight();
  if (!fillsScreen) {
    w = juce::roundToInt(w * ratio);
    h = juce::roundToInt(h * ratio);
  }
  w = juce::jmax(w, juce::roundToInt(design::kWidth * zoom_));
  h = juce::jmax(h, juce::roundToInt(designHeight() * zoom_));
  if (!area.isEmpty()) {
    w = juce::jmin(w, juce::jmax(area.getWidth(), getWidth()));
    h = juce::jmin(h, juce::jmax(area.getHeight(), getHeight()));
  }
  if (w != getWidth() || h != getHeight())
    setSize(w, h);
  else
    fitRoot();
  processor_.editorWidth.store(getWidth());
  processor_.editorHeight.store(getHeight());
#endif
}

void NativeEditor::toggleFullScreen() {
#if !JUCE_IOS
  if (!StandaloneAudioSettings::isAvailable()) return;
  auto* window = dynamic_cast<juce::ResizableWindow*>(getTopLevelComponent());
  if (window == nullptr) return;
  if (auto* peer = window->getPeer(); peer != nullptr && native::toggleFullScreen(peer->getNativeHandle()))
    return;
  window->setFullScreen(!window->isFullScreen());
#endif
}

void NativeEditor::setExtraContentHeight(int total, int persistent) {
  const int clamped = juce::jlimit(0, kMaxExtraHeight, total);
  // Remember the session-persistent portion (the hint bar; the banner is
  // dynamic) even when the window size itself doesn't change, so the next
  // editor opens pre-sized for the chrome the UI will render on first paint.
  processor_.editorExtraHeight.store(juce::jlimit(0, kMaxExtraHeight, persistent));
  if (clamped == extraContentHeight_) return;
  extraContentHeight_ = clamped;
  // Before the constructor has sized us there is nothing to resize yet.
  if (getWidth() == 0) return;

#if JUCE_IOS
  // The window is the screen; it cannot grow. Shrink the box to fit.
  fitRoot();
#else
  // The window only grows when the design box no longer fits at this zoom;
  // otherwise the chrome takes its room from the content.
  updateResizeConstraints();
  const int minH = juce::roundToInt(designHeight() * zoom_);
  if (getHeight() < minH)
    setSize(getWidth(), minH);
  else
    fitRoot();
#endif
}

void NativeEditor::fitRoot() {
  // Scale by the zoom (less if the window is too small for the design box)
  // and lay the root out in all the design space the window holds at that
  // scale; any rest (only when the box is clamped) is shared between edges.
  const double scale = juce::jmax(0.05, effectiveScale());
  const int rootW = juce::jmax(design::kWidth, static_cast<int>(std::floor(getWidth() / scale + 0.001)));
  const int rootH = juce::jmax(designHeight(), static_cast<int>(std::floor(getHeight() / scale + 0.001)));
  root_.setTransform(juce::AffineTransform::scale(static_cast<float>(scale)));
  root_.setSize(rootW, rootH);
  services_.zoom.set(scale);
  root_.setTopLeftPosition(juce::jmax(0, juce::roundToInt((getWidth() - rootW * scale) * 0.5)),
                           juce::jmax(0, juce::roundToInt((getHeight() - rootH * scale) * 0.5)));
}

void NativeEditor::paint(juce::Graphics& g) { g.fillAll(theme::kBlack); }

void NativeEditor::paintOverChildren(juce::Graphics& g) {
  // Not paint(): the opaque root covers us, so JUCE clips our own paint to
  // nothing and never calls it. This runs after the whole tree has painted
  // once, which is the marker we want.
  if (loggedFirstPaint_) return;
  loggedFirstPaint_ = true;
  // The peer exists by now even if parentHierarchyChanged never saw it.
  logPeerAttached();
  trace("First paint: " + juce::String(getWidth()) + "x" + juce::String(getHeight()) + " | clip " +
        g.getClipBounds().toString());
}

void NativeEditor::resized() {
  if (!loggedFirstResize_) {
    loggedFirstResize_ = true;
    trace("First resized: " + juce::String(getWidth()) + "x" + juce::String(getHeight()) +
          " (scale " + formatScale(effectiveScale()) + ", extraHeight " +
          juce::String(extraContentHeight_) + ")");
  }
  fitRoot();
  // Persist the user's (or host's) chosen window size; skip while
  // correcting our own size. The zoom is stored by setZoom. No chosen size
  // exists on iOS (the window is the screen).
#if !JUCE_IOS
  if (!restoringSize_) {
    processor_.editorScale.store(zoom_);
    processor_.editorWidth.store(getWidth());
    processor_.editorHeight.store(getHeight());
  }
#endif
}

// Key presses reach the editor when no control took them (the peer falls
// back to its component; children pass unused keys up). Space and Enter
// are the host's transport keys, so they go back to it (keyPassthrough.ts).
// Since clicks never focus buttons (Clickable), that is the state after any
// mouse work; only a text field, or a control the user Tabbed to, takes
// them for itself (PluginRoot's focus policy).
bool NativeEditor::keyPressed(const juce::KeyPress& key) {
#if !JUCE_IOS
  // Zoom like a browser: Ctrl + / Ctrl - / Ctrl 0 (Cmd on macOS), with or
  // without Shift (the + sits on a shifted key on many layouts) and on the
  // number pad. F11 toggles full screen in the standalone.
  if (key.getModifiers().isCommandDown()) {
    const int code = key.getKeyCode();
    const auto ch = key.getTextCharacter();
    if (code == '+' || code == '=' || ch == '+' || code == juce::KeyPress::numberPadAdd) {
      setZoom(Zoom::step(zoom_, +1));
      return true;
    }
    if (code == '-' || ch == '-' || code == juce::KeyPress::numberPadSubtract) {
      setZoom(Zoom::step(zoom_, -1));
      return true;
    }
    if (code == '0' || code == juce::KeyPress::numberPad0) {
      setZoom(1.0);
      return true;
    }
  }
  if (key.getKeyCode() == juce::KeyPress::F11Key && StandaloneAudioSettings::isAvailable()) {
    toggleFullScreen();
    return true;
  }
#endif
  if (key == juce::KeyPress::spaceKey) return backend_.forwardKeyToHost(Backend::HostKey::space);
  if (key == juce::KeyPress::returnKey) return backend_.forwardKeyToHost(Backend::HostKey::enter);
  return false;
}

void NativeEditor::visibilityChanged() { services_.clock.wake(); }

void NativeEditor::parentHierarchyChanged() {
  services_.clock.wake();
  logPeerAttached();
#if !JUCE_IOS
  if (auto* window = dynamic_cast<juce::DocumentWindow*>(getTopLevelComponent())) {
    // Flipping the native title bar on relayouts the window's content split
    // and can briefly mis-size us; re-assert our exact size so JUCE's own
    // resize listener grows the window to contain us again, and don't let
    // that correction clobber the persisted scale.
    const int w = getWidth();
    const int h = getHeight();
    restoringSize_ = true;
    // The standalone's window asks for minimise and close only, so window
    // managers offer no maximise (and refuse to maximise it). Ask for all
    // three; the guard stops the peer re-creation from looping back here.
    if (StandaloneAudioSettings::isAvailable() &&
        (window->getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasMaximiseButton) == 0)
      window->setTitleBarButtonsRequired(juce::DocumentWindow::allButtons, false);
    window->setUsingNativeTitleBar(true);
    // Plugin wrappers read usesWindowsMultiTouch(); the standalone's window
    // owns the peer instead, so opt it in here (see NativeEditor.h).
    window->setUsingWindowsMultiTouch(true);
    setSize(w, h);
    juce::Component::SafePointer<NativeEditor> self(this);
    juce::MessageManager::callAsync([self] {
      if (self != nullptr) self->restoringSize_ = false;
    });
  }
#endif
}

}  // namespace t3k::ui
