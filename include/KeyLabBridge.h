#pragma once

#include "LockFreeFifo.h"
#include "MidiLogic.h"
#include "Types.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace sector::midi {

class KeyLabBridge final : private juce::MidiInputCallback,
                           private juce::Timer {
public:
    using StripNameProvider = std::function<std::string(int stripIndex)>;

    KeyLabBridge(EngineTelemetry& telemetry,
                 LockFreeFifo<RtMidiEvent, 1024>& midiToAudioFifo,
                 LockFreeFifo<ControlCommand, 256>& controlToAudioFifo,
                 StripNameProvider stripNameProvider);
    ~KeyLabBridge() override;

    // Enumerates CoreMIDI endpoints, opens KeyLab mkII 88 MIDI and KeyLab mkII 88 DAW,
    // sends boot LCD banner ("SECTOR" / "WORKSTATION"), and starts the 30 Hz SysEx refresh timer.
    void start();
    void stop();

    // Immediately broadcasts MIDI CC 123 (All Notes Off) and CC 64 = 0 across all 16 channels
    // to connected MIDI outputs and pushes a Panic command to the audio engine.
    void triggerPanic();

    // Diagnostic status for startup summary & UI
    bool isMidiPortConnected() const noexcept { return midiInput_ != nullptr; }
    bool isDawPortConnected() const noexcept { return dawOutput_ != nullptr; }
    std::string getConnectedMidiPortName() const { return midiPortName_; }
    std::string getConnectedDawPortName() const { return dawPortName_; }
    std::string getLastLcdLine1() const { return lastLcdLine1_; }
    std::string getLastLcdLine2() const { return lastLcdLine2_; }

private:
    // juce::MidiInputCallback (runs on CoreMIDI high-priority thread; never allocates or locks)
    void handleIncomingMidiMessage(juce::MidiInput* source,
                                   const juce::MidiMessage& message) override;

    // juce::Timer (30 Hz on message thread; handles dirty-flag SysEx LCD & LED updates)
    void timerCallback() override;

    void handleMidiPortMessage(const juce::MidiMessage& msg);
    void handleDawPortMessage(const juce::MidiMessage& msg);
    void handleSelectButtonPress(int selectIndex);
    void handleSelectButtonRelease(int selectIndex);
    void handleMuteButtonPress(int stripIndex);
    void handleSoloButtonPress(int stripIndex);
    void handleRecButtonPress(int stripIndex);
    void handleMultiModeToggle();
    void handleStopButtonPress();
    void checkAndReconnectPorts();

    void sendLcdIfDirty(const std::string& line1, const std::string& line2);
    bool sendLedIfDirty(size_t cacheSlot, uint8_t ledId, RgbColor color);
    void sendRawSysExToKeyLab(const uint8_t* data, size_t numBytes);

    EngineTelemetry& telemetry_;
    LockFreeFifo<RtMidiEvent, 1024>& midiToAudioFifo_;
    LockFreeFifo<ControlCommand, 256>& controlToAudioFifo_;
    LockFreeFifo<RtMidiEvent, 64> dawDebugLogFifo_;
    StripNameProvider stripNameProvider_;

    std::unique_ptr<juce::MidiInput> midiInput_;
    std::unique_ptr<juce::MidiOutput> midiOutput_;
    std::unique_ptr<juce::MidiInput> dawInput_;
    std::unique_ptr<juce::MidiOutput> dawOutput_;

    std::string midiPortName_;
    std::string dawPortName_;
    juce::String midiInputId_;
    juce::String dawInputId_;
    int lastHuiZone_ = -1;

    // Boot splash & 30 Hz pulse phase
    int64_t startTimeMs_ = 0;
    int64_t lastStopPressMs_ = 0;
    uint32_t timerTickCount_ = 0;
    bool postBootResyncDone_ = false;
    bool lastMultiLayerState_ = false;
    std::atomic<int> selectResyncCountdown_{0};
    // Tracks currently held physical Select 1..6 buttons for chorded Hold+Tap MULTI layering
    std::array<bool, kNumInstrumentStrips> heldSelectButtons_{};
    bool chordLayerTriggered_ = false;

    // Dirty-flag caches (message thread only)
    std::string lastLcdLine1_;
    std::string lastLcdLine2_;
    bool lcdInitialized_ = false;

    // 9 Select LEDs (0..8) + 16 Pad LEDs (9..24) + 4 Transport LEDs (25..28) = 29 LEDs
    static constexpr size_t kNumTrackedLeds = 29;
    std::array<RgbColor, kNumTrackedLeds> ledCache_{};
    std::array<bool, kNumTrackedLeds> ledCacheValid_{};
};

} // namespace sector::midi
