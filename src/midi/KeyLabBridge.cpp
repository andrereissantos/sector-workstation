#include "KeyLabBridge.h"

#include <juce_core/juce_core.h>

#include <array>
#include <utility>

namespace sector::midi {

class KeyLabBridge::LegacyFifoRelayThread final : public juce::Thread {
public:
    LegacyFifoRelayThread(MidiControllerManager& manager,
                          LockFreeFifo<RtMidiEvent, 1024>& midiFifo,
                          LockFreeFifo<ControlCommand, 256>& controlFifo)
        : juce::Thread("SectorKeyLabRelay"),
          manager_(manager),
          midiFifo_(midiFifo),
          controlFifo_(controlFifo) {
    }

    void run() override {
        std::array<RtMidiEvent, 64> midiBuf{};
        std::array<ControlCommand, 64> ctrlBuf{};

        while (!threadShouldExit()) {
            bool didWork = false;

            const int midiCount = manager_.drainMidiEventsRt(
                midiBuf.data(), static_cast<int>(midiBuf.size()));
            for (int i = 0; i < midiCount; ++i) {
                midiFifo_.push(midiBuf[static_cast<size_t>(i)]);
                didWork = true;
            }

            const int ctrlCount = manager_.drainControlCommandsRt(
                ctrlBuf.data(), static_cast<int>(ctrlBuf.size()));
            for (int i = 0; i < ctrlCount; ++i) {
                controlFifo_.push(ctrlBuf[static_cast<size_t>(i)]);
                didWork = true;
            }

            if (!didWork) {
                wait(1);
            }
        }
    }

private:
    MidiControllerManager& manager_;
    LockFreeFifo<RtMidiEvent, 1024>& midiFifo_;
    LockFreeFifo<ControlCommand, 256>& controlFifo_;
};

KeyLabBridge::KeyLabBridge(EngineTelemetry& telemetry,
                           LockFreeFifo<RtMidiEvent, 1024>& midiToAudioFifo,
                           LockFreeFifo<ControlCommand, 256>& controlToAudioFifo,
                           StripNameProvider stripNameProvider)
    : manager_(telemetry, std::move(stripNameProvider)),
      midiToAudioFifo_(&midiToAudioFifo),
      controlToAudioFifo_(&controlToAudioFifo) {
}

KeyLabBridge::KeyLabBridge(EngineTelemetry& telemetry,
                           StripNameProvider stripNameProvider)
    : manager_(telemetry, std::move(stripNameProvider)) {
}

KeyLabBridge::~KeyLabBridge() {
    stop();
}

void KeyLabBridge::start() {
    stop();
    manager_.start();

    if (midiToAudioFifo_ != nullptr && controlToAudioFifo_ != nullptr) {
        relayThread_ = std::make_unique<LegacyFifoRelayThread>(
            manager_, *midiToAudioFifo_, *controlToAudioFifo_);
        relayThread_->startThread(juce::Thread::Priority::high);
    }
}

void KeyLabBridge::stop() {
    if (relayThread_ != nullptr) {
        relayThread_->signalThreadShouldExit();
        relayThread_->notify();
        relayThread_->stopThread(1000);
        relayThread_.reset();
    }
    manager_.stop();
}

void KeyLabBridge::triggerPanic() {
    manager_.triggerPanic();
}

} // namespace sector::midi
