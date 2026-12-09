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
constexpr uint32_t kReconnectCheckIntervalTicks = 45; // ~1.5 s at 30 Hz
constexpr int kMaxLedSysExPerTick = 2; // Pace SysEx bursts cleanly across MIDI + DAW ports

// DAW port note numbers (Mackie Control / Arturia KeyLab MkII DAW mapping)
constexpr int kDawRecBase = 0x00;    // 0..7
constexpr int kDawRecMax = 0x07;
constexpr int kDawSoloBase = 0x08;   // 8..15
constexpr int kDawSoloMax = 0x0F;
constexpr int kDawMuteBase = 0x10;   // 16..23
constexpr int kDawMuteMax = 0x17;
constexpr int kDawSelectBaseA = 0x18; // 24..31 (MCU Select 1..8)
constexpr int kDawSelectMaxA = 0x1F;
constexpr int kDawSelectMasterA = 0x20;
constexpr int kDawSelectBaseB = 0x22; // 34..41 (Arturia direct LED/button IDs)
constexpr int kDawSelectMaxB = 0x29;
constexpr int kDawSelectMasterB = 0x2A;
constexpr int kDawSelectMasterC = 0x32; // 50 (KeyLab MkII Master/Select 9 in MCU modes)
constexpr int kDawSelectMasterD = 0x33; // 51
constexpr int kDawCommandRead = 0x4A;   // 74 (KeyLab DAW Command Center "Read" -> Multi toggle fallback)

constexpr int kDawTransportLoop = 0x56;      // 86
constexpr int kDawTransportMetronome = 0x59; // 89
constexpr int kDawTransportStop = 0x5D;      // 93
constexpr int kDawTransportPlay = 0x5E;      // 94
constexpr int kDawTransportRecord = 0x5F;    // 95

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
                midiInputId_ = device.identifier;
            }
        } else if (!dawInput_ && device.name.containsIgnoreCase("KeyLab mkII 88 DAW")) {
            dawInput_ = juce::MidiInput::openDevice(device.identifier, this);
            if (dawInput_) {
                dawInput_->start();
                dawInputId_ = device.identifier;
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
    lastHuiZone_ = -1;
    postBootResyncDone_ = false;
    selectResyncCountdown_.store(0, std::memory_order_relaxed);
    heldSelectButtons_.fill(false);
    chordLayerTriggered_ = false;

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
    midiInputId_.clear();
    dawInputId_.clear();
    lcdInitialized_ = false;
    ledCacheValid_.fill(false);
    lastHuiZone_ = -1;
}

void KeyLabBridge::checkAndReconnectPorts() {
    const auto inputDevices = juce::MidiInput::getAvailableDevices();
    bool midiFound = false;
    bool dawFound = false;
    bool needsReopen = false;

    for (const auto& d : inputDevices) {
        if (d.name.containsIgnoreCase("KeyLab mkII 88 MIDI")) {
            midiFound = true;
            if (!midiInput_ || d.identifier != midiInputId_) {
                needsReopen = true;
            }
        } else if (d.name.containsIgnoreCase("KeyLab mkII 88 DAW")) {
            dawFound = true;
            if (!dawInput_ || d.identifier != dawInputId_) {
                needsReopen = true;
            }
        }
    }

    if ((midiInput_ && !midiFound) || (dawInput_ && !dawFound)) {
        needsReopen = true;
    }

    if (needsReopen) {
        juce::Logger::writeToLog("KeyLabBridge: MIDI endpoint change detected (hardware reset/reconnect); reopening ports...");
        start();
    }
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
    // Check Arturia KeyLab SysEx button press on MIDI port (e.g. Multi button ID 0x2A)
    if (msg.isSysEx()) {
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (raw != nullptr && sz >= 12 &&
            raw[0] == 0xF0 && raw[1] == 0x00 && raw[2] == 0x20 && raw[3] == 0x6B &&
            raw[4] == 0x7F && raw[5] == 0x42 && raw[9] == kLedSelectMaster && raw[10] >= 0x40) {
            handleMultiModeToggle();
        }
        return;
    }

    if (msg.isNoteOn(false) && msg.getVelocity() > 0 && msg.getChannel() == kMidiPortChannelPads) {
        const int note = msg.getNoteNumber();
        if (note >= kPadBaseNote && note <= kPadMaxNote) {
            // KeyLab 88 MkII pads send MPC-style bottom-to-top notes (36..39 = bottom row, 48..51 = top row),
            // whereas faceplate labels (1..16), LED IDs (0x70..0x7F), and UI 4x4 grid are top-to-bottom.
            const int rawIdx = note - kPadBaseNote;
            const int rowFromTop = 3 - (rawIdx / 4);
            const int col = rawIdx % 4;

            ControlCommand cmd;
            cmd.type = ControlCommandType::TriggerLooperPad;
            cmd.targetIndex = rowFromTop * 4 + col;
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
        // Arturia MIDI-port Multi button CC fallback (CC 30 or CC 112)
        if ((cc == 30 || cc == 112) && msg.getControllerValue() >= 64) {
            handleMultiModeToggle();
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
    // 0. Arturia SysEx button reports on DAW port (e.g. Multi button ID 0x2A)
    if (msg.isSysEx()) {
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (raw != nullptr && sz >= 12 &&
            raw[0] == 0xF0 && raw[1] == 0x00 && raw[2] == 0x20 && raw[3] == 0x6B &&
            raw[4] == 0x7F && raw[5] == 0x42 && raw[9] == kLedSelectMaster && raw[10] >= 0x40) {
            handleMultiModeToggle();
        }
        if (raw != nullptr && sz >= 3) {
            RtMidiEvent dbg{};
            dbg.status = 0xF0;
            dbg.data1 = (sz > 9) ? raw[9] : raw[1];
            dbg.data2 = (sz > 10) ? raw[10] : raw[2];
            dbg.sourcePort = 1;
            dawDebugLogFifo_.push(dbg);
        }
        return;
    }

    // 1. MCU 14-bit Pitch Wheel Faders (Ch 1..8 -> Strips 1..8, Ch 9 -> Master)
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

    // Queue non-fader DAW messages for lock-free diagnostic logging on message thread
    // (skip MCU fader touch sensor notes 0x68..0x70 to avoid log spam)
    if (msg.getRawData() != nullptr && msg.getRawDataSize() >= 2 && msg.getRawDataSize() <= 3) {
        const uint8_t* raw = msg.getRawData();
        const bool isFaderTouch = ((raw[0] & 0xF0) == 0x90) && (raw[1] >= 0x68 && raw[1] <= 0x70);
        if (!isFaderTouch) {
            RtMidiEvent dbg{};
            dbg.status = raw[0];
            dbg.data1 = raw[1];
            dbg.data2 = (msg.getRawDataSize() >= 3) ? raw[2] : 0;
            dbg.sourcePort = 1;
            dawDebugLogFifo_.push(dbg);
        }
    }

    // 2. HUI protocol & DAW-port CC controls (if KeyLab DAW preset is in HUI or CC mode)
    if (msg.isController()) {
        const int cc = msg.getControllerNumber();
        const int val = msg.getControllerValue();

        // HUI zone select (CC 15 / 0x0F) + switch action (CC 47 / 0x2F)
        if (cc == 0x0F) {
            lastHuiZone_ = val;
            return;
        }
        if (cc == 0x2F) {
            const bool pressed = (val & 0x40) != 0;
            const int port = val & 0x07;
            if (pressed && lastHuiZone_ >= 0 && lastHuiZone_ < kNumStrips) {
                if (port == 1) {
                    handleSelectButtonPress(lastHuiZone_);
                } else if (port == 2) {
                    handleMuteButtonPress(lastHuiZone_);
                } else if (port == 3) {
                    handleSoloButtonPress(lastHuiZone_);
                } else if (port == 7) {
                    handleRecButtonPress(lastHuiZone_);
                }
            } else if (pressed && lastHuiZone_ == 0x0E) {
                // HUI transport zone
                if (port == 3) {
                    handleStopButtonPress();
                } else if (port == 4) {
                    ControlCommand cmd;
                    cmd.type = ControlCommandType::SetTransportPlay;
                    cmd.boolValue = !telemetry_.isPlaying.load(std::memory_order_relaxed);
                    controlToAudioFifo_.push(cmd);
                } else if (port == 5) {
                    ControlCommand cmd;
                    cmd.type = ControlCommandType::SetTransportRecord;
                    cmd.boolValue = !telemetry_.isRecording.load(std::memory_order_relaxed);
                    controlToAudioFifo_.push(cmd);
                } else if (port == 0) {
                    ControlCommand cmd;
                    cmd.type = ControlCommandType::SetLoopEnabled;
                    cmd.boolValue = !telemetry_.loopEnabled.load(std::memory_order_relaxed);
                    controlToAudioFifo_.push(cmd);
                }
            }
            return;
        }

        // Factory CC fallback if faders or select buttons send CCs on DAW port
        const float normalized = normalizedFromCc7Bit(val);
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
        // KeyLab MkII Select buttons in Arturia CC DAW modes (CC 22..29 / CC 104..111)
        if (val >= 64) {
            if (cc >= 22 && cc <= 29) {
                handleSelectButtonPress(cc - 22);
                return;
            }
            if (cc >= 104 && cc <= 111) {
                handleSelectButtonPress(cc - 104);
                return;
            }
            if (cc == 30 || cc == 112) {
                handleMultiModeToggle();
                return;
            }
        }
        return;
    }

    // 3. MCU / Arturia DAW Note-On and Note-Off button events
    // On KeyLab 88 MkII, releasing a Select button causes internal MCU firmware to overwrite
    // Select LEDs locally; schedule a paced RGB re-assert ~66 ms after any Select key-down/key-up.
    // Also track physical Select 1..6 holds to support Chorded Hold+Tap MULTI layering!
    if (msg.isNoteOnOrOff()) {
        const int n = msg.getNoteNumber();
        const bool isRelease = msg.isNoteOff() || (msg.isNoteOn(false) && msg.getVelocity() == 0);
        const bool isSelectBtn =
            (n >= kDawSelectBaseA && n <= kDawSelectMaxA) ||
            (n >= kDawSelectBaseB && n <= kDawSelectMaxB) ||
            n == kDawSelectMasterA || n == kDawSelectMasterB ||
            n == kDawSelectMasterC || n == kDawSelectMasterD ||
            n == kDawCommandRead;
        if (isSelectBtn) {
            selectResyncCountdown_.store(4, std::memory_order_release);
        }
        if (isRelease) {
            if (n >= kDawSelectBaseA && n <= kDawSelectMaxA) {
                handleSelectButtonRelease(n - kDawSelectBaseA);
            } else if (n >= kDawSelectBaseB && n <= kDawSelectMaxB) {
                handleSelectButtonRelease(n - kDawSelectBaseB);
            }
            return;
        }
    }

    if (!msg.isNoteOn(false) || msg.getVelocity() == 0) {
        return;
    }

    const int note = msg.getNoteNumber();

    // Select 1..8 (MCU 0x18..0x1F or Arturia direct 0x22..0x29)
    if (note >= kDawSelectBaseA && note <= kDawSelectMaxA) {
        handleSelectButtonPress(note - kDawSelectBaseA);
        return;
    }
    if (note >= kDawSelectBaseB && note <= kDawSelectMaxB) {
        handleSelectButtonPress(note - kDawSelectBaseB);
        return;
    }

    // Mute 1..8 (MCU 0x10..0x17)
    if (note >= kDawMuteBase && note <= kDawMuteMax) {
        handleMuteButtonPress(note - kDawMuteBase);
        return;
    }

    // Solo 1..8 (MCU 0x08..0x0F)
    if (note >= kDawSoloBase && note <= kDawSoloMax) {
        handleSoloButtonPress(note - kDawSoloBase);
        return;
    }

    // Rec 1..8 (MCU 0x00..0x07)
    if (note >= kDawRecBase && note <= kDawRecMax) {
        handleRecButtonPress(note - kDawRecBase);
        return;
    }

    // Select 9 / Master / Multi OR DAW Command Center "Read" (0x4A) toggles Exclusive vs Multi-Layer mode
    if (note == kDawSelectMasterA || note == kDawSelectMasterB ||
        note == kDawSelectMasterC || note == kDawSelectMasterD ||
        note == kDawCommandRead) {
        handleMultiModeToggle();
        return;
    }

    // Transport buttons
    if (note == kDawTransportStop) {
        handleStopButtonPress();
    } else if (note == kDawTransportPlay) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetTransportPlay;
        cmd.boolValue = !telemetry_.isPlaying.load(std::memory_order_relaxed);
        controlToAudioFifo_.push(cmd);
    } else if (note == kDawTransportRecord) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetTransportRecord;
        cmd.boolValue = !telemetry_.isRecording.load(std::memory_order_relaxed);
        controlToAudioFifo_.push(cmd);
    } else if (note == kDawTransportLoop) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetLoopEnabled;
        cmd.boolValue = !telemetry_.loopEnabled.load(std::memory_order_relaxed);
        controlToAudioFifo_.push(cmd);
    } else if (note == kDawTransportMetronome) {
        ControlCommand cmd;
        cmd.type = ControlCommandType::SetMetronomeEnabled;
        cmd.boolValue = !telemetry_.metronomeEnabled.load(std::memory_order_relaxed);
        controlToAudioFifo_.push(cmd);
    }
}

void KeyLabBridge::handleMultiModeToggle() {
    const bool nextMulti = !telemetry_.multiLayerMode.load(std::memory_order_relaxed);
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetMultiLayerMode;
    cmd.boolValue = nextMulti;
    controlToAudioFifo_.push(cmd);
    selectResyncCountdown_.store(2, std::memory_order_release);
}

void KeyLabBridge::handleSelectButtonPress(int selectIndex) {
    if (selectIndex < 0 || selectIndex >= kNumStrips) {
        return;
    }

    const auto idxU = static_cast<size_t>(selectIndex);

    if (selectIndex < kNumInstrumentStrips) {
        // Chorded Hold + Tap layering: if another Select 1..6 button is already held down,
        // automatically enable MULTI mode and arm both instruments simultaneously!
        bool anotherSelectHeld = false;
        for (size_t s = 0; s < static_cast<size_t>(kNumInstrumentStrips); ++s) {
            if (s != idxU && heldSelectButtons_[s]) {
                anotherSelectHeld = true;
                break;
            }
        }
        heldSelectButtons_[idxU] = true;

        bool multiLayer = telemetry_.multiLayerMode.load(std::memory_order_relaxed);
        if (anotherSelectHeld && !multiLayer) {
            multiLayer = true;
            chordLayerTriggered_ = true;
            ControlCommand multiCmd;
            multiCmd.type = ControlCommandType::SetMultiLayerMode;
            multiCmd.boolValue = true;
            controlToAudioFifo_.push(multiCmd);
        }

        const bool wasArmed = telemetry_.strips[idxU].armed.load(std::memory_order_relaxed);
        const bool nextArmed = (anotherSelectHeld) ? true : (multiLayer ? !wasArmed : true);

        ControlCommand armCmd;
        armCmd.type = ControlCommandType::SetStripArmed;
        armCmd.targetIndex = selectIndex;
        armCmd.boolValue = nextArmed;
        controlToAudioFifo_.push(armCmd);
    } else {
        // Strips 7..8 (Mic & Guitar/Bass Hi-Z): toggle software input monitoring + record arming
        const bool wasMonitoring = telemetry_.strips[idxU].inputMonitoring.load(std::memory_order_relaxed);
        const bool nextState = !wasMonitoring;

        ControlCommand monCmd;
        monCmd.type = ControlCommandType::SetStripMonitoring;
        monCmd.targetIndex = selectIndex;
        monCmd.boolValue = nextState;
        controlToAudioFifo_.push(monCmd);

        ControlCommand armCmd;
        armCmd.type = ControlCommandType::SetStripArmed;
        armCmd.targetIndex = selectIndex;
        armCmd.boolValue = nextState;
        controlToAudioFifo_.push(armCmd);
    }

    ControlCommand selectCmd;
    selectCmd.type = ControlCommandType::SelectActiveStrip;
    selectCmd.targetIndex = selectIndex;
    controlToAudioFifo_.push(selectCmd);
}

void KeyLabBridge::handleSelectButtonRelease(int selectIndex) {
    if (selectIndex >= 0 && selectIndex < kNumInstrumentStrips) {
        heldSelectButtons_[static_cast<size_t>(selectIndex)] = false;
    }
    bool anyHeld = false;
    for (bool h : heldSelectButtons_) {
        if (h) {
            anyHeld = true;
            break;
        }
    }
    if (!anyHeld) {
        chordLayerTriggered_ = false;
    }
}

void KeyLabBridge::handleMuteButtonPress(int stripIndex) {
    if (stripIndex < 0 || stripIndex >= kNumStrips) return;
    const bool wasMuted = telemetry_.strips[static_cast<size_t>(stripIndex)].muted.load(std::memory_order_relaxed);
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetStripMute;
    cmd.targetIndex = stripIndex;
    cmd.boolValue = !wasMuted;
    controlToAudioFifo_.push(cmd);
}

void KeyLabBridge::handleSoloButtonPress(int stripIndex) {
    if (stripIndex < 0 || stripIndex >= kNumStrips) return;
    const bool wasSoloed = telemetry_.strips[static_cast<size_t>(stripIndex)].soloed.load(std::memory_order_relaxed);
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetStripSolo;
    cmd.targetIndex = stripIndex;
    cmd.boolValue = !wasSoloed;
    controlToAudioFifo_.push(cmd);
}

void KeyLabBridge::handleRecButtonPress(int stripIndex) {
    if (stripIndex < 0 || stripIndex >= kNumStrips) return;
    const auto idxU = static_cast<size_t>(stripIndex);
    const bool wasArmed = telemetry_.strips[idxU].armed.load(std::memory_order_relaxed);
    ControlCommand armCmd;
    armCmd.type = ControlCommandType::SetStripArmed;
    armCmd.targetIndex = stripIndex;
    armCmd.boolValue = !wasArmed;
    controlToAudioFifo_.push(armCmd);

    if (stripIndex >= kNumInstrumentStrips) {
        ControlCommand monCmd;
        monCmd.type = ControlCommandType::SetStripMonitoring;
        monCmd.targetIndex = stripIndex;
        monCmd.boolValue = !wasArmed;
        controlToAudioFifo_.push(monCmd);
    }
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

    // Drain non-RT DAW port debug events (helps verify exact hardware mapping in logs)
    RtMidiEvent dbg{};
    while (dawDebugLogFifo_.pop(dbg)) {
        if ((dbg.status & 0xF0) == 0x90 && dbg.data2 == 0) {
            continue; // skip note-off release noise
        }
        juce::Logger::writeToLog("KeyLab DAW RX: 0x"
            + juce::String::toHexString(dbg.status).paddedLeft('0', 2) + " 0x"
            + juce::String::toHexString(dbg.data1).paddedLeft('0', 2) + " 0x"
            + juce::String::toHexString(dbg.data2).paddedLeft('0', 2));
    }

    // Periodically verify CoreMIDI endpoints (auto-recovers if KeyLab was reset or replugged)
    if ((timerTickCount_ % kReconnectCheckIntervalTicks) == 0) {
        checkAndReconnectPorts();
    }

    const int64_t elapsedMs = juce::Time::currentTimeMillis() - startTimeMs_;
    if (elapsedMs < kBootSplashDurationMs) {
        sendLcdIfDirty("SECTOR", "WORKSTATION");
    } else {
        // One-time post-boot full LED/LCD resync after splash + AudioUnit init settle
        if (!postBootResyncDone_) {
            postBootResyncDone_ = true;
            lcdInitialized_ = false;
            ledCacheValid_.fill(false);
        }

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

    // Re-assert all 9 Select RGB LEDs right after physical KeyLab Select button press/release
    // or whenever Single <-> Multi mode toggles, so every button reflects its exact UI hue.
    const bool multiLayer = telemetry_.multiLayerMode.load(std::memory_order_relaxed);
    if (multiLayer != lastMultiLayerState_) {
        lastMultiLayerState_ = multiLayer;
        for (size_t i = 0; i <= kLedSlotSelectMaster; ++i) {
            ledCacheValid_[i] = false;
        }
    }

    int resyncTicks = selectResyncCountdown_.load(std::memory_order_acquire);
    if (resyncTicks > 0) {
        if (selectResyncCountdown_.compare_exchange_strong(resyncTicks, resyncTicks - 1, std::memory_order_acq_rel)) {
            if (resyncTicks == 1) {
                for (size_t i = 0; i <= kLedSlotSelectMaster; ++i) {
                    ledCacheValid_[i] = false;
                }
            }
        }
    }

    // Paced LED updates (max kMaxLedSysExPerTick per 30 Hz tick) so KeyLab's USB-MIDI
    // SysEx buffer never overflows during full console initialization.
    int sentThisTick = 0;
    auto trySendLed = [&](size_t cacheSlot, uint8_t ledId, RgbColor color) {
        if (sentThisTick >= kMaxLedSysExPerTick) {
            return;
        }
        if (sendLedIfDirty(cacheSlot, ledId, color)) {
            ++sentThisTick;
        }
    };

    // Select 1..8 LEDs (0x22..0x29):
    // Consistent in BOTH Single and Multi modes:
    // - ON (armed / monitoring): full bright UI channel color
    // - OFF (unarmed): faded version of the exact same UI channel color
    for (size_t i = 0; i < static_cast<size_t>(kNumStrips); ++i) {
        const bool activeOrArmed =
            telemetry_.strips[i].armed.load(std::memory_order_relaxed) ||
            telemetry_.strips[i].inputMonitoring.load(std::memory_order_relaxed);
        const RgbColor color = activeOrArmed
            ? kStripKeyLabColors[i]
            : kStripKeyLabFadedColors[i];
        trySendLed(kLedSlotSelectBase + i,
                   static_cast<uint8_t>(kLedSelectBase + i),
                   color);
    }

    // Select 9 / Master / Multi LED (0x2A) + DAW Command Center "Read" LED (MCU 0x4A):
    // Bright when MULTI mode is ON, faded cyan when Single mode.
    const RgbColor masterColor = multiLayer
        ? RgbColor{0x0A, 0x1F, 0x1F}
        : RgbColor{0x02, 0x05, 0x05};
    const bool masterWasValid = ledCacheValid_[kLedSlotSelectMaster];
    const bool masterChanged = !masterWasValid || !(ledCache_[kLedSlotSelectMaster] == masterColor);
    if (masterChanged && sentThisTick < kMaxLedSysExPerTick) {
        // Also drive monochrome SysEx for 0x2A (some KeyLab MkII revisions treat 0x2A as monochrome white)
        // and MCU Note 0x4A LED for the DAW Command Center "Read" button.
        const std::array<uint8_t, 12> mono2a = {
            0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x10, kLedSelectMaster,
            static_cast<uint8_t>(multiLayer ? 0x7F : 0x00), 0xF7
        };
        sendRawSysExToKeyLab(mono2a.data(), mono2a.size());
        if (dawOutput_ != nullptr) {
            dawOutput_->sendMessageNow(juce::MidiMessage::noteOn(
                1, kDawCommandRead, static_cast<uint8_t>(multiLayer ? 0x7F : 0x00)));
        }
    }
    trySendLed(kLedSlotSelectMaster, kLedSelectMaster, masterColor);

    // Pad 1..16 LEDs (0x70..0x7F)
    for (size_t p = 0; p < static_cast<size_t>(kNumLooperPads); ++p) {
        const uint8_t rawState = telemetry_.padStates[p].load(std::memory_order_relaxed);
        const auto padState = (rawState <= static_cast<uint8_t>(PadState::Muted))
            ? static_cast<PadState>(rawState)
            : PadState::Empty;
        RgbColor padColor = getPadLedColor(padState, pulseHigh);
        if (padState == PadState::Empty) {
            // Visible dim white on KeyLab MkII pads (0x04 can look nearly dark under room light)
            padColor = RgbColor{0x07, 0x07, 0x07};
        }
        trySendLed(kLedSlotPadBase + p,
                   static_cast<uint8_t>(kLedPadBase + p),
                   padColor);
    }

    // Transport LEDs (0x6C..0x6F)
    const bool isPlaying = telemetry_.isPlaying.load(std::memory_order_relaxed);
    const bool isRecording = telemetry_.isRecording.load(std::memory_order_relaxed);
    const bool loopEnabled = telemetry_.loopEnabled.load(std::memory_order_relaxed);

    const RgbColor stopColor = (!isPlaying && !isRecording)
        ? RgbColor{0x1F, 0x1F, 0x1F}
        : RgbColor{0x07, 0x07, 0x07};
    const RgbColor playColor = isPlaying
        ? RgbColor{0x00, 0x1F, 0x04}
        : RgbColor{0x00, 0x08, 0x02};
    const RgbColor recordColor = isRecording
        ? (pulseHigh ? RgbColor{0x1F, 0x00, 0x00} : RgbColor{0x09, 0x00, 0x00})
        : RgbColor{0x08, 0x00, 0x00};
    const RgbColor loopColor = loopEnabled
        ? RgbColor{0x00, 0x18, 0x1F}
        : RgbColor{0x04, 0x07, 0x08};

    trySendLed(kLedSlotTransportStop, kLedTransportStop, stopColor);
    trySendLed(kLedSlotTransportPlay, kLedTransportPlay, playColor);
    trySendLed(kLedSlotTransportRecord, kLedTransportRecord, recordColor);
    trySendLed(kLedSlotTransportLoop, kLedTransportLoop, loopColor);
}

void KeyLabBridge::sendLcdIfDirty(const std::string& line1, const std::string& line2) {
    if (lcdInitialized_ && line1 == lastLcdLine1_ && line2 == lastLcdLine2_) {
        return;
    }

    const auto sysex = formatKeyLabLcdSysEx(line1, line2);
    sendRawSysExToKeyLab(sysex.data(), sysex.size());
    lastLcdLine1_ = line1;
    lastLcdLine2_ = line2;
    lcdInitialized_ = true;
}

bool KeyLabBridge::sendLedIfDirty(size_t cacheSlot, uint8_t ledId, RgbColor color) {
    if (cacheSlot >= kNumTrackedLeds) {
        return false;
    }
    if (ledCacheValid_[cacheSlot] && ledCache_[cacheSlot] == color) {
        return false;
    }

    const auto sysex = formatKeyLabLedSysEx(ledId, color);
    sendRawSysExToKeyLab(sysex.data(), sysex.size());
    ledCache_[cacheSlot] = color;
    ledCacheValid_[cacheSlot] = true;
    return true;
}

void KeyLabBridge::sendRawSysExToKeyLab(const uint8_t* data, size_t numBytes) {
    if (data == nullptr || numBytes == 0) {
        return;
    }
    const juce::MidiMessage msg(data, static_cast<int>(numBytes));
    // On Arturia KeyLab 88 MkII over macOS CoreMIDI, Arturia proprietary SysEx
    // (02 00 16 RGB LEDs and 04 00 60 LCD) is processed on KeyLab mkII 88 MIDI
    // as well as KeyLab mkII 88 DAW depending on active mode; send paced SysEx to both.
    if (midiOutput_ != nullptr) {
        midiOutput_->sendMessageNow(msg);
    }
    if (dawOutput_ != nullptr) {
        dawOutput_->sendMessageNow(msg);
    }
}

} // namespace sector::midi
