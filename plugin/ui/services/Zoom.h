// The window zoom. Two numbers:
//  - user(): the zoom the user picked (Ctrl +/-/0, Settings -> Zoom), the
//    size one design px should have on screen. The shell persists it.
//  - factor(): the scale the shell's AffineTransform actually applies to the
//    root. It equals user() unless the window is too small for the minimum
//    design box at that zoom (a host squeezing the window), then it is less.
// The root is laid out in a box of window / factor() design px, never
// smaller than the design box, so a bigger window shows more, not bigger.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace t3k::ui {

class Zoom {
public:
  static constexpr double kMin = 0.5;
  static constexpr double kMax = 3.0;
  // The steps Ctrl +/- walk through and Settings offers.
  static constexpr double kSteps[] = {0.5, 0.67, 0.75, 0.8, 0.9, 1.0, 1.1, 1.25,
                                      1.5, 1.75, 2.0, 2.25, 2.5, 3.0};

  struct Listener {
    virtual ~Listener() = default;
    virtual void zoomChanged() = 0;
  };

  double factor() const { return factor_; }
  double user() const { return user_; }

  // The shell, on every fit of the root.
  void set(double factor) {
    if (juce::approximatelyEqual(factor, factor_)) return;
    factor_ = factor;
    listeners_.call([](Listener& l) { l.zoomChanged(); });
  }

  // The shell, whenever the chosen zoom changes.
  void setUser(double zoom) {
    if (juce::approximatelyEqual(zoom, user_)) return;
    user_ = zoom;
    listeners_.call([](Listener& l) { l.zoomChanged(); });
  }

  // Views ask for a new zoom; the shell applies it (and calls setUser).
  void request(double zoom) {
    if (onRequest) onRequest(juce::jlimit(kMin, kMax, zoom));
  }

  // The next step up (+1) or down (-1) from the current zoom.
  static double step(double from, int direction) {
    if (direction > 0) {
      for (double s : kSteps)
        if (s > from + 0.001) return s;
      return kMax;
    }
    for (auto it = std::rbegin(kSteps); it != std::rend(kSteps); ++it)
      if (*it < from - 0.001) return *it;
    return kMin;
  }

  std::function<void(double)> onRequest;

  void addListener(Listener* l) { listeners_.add(l); }
  void removeListener(Listener* l) { listeners_.remove(l); }

private:
  double factor_ = 1.0;
  double user_ = 1.0;
  juce::ListenerList<Listener> listeners_;
};

}  // namespace t3k::ui
