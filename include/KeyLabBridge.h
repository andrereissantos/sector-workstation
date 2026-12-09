#pragma once

#include "LockFreeFifo.h"
#include "MidiControllerManager.h"
#include "MidiLogic.h"
#include "Types.h"

#include <functional>
#include <memory>
#include <string>

namespace sector::midi {

// Backward-compatible facade preserving the exact public API expected by AudioEngine
// while delegating all multi-controller, profile, MIDI Learn, and per-port SPSC work
// to MidiControllerManager.
class KeyLabBridge final {
public:
    using StripNameProvider = std::function<std::string(int stripIndex)>;

    // Legacy 2-FIFO constructor used by AudioEngine: internally runs a dedicated
    // single-producer LegacyFifoRelayThread to feed midiToAudioFifo and controlToAudioFifo
    // without multi-producer SPSC hazards.
    KeyLabBridge(EngineTelemetry& telemetry,
                 LockFreeFifo<RtMidiEvent, 1024>& midiToAudioFifo,
                 LockFreeFifo<ControlCommand, 256>& controlToAudioFifo,
                 StripNameProvider stripNameProvider);

    // Direct manager constructor (zero relay thread; caller drains manager() on RT thread)
    KeyLabBridge(EngineTelemetry& telemetry,
                 StripNameProvider stripNameProvider);

    ~KeyLabBridge();

    void start();
    void stop();

    // Pushes panic ONLY into manager_.messageControlFifo_ and emits MIDI All-Notes-Off
    // on the Message Thread (never pushes directly to controlToAudioFifo_).
    void triggerPanic();

    bool isMidiPortConnected() const noexcept { return manager_.isMidiPortConnected(); }
    bool isDawPortConnected() const noexcept { return manager_.isDawPortConnected(); }
    std::string getConnectedMidiPortName() const { return manager_.getConnectedMidiPortName(); }
    std::string getConnectedDawPortName() const { return manager_.getConnectedDawPortName(); }
    std::string getLastLcdLine1() const { return manager_.getLastLcdLine1(); }
    std::string getLastLcdLine2() const { return manager_.getLastLcdLine2(); }

    MidiControllerManager& manager() noexcept { return manager_; }
    const MidiControllerManager& manager() const noexcept { return manager_; }

private:
    class LegacyFifoRelayThread;

    MidiControllerManager manager_;
    LockFreeFifo<RtMidiEvent, 1024>* midiToAudioFifo_ = nullptr;
    LockFreeFifo<ControlCommand, 256>* controlToAudioFifo_ = nullptr;
    std::unique_ptr<LegacyFifoRelayThread> relayThread_;
};

} // namespace sector::midi
