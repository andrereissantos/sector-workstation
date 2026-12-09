#pragma once

#include "AudioEngine.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include <memory>

namespace sector::ui {

// Main desktop window content hosting JUCE 8's native WebBrowserComponent (macOS WKWebView)
// with embedded BinaryData UI assets, native C++ functions, and 30 Hz telemetry push.
class MainComponent final : public juce::Component,
                            private juce::Timer {
public:
    explicit MainComponent(audio::AudioEngine& engine);
    ~MainComponent() override;

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    void timerCallback() override;
    void emitSetupAndState();
    juce::var buildTelemetryJsonObject() const;
    juce::var buildInitialConfigJsonObject() const;
    juce::var buildAvailablePluginsJsonObject() const;
    juce::var buildSetupJsonObject() const;

    audio::AudioEngine& engine_;
    std::unique_ptr<juce::WebBrowserComponent> webView_;
    uint32_t uiTickCount_ = 0;
};

} // namespace sector::ui
