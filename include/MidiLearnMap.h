#pragma once

#include "MidiControllerProfile.h"
#include "Types.h"

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sector::midi {

enum class MidiLearnMsgType : uint8_t {
    CC = 0,
    Note = 1,
    PitchBend = 2
};

enum class MidiLearnMode : uint8_t {
    Momentary = 0,
    Toggle = 1,
    Continuous = 2
};

enum class MidiLearnAction : uint8_t {
    None = 0,
    StripGain,
    MasterGain,
    StripArm,
    StripMute,
    StripSolo,
    StripSelect,
    StripMonitor,
    StripPan,
    MultiLayer,
    TransportPlay,
    TransportStop,
    TransportRecord,
    TransportLoop,
    TransportMetronome,
    LooperPadTrigger,
    LooperPadClear,
    RigPrev,
    RigNext,
    RigConfirm,
    Panic
};

// Matches PROJECT.md § 2 config/settings.json midiLearnMappings schema
struct MidiLearnBinding {
    std::string id;
    std::string action;               // e.g. "strip_gain"
    int targetIndex = 0;              // strip 0..7 or pad 0..15
    int channel = 0;                  // 0 = any channel, 1..16 = specific MIDI channel
    std::string msgType = "cc";       // "cc" | "note" | "pitchbend"
    int data1 = 0;                    // CC (0..127), Note (0..127), or 0 for pitchbend
    std::string mode = "continuous";  // "momentary" | "toggle" | "continuous"
    std::string label;                // human-readable e.g. "Ch 1 CC 74"
};

struct CapturedMidiEvent {
    uint8_t channel = 1;
    MidiLearnMsgType msgType = MidiLearnMsgType::CC;
    uint8_t data1 = 0;
};

struct PendingLearnTarget {
    MidiLearnAction action = MidiLearnAction::None;
    std::string actionString;
    int targetIndex = 0;
    MidiLearnMode mode = MidiLearnMode::Momentary;
    std::string label;
};

std::string actionToString(MidiLearnAction action);
MidiLearnAction actionFromString(const std::string& text);

std::string msgTypeToString(MidiLearnMsgType type);
std::optional<MidiLearnMsgType> msgTypeFromString(const std::string& text);

std::string modeToString(MidiLearnMode mode);
std::optional<MidiLearnMode> modeFromString(const std::string& text);

std::string formatBindingLabel(int channel, MidiLearnMsgType type, int data1);

class MidiLearnMap {
public:
    static constexpr size_t kMaxMappings = 128;

    MidiLearnMap();

    // Message-thread learn session control
    void startLearn(const std::string& action,
                    int targetIndex,
                    const std::string& mode,
                    const std::string& label = {});
    void startLearn(MidiLearnAction action,
                    int targetIndex,
                    MidiLearnMode mode,
                    const std::string& label = {});
    void cancelLearn();
    bool isLearning() const noexcept;
    MidiLearnBinding getPendingLearnInfo() const;

    // Lock-free zero-alloc RT capture (called from CoreMIDI thread when learningActive_ is true)
    bool tryCaptureRt(const uint8_t* bytes, int numBytes, CapturedMidiEvent& outEvent) noexcept;

    // Message-thread commit of a POD CapturedMidiEvent into bindings_ + RT snapshot
    std::optional<MidiLearnBinding> commitCapturedEvent(const CapturedMidiEvent& ev);

    // Synchronous test / message-thread capture helper
    std::optional<MidiLearnBinding> tryCapture(const uint8_t* bytes, int numBytes);

    // Lock-free zero-alloc RT dispatch (called from CoreMIDI thread)
    DecodedMidiResult dispatchRt(const uint8_t* bytes,
                                 int numBytes,
                                 const ControllerDecodeState& state) const noexcept;
    DecodedMidiResult dispatchRt(const uint8_t* bytes,
                                 int numBytes,
                                 const EngineTelemetry& telemetry) const noexcept;

    // CRUD (Message Thread)
    MidiLearnBinding addOrReplaceMapping(MidiLearnBinding binding);
    bool removeMapping(const std::string& id);
    void clearAll();
    std::vector<MidiLearnBinding> getMappings() const;

    // JSON serialization matching RigConfig.cpp conventions
    juce::var toVar() const;
    bool fromVar(const juce::var& value);
    juce::String toJsonString() const;
    bool fromJsonString(const juce::String& jsonText);

private:
    struct RtLearnEntry {
        uint8_t channel = 0; // 0 = omni, 1..16
        MidiLearnMsgType msgType = MidiLearnMsgType::CC;
        uint8_t data1 = 0;
        MidiLearnMode mode = MidiLearnMode::Continuous;
        MidiLearnAction action = MidiLearnAction::None;
        int16_t targetIndex = 0;
    };

    struct RtSnapshot {
        std::array<RtLearnEntry, kMaxMappings> entries{};
        size_t count = 0;
    };

    static bool parseCapturableMidi(const uint8_t* bytes,
                                    int numBytes,
                                    CapturedMidiEvent& outEvent) noexcept;

    void rebuildRtSnapshotLocked();
    MidiLearnBinding addOrReplaceLocked(MidiLearnBinding binding);

    mutable std::mutex mutationMutex_;
    std::vector<MidiLearnBinding> bindings_;
    PendingLearnTarget pendingTarget_;
    std::atomic<bool> learningActive_{false};

    // Seqlock-protected POD snapshot read lock-free on CoreMIDI thread
    std::atomic<uint64_t> rtSeq_{0};
    RtSnapshot rtSnapshot_{};

    mutable std::array<std::atomic<bool>, kMaxMappings> toggleStates_{};
};

} // namespace sector::midi
