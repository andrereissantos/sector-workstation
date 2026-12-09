#pragma once

#include "LockFreeFifo.h"
#include "MidiControllerProfile.h"
#include "MidiLearnMap.h"
#include "MidiLogic.h"
#include "Types.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace sector::midi {

struct HostActionItem {
    HostActionType action = HostActionType::None;
    int delta = 0;
};

struct MidiPortInfo {
    std::string name;
    std::string identifier;
    bool isOpen = false;
    bool isDawPort = false;
    std::string matchedProfileId;
};

struct DeviceInventory {
    std::vector<MidiPortInfo> midiInputs;
    std::vector<MidiPortInfo> midiOutputs;
    std::string activeProfileId;
    std::string activeProfileDisplayName;
    std::string profilePreference = "auto";
    std::vector<ProfileInfo> availableProfiles;
    bool midiPortConnected = false;
    bool dawPortConnected = false;
    std::string connectedMidiPortName;
    std::string connectedDawPortName;
    std::string lastLcdLine1;
    std::string lastLcdLine2;
};

class MidiControllerManager final : private juce::MidiInputCallback,
                                    private juce::Timer,
                                    private juce::AsyncUpdater {
public:
    static constexpr size_t kMaxInputPorts = 8;

    using StripNameProvider = std::function<std::string(int stripIndex)>;
    using HostActionCallback = std::function<void(HostActionType action, int delta)>;
    using LearnCapturedCallback = std::function<void(const MidiLearnBinding& binding)>;

    MidiControllerManager(EngineTelemetry& telemetry,
                          StripNameProvider stripNameProvider);
    ~MidiControllerManager() override;

    void start();
    void stop();

    // Message-thread panic: pushes ONLY to messageControlFifo_ (never to any CoreMIDI SPSC FIFO)
    // and broadcasts CC 123 / CC 64 = 0 across connected MIDI outputs.
    void triggerPanic();

    // Controller profile selection ("auto", "keylab_88_mk2", "keylab_minilab", "generic")
    void setProfilePreference(const std::string& profileIdOrAuto);
    std::string getProfilePreference() const;
    std::string getActiveProfileId() const;
    std::string getActiveProfileDisplayName() const;
    std::string resolveProfileIdForPorts(const std::vector<std::string>& inputPortNames) const;

    // Hardware device inventory & connection status
    DeviceInventory getDeviceInventory() const;
    void refreshDevices();

    bool isMidiPortConnected() const noexcept { return midiPortConnected_.load(std::memory_order_acquire); }
    bool isDawPortConnected() const noexcept { return dawPortConnected_.load(std::memory_order_acquire); }
    std::string getConnectedMidiPortName() const;
    std::string getConnectedDawPortName() const;
    std::string getLastLcdLine1() const;
    std::string getLastLcdLine2() const;

    // MIDI Learn map access (thread-safe RT reads, message-thread writes)
    MidiLearnMap& getLearnMap() noexcept { return learnMap_; }
    const MidiLearnMap& getLearnMap() const noexcept { return learnMap_; }

    void setHostActionCallback(HostActionCallback cb);
    void setLearnCapturedCallback(LearnCapturedCallback cb);

    // Real-time audio-thread / single-consumer drain API (zero allocations, zero locks)
    int drainMidiEventsRt(RtMidiEvent* outEvents, int maxEvents) noexcept;
    int drainControlCommandsRt(ControlCommand* outCommands, int maxCommands) noexcept;
    bool popRtMidi(RtMidiEvent& outEvent) noexcept;
    bool popControlCommand(ControlCommand& outCommand) noexcept;

    // Deterministic test hooks (allows full CoreMIDI -> per-port SPSC -> RT drain verification without hardware)
    void configureTestSlot(size_t slotIndex, bool isDawPort, const std::string& portName = "TestPort");
    void processTestMidiMessage(size_t slotIndex, const juce::MidiMessage& message, int64_t nowMs = 0);
    int drainPendingHostActionsForTest(std::vector<HostActionItem>& outActions);

private:
    struct InputPortSlot {
        std::unique_ptr<juce::MidiInput> input;
        std::string portName;
        juce::String deviceId;
        bool active = false;
        bool isDawPort = false;

        // Per-slot SPSC FIFOs: each written ONLY by this slot's CoreMIDI callback
        LockFreeFifo<RtMidiEvent, 1024> midiFifo;
        LockFreeFifo<ControlCommand, 256> controlFifo;
        LockFreeFifo<HostActionItem, 64> hostActionFifo;
        LockFreeFifo<RtMidiEvent, 64> debugLogFifo;
        LockFreeFifo<CapturedMidiEvent, 16> learnCaptureFifo;
    };

    void handleIncomingMidiMessage(juce::MidiInput* source,
                                   const juce::MidiMessage& message) override;
    void timerCallback() override;
    void handleAsyncUpdate() override;

    void processSlotMessageRt(size_t slotIndex,
                              const juce::MidiMessage& message,
                              int64_t nowMs) noexcept;
    void openMatchingPorts();
    void closeAllPorts();
    void checkAndReconnectPorts();
    void dispatchHostActionsAndLearn();
    void sendFeedbackMessages(const std::vector<OutboundFeedbackMessage>& messages);
    void sendPanicMidiToOutputs();

    EngineTelemetry& telemetry_;
    StripNameProvider stripNameProvider_;
    MidiLearnMap learnMap_;

    mutable std::mutex stateMutex_;
    std::string profilePreference_ = "auto";
    std::unique_ptr<MidiControllerProfile> activeProfile_;
    HostActionCallback hostActionCallback_;
    LearnCapturedCallback learnCapturedCallback_;

    std::atomic<bool> running_{false};
    std::atomic<bool> callbacksEnabled_{false};
    std::atomic<bool> midiPortConnected_{false};
    std::atomic<bool> dawPortConnected_{false};

    std::array<InputPortSlot, kMaxInputPorts> inputSlots_;
    std::unique_ptr<juce::MidiOutput> midiOutput_;
    std::unique_ptr<juce::MidiOutput> dawOutput_;
    std::string connectedMidiPortName_;
    std::string connectedDawPortName_;
    std::string lastLcdLine1_ = "SECTOR";
    std::string lastLcdLine2_ = "WORKSTATION";

    // Dedicated SPSC FIFO for Message-Thread commands (triggerPanic) -> RT consumer
    LockFreeFifo<ControlCommand, 64> messageControlFifo_;

    int64_t startTimeMs_ = 0;
    uint32_t timerTickCount_ = 0;
    bool postBootResyncDone_ = false;
    bool lastMultiLayerState_ = false;
};

} // namespace sector::midi
