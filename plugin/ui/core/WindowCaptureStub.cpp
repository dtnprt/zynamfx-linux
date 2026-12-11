// Fallback for platforms without WindowCapture.mm (everything but Apple):
// no native window capture, so effect-slot thumbnails stay empty.
#if !defined(__APPLE__)

#include "WindowCapture.h"

namespace t3k::ui {

juce::Image captureComponentWindow(juce::Component& component) {
  // A JUCE snapshot works for editors that JUCE itself paints; native views
  // (e.g. X11-embedded plugin editors) come out blank, which callers accept.
  if (component.getWidth() <= 0 || component.getHeight() <= 0)
    return {};
  return component.createComponentSnapshot(component.getLocalBounds());
}

}  // namespace t3k::ui

#endif
