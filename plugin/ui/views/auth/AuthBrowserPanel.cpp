#include "AuthBrowserPanel.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include "core/Design.h"
#include "core/Fonts.h"
#include "core/Theme.h"

namespace t3k::ui {

namespace {
constexpr float kCorner = 10.0f;
constexpr int kButtonGap = 8;

#if JUCE_WEB_BROWSER && JUCE_LINUX
// Runs at document start in every page of the flow: zooms the page so one
// CSS px is as big as one design px of the UI around it. WebKitGTK renders
// at its own device scale (devicePixelRatio) and knows nothing of the
// editor's zoom or the desktop's fractional scale, so without this the page
// came out a fraction of the UI's size.
juce::String zoomScript(double scale) {
  return "(function(){var target=" + juce::String(scale, 4) +
         ";function apply(){var r=document.documentElement;if(!r)return false;"
         "r.style.zoom=String(target/(window.devicePixelRatio||1));return true;}"
         "window.__t3kSetScale=function(s){target=s;apply();};"
         "if(!apply()){document.addEventListener('readystatechange',apply);}"
         "document.addEventListener('DOMContentLoaded',apply);})();";
}
#endif
}  // namespace

#if JUCE_WEB_BROWSER
// The webview itself. Everything the hosted page does is left alone; only
// the redirect back to the loopback listener is intercepted, because that
// hop exists to hand us the authorization code, not to render in the panel.
class AuthBrowserPanel::Browser final : public juce::WebBrowserComponent {
public:
  Browser(const juce::String& url, juce::String redirectUri, std::function<void()> onRedirected, double scale)
      : juce::WebBrowserComponent(options(scale)),
        redirect_(std::move(redirectUri)),
        onRedirected_(std::move(onRedirected)) {
    // Decoded first: JUCE's macOS goToURL escapes the whole string again.
    goToURL(authbrowser::webviewUrl(url));
  }

  bool pageAboutToLoad(const juce::String& newURL) override {
    if (handled_ || !authbrowser::isRedirectNavigation(newURL, redirect_)) return true;
    handled_ = true;

    const auto target = authbrowser::replayTarget(newURL);
    juce::Thread::launch([target] { juce::URL(target).readEntireTextStream(); });

    juce::Logger::writeToLog("[auth] in-app browser: redirect intercepted, replayed from the app");
    if (onRedirected_) onRedirected_();
    return false;
  }

  void setPageScale(double scale) {
#if JUCE_LINUX
    evaluateJavascript("window.__t3kSetScale&&window.__t3kSetScale(" + juce::String(scale, 4) + ")");
#else
    juce::ignoreUnused(scale);
#endif
  }

private:
  static Options options(double scale) {
    Options o;
#if JUCE_LINUX
    // User scripts only run with the native integration on; the page gets no
    // native functions, only the empty bridge object.
    o = o.withNativeIntegrationEnabled().withUserScript(zoomScript(scale));
#else
    juce::ignoreUnused(scale);
#endif
    return o;
  }

  juce::String redirect_;
  std::function<void()> onRedirected_;
  bool handled_ = false;
};
#endif

double AuthBrowserPanel::physicalScaleOf(const juce::Component& c) {
  double scale = juce::Component::getApproximateScaleFactorForComponent(&c) *
                 juce::Desktop::getInstance().getGlobalScaleFactor();
  if (auto* peer = c.getPeer()) scale *= peer->getPlatformScaleFactor();
  return juce::jlimit(0.25, 8.0, scale);
}

AuthBrowserPanel::AuthBrowserPanel(const juce::String& url, const juce::String& redirectUri,
                                   const juce::Component& context)
    : pageScale_(physicalScaleOf(context)) {
  juce::ignoreUnused(redirectUri);
  addAndMakeVisible(openExternal_);
  addAndMakeVisible(close_);
  openExternal_.onClick = [this] {
    if (onOpenExternal) onOpenExternal();
  };
  close_.onClick = [this] {
    if (onClose) onClose();
  };
#if JUCE_WEB_BROWSER
  browser_ = std::make_unique<Browser>(
      url, redirectUri,
      [this] {
        if (onRedirected) onRedirected();
      },
      pageScale_);
  addAndMakeVisible(*browser_);
#endif
}

AuthBrowserPanel::~AuthBrowserPanel() = default;

void AuthBrowserPanel::paint(juce::Graphics& g) {
  auto r = getLocalBounds().toFloat();
  g.setColour(theme::kBlack);
  g.fillRoundedRectangle(r, kCorner);
  g.setColour(theme::kBorder);
  g.drawRoundedRectangle(r.reduced(0.5f), kCorner, 1.0f);

  // Header: the provider's name and what this screen is for.
  g.setFont(Fonts::sans(13.0f, true));
  g.setColour(theme::kWhite);
  g.drawText("TONE3000", design::snap(kPad), 0, 120, kHeaderHeight, juce::Justification::centredLeft);
  g.setFont(Fonts::sans(12.0f));
  g.setColour(theme::kMuted);
  g.drawText("Sign in and choose a tone", design::snap(kPad) + 78, 0, 220, kHeaderHeight,
             juce::Justification::centredLeft);
}

void AuthBrowserPanel::resized() {
  auto r = getLocalBounds().reduced(kPad);
  auto header = r.removeFromTop(kHeaderHeight);
  close_.setTopRightPosition(header.getRight(), header.getY() + (kHeaderHeight - close_.getHeight()) / 2);
  header.removeFromRight(close_.getWidth() + kButtonGap);
  openExternal_.setTopRightPosition(header.getRight(), header.getY() + (kHeaderHeight - openExternal_.getHeight()) / 2);
#if JUCE_WEB_BROWSER
  if (browser_ != nullptr) {
    browser_->setBounds(r.withTrimmedTop(2));
    refreshPageScale();
  }
#endif
}

void AuthBrowserPanel::refreshPageScale() {
#if JUCE_WEB_BROWSER
  if (browser_ == nullptr || !isShowing()) return;
  const double scale = physicalScaleOf(*this);
  if (std::abs(scale - pageScale_) <= 0.001) return;
  pageScale_ = scale;
  browser_->setPageScale(scale);
#endif
}

}  // namespace t3k::ui
