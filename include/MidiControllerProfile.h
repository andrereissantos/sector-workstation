#pragma once

#include "MidiLogic.h"
#include "Types.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sector::midi {

class MidiLearnMap;

enum class HostActionType : uint8_t {
    None = 0,
    RigPrev,
    RigNext,
    RigSelectDelta,
    RigConfirm,
    ToggleViewSetup,
    Panic
};

struct ControllerDecodeState {
    bool isPlaying = false;
    bool isRecording = false;
    bool loopEnabled = true;
    bool metronomeEnabled = false;
    bool multiLayerMode = false;
    int activeStripIndex = 0;
    std::array<bool, kNumStrips> stripMuted{};
    std::array<bool, kNumStrips> stripSoloed{};
    std::array<bool, kNumStrips> stripArmed{};
    std::array<bool, kNumStrips> stripMonitoring{};
    int64_t nowMs = 0;
    const MidiLearnMap* learnMap = nullptr;

    static ControllerDecodeState fromTelemetry(const EngineTelemetry& telemetry,
                                             int64_t timestampMs = 0,
                                             const MidiLearnMap* map = nullptr) noexcept;
};

struct DecodedMidiResult {
    bool handled = false;
    ControlCommand rtCommand{};
    bool hasRtCommand = false;
    RtMidiEvent rtMidi{};
    bool hasRtMidi = false;
    HostActionType hostAction = HostActionType::None;
    int hostDelta = 0;

    // Fixed-size overflow for multi-command actions (e.g., hold+tap chord layering, strips 6-7 Select/Rec)
    std::array<ControlCommand, 3> extraRtCommands{};
    uint8_t extraRtCommandCount = 0;

    bool requestSelectLedResync = false;
    int selectResyncTicks = 4;
    bool queueDawDebugLog = false;
    RtMidiEvent debugLogEvent{};

    void addRtCommand(const ControlCommand& cmd) noexcept {
        if (!hasRtCommand) {
            rtCommand = cmd;
            hasRtCommand = true;
        } else if (extraRtCommandCount < extraRtCommands.size()) {
            extraRtCommands[extraRtCommandCount++] = cmd;
        }
    }

    template <typename Fn>
    void forEachRtCommand(Fn&& fn) const {
        if (hasRtCommand) {
            fn(rtCommand);
        }
        for (uint8_t i = 0; i < extraRtCommandCount; ++i) {
            fn(extraRtCommands[i]);
        }
    }
};

struct ControllerFeedbackState {
    int64_t elapsedSinceStartMs = 0;
    uint32_t timerTickCount = 0;
    int activeStripIndex = 0;
    std::string activeStripName;
    int activeMinNote = 21;
    int activeMaxNote = 108;
    double bpm = 120.0;
    int currentBar = 1;
    int currentBeat = 1;
    bool isPlaying = false;
    bool isRecording = false;
    bool loopEnabled = true;
    bool multiLayerMode = false;
    std::array<bool, kNumStrips> stripArmed{};
    std::array<bool, kNumStrips> stripMonitoring{};
    std::array<PadState, kNumLooperPads> padStates{};
};

struct OutboundFeedbackMessage {
    enum class TargetPort : uint8_t {
        MidiOut = 0,
        DawOut = 1,
        Both = 2
    };

    TargetPort target = TargetPort::Both;
    std::vector<uint8_t> bytes;
};

struct ProfileInfo {
    std::string id;
    std::string displayName;
    bool hasLcdDisplay = false;
};

class MidiControllerProfile {
public:
    virtual ~MidiControllerProfile() = default;

    virtual std::string id() const = 0;
    virtual std::string displayName() const = 0;
    virtual bool matchesMidiPort(const std::string& portName) const = 0;
    virtual bool matchesDawPort(const std::string& portName) const = 0;
    virtual bool hasLcdDisplay() const = 0;

    virtual void reset() = 0;
    virtual void invalidateSelectLeds() {}
    virtual void invalidateAllFeedback() {}

    virtual std::string getLastLcdLine1() const { return {}; }
    virtual std::string getLastLcdLine2() const { return {}; }

    // Called on CoreMIDI input thread(s): must never allocate, lock, or perform I/O.
    virtual DecodedMidiResult decodeMidiMessage(const uint8_t* bytes,
                                                int numBytes,
                                                bool isDawPort,
                                                const ControllerDecodeState& state) = 0;

    // Called at 30 Hz on the Message Thread.
    virtual std::vector<OutboundFeedbackMessage> buildFeedbackMessages(
        const ControllerFeedbackState& state) = 0;
};

class KeyLab88Mk2Profile final : public MidiControllerProfile {
public:
    KeyLab88Mk2Profile();

    std::string id() const override { return "keylab_88_mk2"; }
    std::string displayName() const override { return "Arturia KeyLab 88 MkII"; }
    bool matchesMidiPort(const std::string& portName) const override;
    bool matchesDawPort(const std::string& portName) const override;
    bool hasLcdDisplay() const override { return true; }

    void reset() override;
    void invalidateSelectLeds() override;
    void invalidateAllFeedback() override;

    std::string getLastLcdLine1() const override { return lastLcdLine1_; }
    std::string getLastLcdLine2() const override { return lastLcdLine2_; }

    DecodedMidiResult decodeMidiMessage(const uint8_t* bytes,
                                        int numBytes,
                                        bool isDawPort,
                                        const ControllerDecodeState& state) override;

    std::vector<OutboundFeedbackMessage> buildFeedbackMessages(
        const ControllerFeedbackState& state) override;

private:
    DecodedMidiResult decodeMidiPortMessage(const uint8_t* bytes,
                                            int numBytes,
                                            const ControllerDecodeState& state) noexcept;
    DecodedMidiResult decodeDawPortMessage(const uint8_t* bytes,
                                           int numBytes,
                                           const ControllerDecodeState& state) noexcept;

    void handleSelectButtonPress(int selectIndex,
                                 const ControllerDecodeState& state,
                                 DecodedMidiResult& out) noexcept;
    void handleSelectButtonRelease(int selectIndex) noexcept;
    void handleMuteButtonPress(int stripIndex,
                               const ControllerDecodeState& state,
                               DecodedMidiResult& out) noexcept;
    void handleSoloButtonPress(int stripIndex,
                               const ControllerDecodeState& state,
                               DecodedMidiResult& out) noexcept;
    void handleRecButtonPress(int stripIndex,
                              const ControllerDecodeState& state,
                              DecodedMidiResult& out) noexcept;
    void handleMultiModeToggle(const ControllerDecodeState& state,
                               DecodedMidiResult& out) noexcept;
    void handleStopButtonPress(const ControllerDecodeState& state,
                               DecodedMidiResult& out) noexcept;

    // DAW-port-only decode state (accessed solely from DAW input thread / reset)
    int lastHuiZone_ = -1;
    int64_t lastStopPressMs_ = 0;
    std::array<bool, kNumInstrumentStrips> heldSelectButtons_{};
    bool chordLayerTriggered_ = false;

    // Cross-thread resync signal (DAW/MIDI CoreMIDI thread -> 30 Hz Message Thread)
    std::atomic<int> selectResyncCountdown_{0};

    // Message-thread-only feedback state (accessed solely on Message Thread / reset)
    static constexpr size_t kNumTrackedLeds = 29;
    std::string lastLcdLine1_;
    std::string lastLcdLine2_;
    bool lcdInitialized_ = false;
    bool postBootResyncDone_ = false;
    bool lastMultiLayerState_ = false;
    std::array<RgbColor, kNumTrackedLeds> ledCache_{};
    std::array<bool, kNumTrackedLeds> ledCacheValid_{};
};

class KeyLabMiniLabProfile final : public MidiControllerProfile {
public:
    KeyLabMiniLabProfile();

    std::string id() const override { return "keylab_minilab"; }
    std::string displayName() const override { return "Arturia MiniLab / KeyLab Mini"; }
    bool matchesMidiPort(const std::string& portName) const override;
    bool matchesDawPort(const std::string& portName) const override;
    bool hasLcdDisplay() const override { return false; }

    void reset() override;

    DecodedMidiResult decodeMidiMessage(const uint8_t* bytes,
                                        int numBytes,
                                        bool isDawPort,
                                        const ControllerDecodeState& state) override;

    std::vector<OutboundFeedbackMessage> buildFeedbackMessages(
        const ControllerFeedbackState& state) override;

private:
    DecodedMidiResult decodeMidiPortMessage(const uint8_t* bytes,
                                            int numBytes,
                                            const ControllerDecodeState& state) noexcept;
    DecodedMidiResult decodeDawPortMessage(const uint8_t* bytes,
                                           int numBytes,
                                           const ControllerDecodeState& state) noexcept;

    std::array<float, kNumStrips> relativeStripGain_{};
    int lastProgram_ = -1;
    int64_t lastStopPressMs_ = 0;
};

class GenericMidiProfile final : public MidiControllerProfile {
public:
    explicit GenericMidiProfile(const MidiLearnMap* learnMap = nullptr);

    void setLearnMap(const MidiLearnMap* learnMap) noexcept { learnMap_ = learnMap; }

    std::string id() const override { return "generic"; }
    std::string displayName() const override { return "Generic MIDI Controller"; }
    bool matchesMidiPort(const std::string& portName) const override;
    bool matchesDawPort(const std::string& portName) const override;
    bool hasLcdDisplay() const override { return false; }

    void reset() override {}

    DecodedMidiResult decodeMidiMessage(const uint8_t* bytes,
                                        int numBytes,
                                        bool isDawPort,
                                        const ControllerDecodeState& state) override;

    std::vector<OutboundFeedbackMessage> buildFeedbackMessages(
        const ControllerFeedbackState& state) override;

private:
    const MidiLearnMap* learnMap_ = nullptr;
};

std::unique_ptr<MidiControllerProfile> createProfileById(const std::string& id,
                                                         const MidiLearnMap* learnMap = nullptr);

std::string detectBestProfileId(const std::vector<std::string>& midiInputPortNames);

std::vector<ProfileInfo> getAvailableProfiles();

} // namespace sector::midi
