#include "KeyLabBridge.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sector::midi {

namespace {

constexpr int kMidiPortChannelPads = 10;
constexpr int kPadBaseNote = 36;
constexpr int kPadMaxNote = 51;
constexpr int kMasterFaderCc = 85;
constexpr std::array<int, kNumStrips> kFactoryFaderCcs = {73, 75, 79, 72, 80, 81, 82, 83};

constexpr int64_t kBootSplashDurationMs = 1500;
constexpr int64_t kDoubleStopPanicWindowMs = 450;

// DAW port transport & select note numbers (Mackie Control / Arturia DAW mapping)
constexpr int kDawSelectBaseA = 0x18; // 24..31
constexpr int kDawSelectMaxA = 0x1F;
constexpr int kDawSelectMasterA = 0x20;
constexpr int kDawSelectBaseB = 0x22; // 34..41
constexpr int kDawSelectMaxB = 0x29;
constexpr int kDawSelectMasterB = 0x2A;

constexpr int kDawTransportLoop = 0x56;   // 86
constexpr int kDawTransportStop = 0x5D;   // 93
constexpr int kDawTransportPlay = 0x5E;   // 94
constexpr int kDawTransportRecord = 0x5F; // 95

// Tracked LED cache slots (0..28)
constexpr size_t kLedSlotSelectBase = 0;     // 0..7
constexpr size_t kLedSlotSelectMaster = 8;   // 8
constexpr size_t kLedSlotPadBase = 9;        // 9..24
constexpr size_t kLedSlotTransportStop = 25;
constexpr size_t kLedSlotTransportPlay = 26;
constexpr size_t kLedSlotTransportRecord = 27;
constexpr size_t kLedSlotTransportLoop = 28;

} // namespace

KeyLabBridge::KeyLabBridge(EngineTelemetry& telemetry,
                           LockFreeFifo<RtMidiEvent, 1024>& midiToAudioFifo,
                           LockFreeFifo<ControlCommand, 256>& controlToAudioFifo,
                           StripNameProvider stripNameProvider)
    : telemetry_(telemetry),
      midiToAudioFifo_(midiToAudioFifo),
      controlToAudioFifo_(controlToAudioFifo),
      stripNameProvider_(std::move(stripNameProvider)) {
}

KeyLabBridge::~KeyLabBridge() {
    stop();
}

void KeyLabBridge::start() {
    stop();

    const auto inputDevices = juce::MidiInput::getAvailableDevices();
    const auto outputDevices = juce::MidiOutput::getAvailableDevices();

    juce::Logger::writeToLog("KeyLabBridge: Enumerating MIDI inputs (" + juce::String(inputDevices.size()) + ")");
    for (const auto& device : inputDevices) {
        juce::Logger::writeToLog("  MIDI IN : " + device.name + " [" + device.identifier + "]");
        if (!midiInput_ && device.name.containsIgnoreCase("KeyLab mkII 88 MIDI")) {
            midiInput_ = juce::MidiInput::openDevice(device.identifier, this);
            if (midiInput_) {
                midiInput_->start();
                midiPortName_ = device.name.toStdString();
            }
        } else if (!dawInput_ && device.name.containsIgnoreCase("KeyLab mkII 88 DAW")) {
            dawInput_ = juce::MidiInput::openDevice(device.identifier, this);
            if (dawInput_) {
                dawInput_->start();
                if (dawPortName_.empty()) {
                    dawPortName_ = device.name.toStdString();
                }
            }
        }
    }

    juce::Logger::writeToLog("KeyLabBridge: Enumerating MIDI outputs (" + juce::String(outputDevices.size()) + ")");
    for (const auto& device : outputDevices) {
        juce::Logger::writeToLog("  MIDI OUT: " + device.name + " [" + device.identifier + "]");
        if (!midiOutput_ && device.name.containsIgnoreCase("KeyLab mkII 88 MIDI")) {
            midiOutput_ = juce::MidiOutput::openDevice(device.identifier);
            if (midiOutput_ && midiPortName_.empty()) {
                midiPortName_ = device.name.toStdString();
            }
        } else if (!dawOutput_ && device.name.containsIgnoreCase("KeyLab mkII 88 DAW")) {
            dawOutput_ = juce::MidiOutput::openDevice(device.identifier);
            if (dawOutput_) {
                dawPortName_ = device.name.toStdString();
            }
        }
    }

    lcdInitialized_ = false;
    ledCacheValid_.fill(false);
    timerTickCount_ = 0;
    lastStopPressMs_ = 0;

    sendLcdIfDirty("SECTOR", "WORKSTATION");
    startTimeMs_ = juce::Time::currentTimeMillis();
    startTimerHz(30);
}

void KeyLabBridge::stop() {
    stopTimer();

    if (midiInput_) {
        midiInput_->stop();
        midiInput_.reset();
    }
    if (dawInput_) {
        dawInput_->stop();
        dawInput_.reset();
    }

    midiOutput_.reset();
    dawOutput_.reset();

    midiPortName_.clear();
    dawPortName_.clear();
    lcdInitialized_ = false;
    ledCacheValid_.fill(false);
}

void KeyLabBridge::triggerPanic() {
    ControlCommand cmd;
    cmd.type = ControlCommandType::TriggerPanic;
    controlToAudioFifo_.push(cmd);

    if (midiOutput_ != nullptr) {
        const auto events = buildPanicMidiEvents();
        for (const auto& ev : events) {
            midiOutput_->sendMessageNow(juce::MidiMessage(ev.status, ev.data1, ev.data2));
        }
    }
}

void KeyLabBridge::handleIncomingMidiMessage(juce::MidiInput* source,
                                             const juce::MidiMessage& message) {
    if (source == midiInput_.get()) {
        handleMidiPortMessage(message);
    } else if (source == dawInput_.get()) {
        handleDawPortMessage(message);
    }
}

void KeyLabBridge::handleMidiPortMessage(const juce::MidiMessage& msg) {
    if (msg.isNoteOn(false) && msg.getVelocity() > 0 && msg.getChannel() == kMidiPortChannelPads) {
        const int note = msg.getNoteNumber();
        if (note >= kPadBaseNote && note <= kPadMaxNote) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::TriggerLooperPad;
            cmd.targetIndex = note - kPadBaseNote;
            controlToAudioFifo_.push(cmd);
            return;
        }
    }

    if (msg.isController()) {
        const int cc = msg.getControllerNumber();
        const float normalized = normalizedFromCc7Bit(msg.getControllerValue());

        for (int i = 0; i < kNumStrips; ++i) {
            if (cc == kFactoryFaderCcs[static_cast<size_t>(i)]) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetStripGain;
                cmd.targetIndex = i;
                cmd.floatValue = normalized;
                controlToAudioFifo_.push(cmd);
                return;
            }
        }

        if (cc == kMasterFaderCc) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalized;
            controlToAudioFifo_.push(cmd);
            return;
        }
    }

    if (msg.isNoteOnOrOff() || msg.isController() || msg.isPitchWheel() ||
        msg.isChannelPressure() || msg.isAftertouch()) {
        const uint8_t* raw = msg.getRawData();
        const int size = msg.getRawDataSize();
        if (raw != nullptr && size >= 1 && size <= 3) {
            RtMidiEvent ev;
            ev.status = raw[0];
            ev.data1 = (size >= 2) ? raw[1] : 0;
            ev.data2 = (size >= 3) ? raw[2] : 0;
            ev.sourcePort = 0; // KeyLab MIDI
            ev.sampleOffset = 0;
            ev.targetStrip = -1;
            midiToAudioFifo_.push(ev);
        }
    }
}

void KeyLabBridge::handleDawPortMessage(const juce::MidiMessage& msg) {
    if (msg.isPitchWheel()) {
        const int channel = msg.getChannel();
        const float normalized = normalizedFromPitchBend(msg.getPitchWheelValue());
        if (channel >= 1 && channel <= kNumStrips) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = channel - 1;
            cmd.floatValue = normalized;
            controlToAudioFifo_.push(cmd);
        } else if (channel == 9) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalized;
            controlToAudioFifo_.push(cmd);
        }
        return;
    }

    if (!msg.isNoteOn(false) || msg.getVelocity() == 0) {
        return;
    }

    const int note = msg.getNoteNumber();
    if (note >= kDawSelectBaseA && note <= kDawSelectMaxA) {
        handleSelectButtonPress(note - kDawSelectBaseA);
        return;
    }
    if (note >= kDawSelectBaseB && note <= kDawSelectMaxB) {
        handleSelectButtonPress(note - kDawSelectBaseB);
        return;
    }
    if (note == kDawSelectMasterA || note == kDawSelectMasterB) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetMultiLayerMode;
        cmd.boolValue = !telemetry_.multiLayerMode.load(std::memory_order_relaxed);
        controlToAudioFifo_.push(cmd);
        return;
    }

    if (note == kDawTransportStop) {
        handleStopButtonPress();
    } else if (note == kDawTransportPlay) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetTransportPlay;
        controlToAudioFifo_.push(cmd);
    } else if (note == kDawTransportRecord) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetTransportRecord;
        controlToAudioFifo_.push(cmd);
    } else if (note == kDawTransportLoop) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetLoopEnabled;
        cmd.boolValue = !telemetry_.loopEnabled.load(std::memory_order_relaxed);
        controlToAudioFifo_.push(cmd);
    }
}

void KeyLabBridge::handleSelectButtonPress(int selectIndex) {
    if (selectIndex < 0 || selectIndex >= kNumStrips) {
        return;
    }

    const bool multiLayer = telemetry_.multiLayerMode.load(std::memory_order_relaxed);
    if (multiLayer) {
        const bool wasArmed =
            telemetry_.strips[static_cast<size_t>(selectIndex)].armed.load(std::memory_order_relaxed);
        ControlCommand armCmd;
        armCmd.type = ControlCommandType::SetStripArmed;
        armCmd.targetIndex = selectIndex;
        armCmd.boolValue = !wasArmed;
        controlToAudioFifo_.push(armCmd);
    }

    ControlCommand selectCmd;
    selectCmd.type = ControlCommandType::SelectActiveStrip;
    selectCmd.targetIndex = selectIndex;
    controlToAudioFifo_.push(selectCmd);
}

void KeyLabBridge::handleStopButtonPress() {
    const int64_t nowMs = juce::Time::currentTimeMillis();
    if (lastStopPressMs_ > 0 && (nowMs - lastStopPressMs_) <= kDoubleStopPanicWindowMs) {
        lastStopPressMs_ = 0;
        triggerPanic();
        return;
    }

    lastStopPressMs_ = nowMs;
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetTransportStop;
    controlToAudioFifo_.push(cmd);
}

void KeyLabBridge::timerCallback() {
    const bool pulseHigh = ((timerTickCount_ / 8) % 2) == 0;
    ++timerTickCount_;

    const int64_t elapsedMs = juce::Time::currentTimeMillis() - startTimeMs_;
    if (elapsedMs < kBootSplashDurationMs) {
        sendLcdIfDirty("SECTOR", "WORKSTATION");
    } else {
        const int stripIdx = std::clamp(
            telemetry_.activeStripIndex.load(std::memory_order_relaxed),
            0,
            kNumStrips - 1);

        std::string stripName = stripNameProvider_
            ? stripNameProvider_(stripIdx)
            : ("Strip " + std::to_string(stripIdx + 1));
        if (stripName.empty()) {
            stripName = "Strip " + std::to_string(stripIdx + 1);
        }

        const auto& stripTel = telemetry_.strips[static_cast<size_t>(stripIdx)];
        const int minNote = stripTel.minNote.load(std::memory_order_relaxed);
        const int maxNote = stripTel.maxNote.load(std::memory_order_relaxed);
        const std::string split = formatKeySplitLabel(minNote, maxNote);

        const std::string prefix = std::to_string(stripIdx + 1) + ":";
        std::string line1;
        if (prefix.size() + 1 + split.size() < kLcdLineWidth) {
            const size_t maxNameLen = kLcdLineWidth - prefix.size() - 1 - split.size();
            const std::string nameTrunc = stripName.substr(0, maxNameLen);
            const size_t pad = maxNameLen - nameTrunc.size();
            line1 = prefix + nameTrunc + std::string(1 + pad, ' ') + split;
        } else {
            line1 = (prefix + stripName + " " + split).substr(0, kLcdLineWidth);
        }

        const int bpmInt = static_cast<int>(
            std::lround(telemetry_.bpm.load(std::memory_order_relaxed)));
        const int bar = std::max(1, telemetry_.currentBar.load(std::memory_order_relaxed));
        const int beat = std::max(1, telemetry_.currentBeat.load(std::memory_order_relaxed));
        const bool multiLayer = telemetry_.multiLayerMode.load(std::memory_order_relaxed);

        const std::string left = std::to_string(bpmInt) + "BPM "
            + std::to_string(bar) + "." + std::to_string(beat);
        const std::string modeTag = multiLayer ? "M" : "S";
        std::string line2;
        if (left.size() + 1 + modeTag.size() <= kLcdLineWidth) {
            const size_t pad = kLcdLineWidth - left.size() - modeTag.size();
            line2 = left + std::string(pad, ' ') + modeTag;
        } else {
            line2 = (left + " " + modeTag).substr(0, kLcdLineWidth);
        }

        sendLcdIfDirty(line1, line2);
    }

    // Select 1..8 LEDs (0x22..0x29)
    for (size_t i = 0; i < static_cast<size_t>(kNumStrips); ++i) {
        const bool activeOrArmed =
            telemetry_.strips[i].armed.load(std::memory_order_relaxed) ||
            telemetry_.strips[i].inputMonitoring.load(std::memory_order_relaxed);
        RgbColor color = kStripKeyLabColors[i];
        if (!activeOrArmed) {
            color.r = static_cast<uint8_t>(color.r / 5);
            color.g = static_cast<uint8_t>(color.g / 5);
            color.b = static_cast<uint8_t>(color.b / 5);
        }
        sendLedIfDirty(kLedSlotSelectBase + i,
                       static_cast<uint8_t>(kLedSelectBase + i),
                       color);
    }

    // Select 9 / Master LED (0x2A)
    const bool multiLayer = telemetry_.multiLayerMode.load(std::memory_order_relaxed);
    const RgbColor masterColor = multiLayer
        ? RgbColor{0x0A, 0x1F, 0x1F}
        : RgbColor{0x03, 0x03, 0x03};
    sendLedIfDirty(kLedSlotSelectMaster, kLedSelectMaster, masterColor);

    // Pad 1..16 LEDs (0x70..0x7F)
    for (size_t p = 0; p < static_cast<size_t>(kNumLooperPads); ++p) {
        const uint8_t rawState = telemetry_.padStates[p].load(std::memory_order_relaxed);
        const auto padState = (rawState <= static_cast<uint8_t>(PadState::Muted))
            ? static_cast<PadState>(rawState)
            : PadState::Empty;
        sendLedIfDirty(kLedSlotPadBase + p,
                       static_cast<uint8_t>(kLedPadBase + p),
                       getPadLedColor(padState, pulseHigh));
    }

    // Transport LEDs (0x6C..0x6F)
    const bool isPlaying = telemetry_.isPlaying.load(std::memory_order_relaxed);
    const bool isRecording = telemetry_.isRecording.load(std::memory_order_relaxed);
    const bool loopEnabled = telemetry_.loopEnabled.load(std::memory_order_relaxed);

    const RgbColor stopColor = (!isPlaying && !isRecording)
        ? RgbColor{0x1F, 0x1F, 0x1F}
        : RgbColor{0x04, 0x04, 0x04};
    const RgbColor playColor = isPlaying
        ? RgbColor{0x00, 0x1F, 0x04}
        : RgbColor{0x00, 0x05, 0x01};
    const RgbColor recordColor = isRecording
        ? (pulseHigh ? RgbColor{0x1F, 0x00, 0x00} : RgbColor{0x08, 0x00, 0x00})
        : RgbColor{0x05, 0x00, 0x00};
    const RgbColor loopColor = loopEnabled
        ? RgbColor{0x00, 0x15, 0x1F}
        : RgbColor{0x02, 0x04, 0x05};

    sendLedIfDirty(kLedSlotTransportStop, kLedTransportStop, stopColor);
    sendLedIfDirty(kLedSlotTransportPlay, kLedTransportPlay, playColor);
    sendLedIfDirty(kLedSlotTransportRecord, kLedTransportRecord, recordColor);
    sendLedIfDirty(kLedSlotTransportLoop, kLedTransportLoop, loopColor);
}

void KeyLabBridge::sendLcdIfDirty(const std::string& line1, const std::string& line2) {
    if (lcdInitialized_ && line1 == lastLcdLine1_ && line2 == lastLcdLine2_) {
        return;
    }

    const auto sysex = formatKeyLabLcdSysEx(line1, line2);
    sendRawSysExToDaw(sysex.data(), sysex.size());
    lastLcdLine1_ = line1;
    lastLcdLine2_ = line2;
    lcdInitialized_ = true;
}

void KeyLabBridge::sendLedIfDirty(size_t cacheSlot, uint8_t ledId, RgbColor color) {
    if (cacheSlot >= kNumTrackedLeds) {
        return;
    }
    if (ledCacheValid_[cacheSlot] && ledCache_[cacheSlot] == color) {
        return;
    }

    const auto sysex = formatKeyLabLedSysEx(ledId, color);
    sendRawSysExToDaw(sysex.data(), sysex.size());
    ledCache_[cacheSlot] = color;
    ledCacheValid_[cacheSlot] = true;
}

void KeyLabBridge::sendRawSysExToDaw(const uint8_t* data, size_t numBytes) {
    if (dawOutput_ == nullptr || data == nullptr || numBytes == 0) {
        return;
    }
    dawOutput_->sendMessageNow(juce::MidiMessage(data, static_cast<int>(numBytes)));
}

} // namespace sector::midi
