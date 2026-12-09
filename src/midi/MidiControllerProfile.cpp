#include "MidiControllerProfile.h"
#include "MidiLearnMap.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>

namespace sector::midi {

namespace {

constexpr int kMidiPortChannelPads = 10;
constexpr int kPadBaseNote = 36;
constexpr int kPadMaxNote = 51;
constexpr int kMasterFaderCc = 85;
constexpr std::array<int, kNumStrips> kKeyLabFactoryFaderCcs = {73, 75, 79, 72, 80, 81, 82, 83};
constexpr std::array<int, kNumStrips> kMiniLabDefaultEncoderCcs = {74, 71, 76, 77, 93, 73, 75, 114};

constexpr int64_t kBootSplashDurationMs = 1500;
constexpr int64_t kDoubleStopPanicWindowMs = 450;
constexpr int kMaxLedSysExPerTick = 2;

// KeyLab 88 MkII DAW port note numbers (Mackie Control / Arturia DAW mapping)
constexpr int kDawRecBase = 0x00;
constexpr int kDawRecMax = 0x07;
constexpr int kDawSoloBase = 0x08;
constexpr int kDawSoloMax = 0x0F;
constexpr int kDawMuteBase = 0x10;
constexpr int kDawMuteMax = 0x17;
constexpr int kDawSelectBaseA = 0x18;
constexpr int kDawSelectMaxA = 0x1F;
constexpr int kDawSelectMasterA = 0x20;
constexpr int kDawSelectBaseB = 0x22;
constexpr int kDawSelectMaxB = 0x29;
constexpr int kDawSelectMasterB = 0x2A;
constexpr int kDawSelectMasterC = 0x32;
constexpr int kDawSelectMasterD = 0x33;
constexpr int kDawCommandRead = 0x4A;

constexpr int kDawTransportLoop = 0x56;
constexpr int kDawTransportMetronome = 0x59;
constexpr int kDawTransportStop = 0x5D;
constexpr int kDawTransportPlay = 0x5E;
constexpr int kDawTransportRecord = 0x5F;

constexpr int kDawNavArrowLeft = 0x62;
constexpr int kDawNavArrowRight = 0x63;
constexpr int kDawJogClickA = 0x54;
constexpr int kDawJogClickB = 0x64;
constexpr int kDawJogClickC = 0x65;
constexpr int kDawJogWheelCc = 0x3C;

// Tracked LED cache slots (0..28)
constexpr size_t kLedSlotSelectBase = 0;
constexpr size_t kLedSlotSelectMaster = 8;
constexpr size_t kLedSlotPadBase = 9;
constexpr size_t kLedSlotTransportStop = 25;
constexpr size_t kLedSlotTransportPlay = 26;
constexpr size_t kLedSlotTransportRecord = 27;
constexpr size_t kLedSlotTransportLoop = 28;

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    if (haystack.size() < needle.size()) {
        return false;
    }
    const auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        });
    return it != haystack.end();
}

bool isMiniLabBasePortName(const std::string& portName) {
    return containsIgnoreCase(portName, "MiniLab") ||
           containsIgnoreCase(portName, "KeyLab Mini") ||
           containsIgnoreCase(portName, "KeyLab Essential");
}

bool hasDawToken(const std::string& portName) {
    return containsIgnoreCase(portName, "DAW") ||
           containsIgnoreCase(portName, "MCU") ||
           containsIgnoreCase(portName, "HUI");
}

bool isChannelMidiPassThroughStatus(uint8_t statusType) noexcept {
    return statusType == 0x80 || statusType == 0x90 ||
           statusType == 0xA0 || statusType == 0xB0 ||
           statusType == 0xD0 || statusType == 0xE0;
}

} // namespace

ControllerDecodeState ControllerDecodeState::fromTelemetry(const EngineTelemetry& telemetry,
                                                         int64_t timestampMs,
                                                         const MidiLearnMap* map) noexcept {
    ControllerDecodeState state;
    state.isPlaying = telemetry.isPlaying.load(std::memory_order_relaxed);
    state.isRecording = telemetry.isRecording.load(std::memory_order_relaxed);
    state.loopEnabled = telemetry.loopEnabled.load(std::memory_order_relaxed);
    state.metronomeEnabled = telemetry.metronomeEnabled.load(std::memory_order_relaxed);
    state.multiLayerMode = telemetry.multiLayerMode.load(std::memory_order_relaxed);
    state.activeStripIndex = telemetry.activeStripIndex.load(std::memory_order_relaxed);
    for (size_t i = 0; i < static_cast<size_t>(kNumStrips); ++i) {
        state.stripMuted[i] = telemetry.strips[i].muted.load(std::memory_order_relaxed);
        state.stripSoloed[i] = telemetry.strips[i].soloed.load(std::memory_order_relaxed);
        state.stripArmed[i] = telemetry.strips[i].armed.load(std::memory_order_relaxed);
        state.stripMonitoring[i] = telemetry.strips[i].inputMonitoring.load(std::memory_order_relaxed);
    }
    state.nowMs = timestampMs;
    state.learnMap = map;
    return state;
}

// ============================================================================
// KeyLab88Mk2Profile
// ============================================================================

KeyLab88Mk2Profile::KeyLab88Mk2Profile() {
    reset();
}

bool KeyLab88Mk2Profile::matchesMidiPort(const std::string& portName) const {
    return containsIgnoreCase(portName, "KeyLab mkII 88 MIDI");
}

bool KeyLab88Mk2Profile::matchesDawPort(const std::string& portName) const {
    return containsIgnoreCase(portName, "KeyLab mkII 88 DAW");
}

void KeyLab88Mk2Profile::reset() {
    lastHuiZone_ = -1;
    lastStopPressMs_ = 0;
    heldSelectButtons_.fill(false);
    chordLayerTriggered_ = false;
    selectResyncCountdown_.store(0, std::memory_order_relaxed);
    lastLcdLine1_.clear();
    lastLcdLine2_.clear();
    lcdInitialized_ = false;
    postBootResyncDone_ = false;
    lastMultiLayerState_ = false;
    ledCache_.fill({});
    ledCacheValid_.fill(false);
}

void KeyLab88Mk2Profile::invalidateSelectLeds() {
    for (size_t i = 0; i <= kLedSlotSelectMaster; ++i) {
        ledCacheValid_[i] = false;
    }
}

void KeyLab88Mk2Profile::invalidateAllFeedback() {
    lcdInitialized_ = false;
    ledCacheValid_.fill(false);
}

DecodedMidiResult KeyLab88Mk2Profile::decodeMidiMessage(const uint8_t* bytes,
                                                       int numBytes,
                                                       bool isDawPort,
                                                       const ControllerDecodeState& state) {
    if (bytes == nullptr || numBytes <= 0) {
        return {};
    }
    if (isDawPort) {
        return decodeDawPortMessage(bytes, numBytes, state);
    }
    return decodeMidiPortMessage(bytes, numBytes, state);
}

DecodedMidiResult KeyLab88Mk2Profile::decodeMidiPortMessage(const uint8_t* bytes,
                                                           int numBytes,
                                                           const ControllerDecodeState& state) noexcept {
    DecodedMidiResult res;

    // Arturia KeyLab SysEx button press on MIDI port (e.g. Multi button ID 0x2A)
    if (bytes[0] == 0xF0) {
        if (numBytes >= 12 &&
            bytes[0] == 0xF0 && bytes[1] == 0x00 && bytes[2] == 0x20 && bytes[3] == 0x6B &&
            bytes[4] == 0x7F && bytes[5] == 0x42 && bytes[9] == kLedSelectMaster && bytes[10] >= 0x40) {
            handleMultiModeToggle(state, res);
        }
        res.handled = true;
        return res;
    }

    const uint8_t status = bytes[0];
    const uint8_t statusType = status & 0xF0;
    const int channel = static_cast<int>(status & 0x0F) + 1;

    // 16 Performance Pads (Ch 10, notes 36..51, bottom-left to top-right -> top-left to bottom-right)
    if (statusType == 0x90 && numBytes >= 3 && channel == kMidiPortChannelPads) {
        const int note = static_cast<int>(bytes[1] & 0x7F);
        const int vel = static_cast<int>(bytes[2] & 0x7F);
        if (vel > 0 && note >= kPadBaseNote && note <= kPadMaxNote) {
            const int rawIdx = note - kPadBaseNote;
            const int rowFromTop = 3 - (rawIdx / 4);
            const int col = rawIdx % 4;

            ControlCommand cmd;
            cmd.type = ControlCommandType::TriggerLooperPad;
            cmd.targetIndex = rowFromTop * 4 + col;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
    }

    // Factory Fader CCs & Multi CC fallback
    if (statusType == 0xB0 && numBytes >= 3) {
        const int cc = static_cast<int>(bytes[1] & 0x7F);
        const int val = static_cast<int>(bytes[2] & 0x7F);
        const float normalized = normalizedFromCc7Bit(val);

        for (int i = 0; i < kNumStrips; ++i) {
            if (cc == kKeyLabFactoryFaderCcs[static_cast<size_t>(i)]) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetStripGain;
                cmd.targetIndex = i;
                cmd.floatValue = normalized;
                res.addRtCommand(cmd);
                res.handled = true;
                return res;
            }
        }

        if (cc == kMasterFaderCc) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalized;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }

        if ((cc == 30 || cc == 112) && val >= 64) {
            handleMultiModeToggle(state, res);
            res.handled = true;
            return res;
        }
    }

    // Playable keys, sustain, mod wheel, pitch wheel, channel pressure, poly aftertouch
    if (isChannelMidiPassThroughStatus(statusType) && numBytes >= 1 && numBytes <= 3) {
        res.rtMidi.status = bytes[0];
        res.rtMidi.data1 = (numBytes >= 2) ? bytes[1] : 0;
        res.rtMidi.data2 = (numBytes >= 3) ? bytes[2] : 0;
        res.rtMidi.sourcePort = 0; // KeyLab MIDI
        res.rtMidi.sampleOffset = 0;
        res.rtMidi.targetStrip = -1;
        res.hasRtMidi = true;
        res.handled = true;
    }

    return res;
}

DecodedMidiResult KeyLab88Mk2Profile::decodeDawPortMessage(const uint8_t* bytes,
                                                          int numBytes,
                                                          const ControllerDecodeState& state) noexcept {
    DecodedMidiResult res;

    // 0. Arturia SysEx button reports on DAW port (e.g. Multi button ID 0x2A)
    if (bytes[0] == 0xF0) {
        if (numBytes >= 12 &&
            bytes[0] == 0xF0 && bytes[1] == 0x00 && bytes[2] == 0x20 && bytes[3] == 0x6B &&
            bytes[4] == 0x7F && bytes[5] == 0x42 && bytes[9] == kLedSelectMaster && bytes[10] >= 0x40) {
            handleMultiModeToggle(state, res);
        }
        if (numBytes >= 3) {
            res.queueDawDebugLog = true;
            res.debugLogEvent.status = 0xF0;
            res.debugLogEvent.data1 = (numBytes > 9) ? bytes[9] : bytes[1];
            res.debugLogEvent.data2 = (numBytes > 10) ? bytes[10] : bytes[2];
            res.debugLogEvent.sourcePort = 1;
        }
        res.handled = true;
        return res;
    }

    const uint8_t status = bytes[0];
    const uint8_t statusType = status & 0xF0;
    const int channel = static_cast<int>(status & 0x0F) + 1;

    // 1. MCU 14-bit Pitch Wheel Faders (Ch 1..8 -> Strips 1..8, Ch 9 -> Master)
    if (statusType == 0xE0 && numBytes >= 3) {
        const int pitch14 = static_cast<int>(bytes[1] & 0x7F) |
                            (static_cast<int>(bytes[2] & 0x7F) << 7);
        const float normalized = normalizedFromPitchBend(pitch14);
        if (channel >= 1 && channel <= kNumStrips) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = channel - 1;
            cmd.floatValue = normalized;
            res.addRtCommand(cmd);
        } else if (channel == 9) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalized;
            res.addRtCommand(cmd);
        }
        res.handled = true;
        return res;
    }

    // Queue non-fader DAW messages for lock-free diagnostic logging on message thread
    // (skip MCU fader touch sensor notes 0x68..0x70 to avoid log spam)
    if (numBytes >= 2 && numBytes <= 3) {
        const bool isFaderTouch = (statusType == 0x90) &&
                                  (bytes[1] >= 0x68 && bytes[1] <= 0x70);
        if (!isFaderTouch) {
            res.queueDawDebugLog = true;
            res.debugLogEvent.status = bytes[0];
            res.debugLogEvent.data1 = bytes[1];
            res.debugLogEvent.data2 = (numBytes >= 3) ? bytes[2] : 0;
            res.debugLogEvent.sourcePort = 1;
        }
    }

    // 2. HUI protocol, DAW-port CC controls, and captured LCD jog wheel (CC 0x3C)
    if (statusType == 0xB0 && numBytes >= 3) {
        const int cc = static_cast<int>(bytes[1] & 0x7F);
        const int val = static_cast<int>(bytes[2] & 0x7F);

        if (cc == 0x0F) {
            lastHuiZone_ = val;
            res.handled = true;
            return res;
        }
        if (cc == 0x2F) {
            const bool pressed = (val & 0x40) != 0;
            const int port = val & 0x07;
            if (pressed && lastHuiZone_ >= 0 && lastHuiZone_ < kNumStrips) {
                if (port == 1) {
                    handleSelectButtonPress(lastHuiZone_, state, res);
                } else if (port == 2) {
                    handleMuteButtonPress(lastHuiZone_, state, res);
                } else if (port == 3) {
                    handleSoloButtonPress(lastHuiZone_, state, res);
                } else if (port == 7) {
                    handleRecButtonPress(lastHuiZone_, state, res);
                }
            } else if (pressed && lastHuiZone_ == 0x0E) {
                if (port == 3) {
                    handleStopButtonPress(state, res);
                } else if (port == 4) {
                    ControlCommand cmd;
                    cmd.type = ControlCommandType::SetTransportPlay;
                    cmd.boolValue = !state.isPlaying;
                    res.addRtCommand(cmd);
                } else if (port == 5) {
                    ControlCommand cmd;
                    cmd.type = ControlCommandType::SetTransportRecord;
                    cmd.boolValue = !state.isRecording;
                    res.addRtCommand(cmd);
                } else if (port == 0) {
                    ControlCommand cmd;
                    cmd.type = ControlCommandType::SetLoopEnabled;
                    cmd.boolValue = !state.loopEnabled;
                    res.addRtCommand(cmd);
                }
            }
            res.handled = true;
            return res;
        }

        // Factory CC fallback if faders send CCs on DAW port
        const float normalized = normalizedFromCc7Bit(val);
        for (int i = 0; i < kNumStrips; ++i) {
            if (cc == kKeyLabFactoryFaderCcs[static_cast<size_t>(i)]) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetStripGain;
                cmd.targetIndex = i;
                cmd.floatValue = normalized;
                res.addRtCommand(cmd);
                res.handled = true;
                return res;
            }
        }
        if (cc == kMasterFaderCc) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalized;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }

        // Arturia CC DAW Select / Multi fallbacks
        if (val >= 64) {
            if (cc >= 22 && cc <= 29) {
                handleSelectButtonPress(cc - 22, state, res);
                res.handled = true;
                return res;
            }
            if (cc >= 104 && cc <= 111) {
                handleSelectButtonPress(cc - 104, state, res);
                res.handled = true;
                return res;
            }
            if (cc == 30 || cc == 112) {
                handleMultiModeToggle(state, res);
                res.handled = true;
                return res;
            }
        }

        // Captured R2 Hardware Bank/Rig Control: Center Jog Wheel next to LCD (CC 60 / 0x3C)
        if (cc == kDawJogWheelCc) {
            const int delta = decodeRelativeSignBit(val);
            if (delta != 0) {
                res.hostAction = HostActionType::RigSelectDelta;
                res.hostDelta = delta;
            }
            res.handled = true;
            return res;
        }

        res.handled = true;
        return res;
    }

    // 3. MCU / Arturia DAW Note-On and Note-Off button events
    if ((statusType == 0x80 || statusType == 0x90) && numBytes >= 3) {
        const int note = static_cast<int>(bytes[1] & 0x7F);
        const int vel = static_cast<int>(bytes[2] & 0x7F);
        const bool isRelease = (statusType == 0x80) || (statusType == 0x90 && vel == 0);
        const bool isSelectBtn =
            (note >= kDawSelectBaseA && note <= kDawSelectMaxA) ||
            (note >= kDawSelectBaseB && note <= kDawSelectMaxB) ||
            note == kDawSelectMasterA || note == kDawSelectMasterB ||
            note == kDawSelectMasterC || note == kDawSelectMasterD ||
            note == kDawCommandRead;

        if (isSelectBtn) {
            selectResyncCountdown_.store(4, std::memory_order_release);
            res.requestSelectLedResync = true;
            res.selectResyncTicks = 4;
        }

        if (isRelease) {
            if (note >= kDawSelectBaseA && note <= kDawSelectMaxA) {
                handleSelectButtonRelease(note - kDawSelectBaseA);
            } else if (note >= kDawSelectBaseB && note <= kDawSelectMaxB) {
                handleSelectButtonRelease(note - kDawSelectBaseB);
            }
            res.handled = true;
            return res;
        }

        // Note-On with vel > 0
        if (note >= kDawSelectBaseA && note <= kDawSelectMaxA) {
            handleSelectButtonPress(note - kDawSelectBaseA, state, res);
            res.handled = true;
            return res;
        }
        if (note >= kDawSelectBaseB && note <= kDawSelectMaxB) {
            handleSelectButtonPress(note - kDawSelectBaseB, state, res);
            res.handled = true;
            return res;
        }
        if (note >= kDawMuteBase && note <= kDawMuteMax) {
            handleMuteButtonPress(note - kDawMuteBase, state, res);
            res.handled = true;
            return res;
        }
        if (note >= kDawSoloBase && note <= kDawSoloMax) {
            handleSoloButtonPress(note - kDawSoloBase, state, res);
            res.handled = true;
            return res;
        }
        if (note >= kDawRecBase && note <= kDawRecMax) {
            handleRecButtonPress(note - kDawRecBase, state, res);
            res.handled = true;
            return res;
        }
        if (note == kDawSelectMasterA || note == kDawSelectMasterB ||
            note == kDawSelectMasterC || note == kDawSelectMasterD ||
            note == kDawCommandRead) {
            handleMultiModeToggle(state, res);
            res.handled = true;
            return res;
        }

        // Transport buttons
        if (note == kDawTransportStop) {
            handleStopButtonPress(state, res);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportPlay) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetTransportPlay;
            cmd.boolValue = !state.isPlaying;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportRecord) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetTransportRecord;
            cmd.boolValue = !state.isRecording;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportLoop) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetLoopEnabled;
            cmd.boolValue = !state.loopEnabled;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportMetronome) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMetronomeEnabled;
            cmd.boolValue = !state.metronomeEnabled;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }

        // Captured R2 Hardware Bank/Rig Controls: Left/Right arrows & Jog Click
        if (note == kDawNavArrowLeft) {
            res.hostAction = HostActionType::RigPrev;
            res.handled = true;
            return res;
        }
        if (note == kDawNavArrowRight) {
            res.hostAction = HostActionType::RigNext;
            res.handled = true;
            return res;
        }
        if (note == kDawJogClickA || note == kDawJogClickB || note == kDawJogClickC) {
            res.hostAction = HostActionType::RigConfirm;
            res.handled = true;
            return res;
        }
    }

    return res;
}

void KeyLab88Mk2Profile::handleSelectButtonPress(int selectIndex,
                                                 const ControllerDecodeState& state,
                                                 DecodedMidiResult& out) noexcept {
    if (selectIndex < 0 || selectIndex >= kNumStrips) {
        return;
    }

    const auto idxU = static_cast<size_t>(selectIndex);

    if (selectIndex < kNumInstrumentStrips) {
        bool anotherSelectHeld = false;
        for (size_t s = 0; s < static_cast<size_t>(kNumInstrumentStrips); ++s) {
            if (s != idxU && heldSelectButtons_[s]) {
                anotherSelectHeld = true;
                break;
            }
        }
        heldSelectButtons_[idxU] = true;

        bool multiLayer = state.multiLayerMode;
        if (anotherSelectHeld && !multiLayer) {
            multiLayer = true;
            chordLayerTriggered_ = true;
            ControlCommand multiCmd;
            multiCmd.type = ControlCommandType::SetMultiLayerMode;
            multiCmd.boolValue = true;
            out.addRtCommand(multiCmd);
        }

        const bool wasArmed = state.stripArmed[idxU];
        const bool nextArmed = anotherSelectHeld ? true : (multiLayer ? !wasArmed : true);

        ControlCommand armCmd;
        armCmd.type = ControlCommandType::SetStripArmed;
        armCmd.targetIndex = selectIndex;
        armCmd.boolValue = nextArmed;
        out.addRtCommand(armCmd);
    } else {
        const bool wasMonitoring = state.stripMonitoring[idxU];
        const bool nextState = !wasMonitoring;

        ControlCommand monCmd;
        monCmd.type = ControlCommandType::SetStripMonitoring;
        monCmd.targetIndex = selectIndex;
        monCmd.boolValue = nextState;
        out.addRtCommand(monCmd);

        ControlCommand armCmd;
        armCmd.type = ControlCommandType::SetStripArmed;
        armCmd.targetIndex = selectIndex;
        armCmd.boolValue = nextState;
        out.addRtCommand(armCmd);
    }

    ControlCommand selectCmd;
    selectCmd.type = ControlCommandType::SelectActiveStrip;
    selectCmd.targetIndex = selectIndex;
    out.addRtCommand(selectCmd);
}

void KeyLab88Mk2Profile::handleSelectButtonRelease(int selectIndex) noexcept {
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

void KeyLab88Mk2Profile::handleMuteButtonPress(int stripIndex,
                                               const ControllerDecodeState& state,
                                               DecodedMidiResult& out) noexcept {
    if (stripIndex < 0 || stripIndex >= kNumStrips) {
        return;
    }
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetStripMute;
    cmd.targetIndex = stripIndex;
    cmd.boolValue = !state.stripMuted[static_cast<size_t>(stripIndex)];
    out.addRtCommand(cmd);
}

void KeyLab88Mk2Profile::handleSoloButtonPress(int stripIndex,
                                               const ControllerDecodeState& state,
                                               DecodedMidiResult& out) noexcept {
    if (stripIndex < 0 || stripIndex >= kNumStrips) {
        return;
    }
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetStripSolo;
    cmd.targetIndex = stripIndex;
    cmd.boolValue = !state.stripSoloed[static_cast<size_t>(stripIndex)];
    out.addRtCommand(cmd);
}

void KeyLab88Mk2Profile::handleRecButtonPress(int stripIndex,
                                              const ControllerDecodeState& state,
                                              DecodedMidiResult& out) noexcept {
    if (stripIndex < 0 || stripIndex >= kNumStrips) {
        return;
    }
    const bool wasArmed = state.stripArmed[static_cast<size_t>(stripIndex)];

    ControlCommand armCmd;
    armCmd.type = ControlCommandType::SetStripArmed;
    armCmd.targetIndex = stripIndex;
    armCmd.boolValue = !wasArmed;
    out.addRtCommand(armCmd);

    if (stripIndex >= kNumInstrumentStrips) {
        ControlCommand monCmd;
        monCmd.type = ControlCommandType::SetStripMonitoring;
        monCmd.targetIndex = stripIndex;
        monCmd.boolValue = !wasArmed;
        out.addRtCommand(monCmd);
    }
}

void KeyLab88Mk2Profile::handleMultiModeToggle(const ControllerDecodeState& state,
                                               DecodedMidiResult& out) noexcept {
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetMultiLayerMode;
    cmd.boolValue = !state.multiLayerMode;
    out.addRtCommand(cmd);
    selectResyncCountdown_.store(2, std::memory_order_release);
    out.requestSelectLedResync = true;
    out.selectResyncTicks = 2;
}

void KeyLab88Mk2Profile::handleStopButtonPress(const ControllerDecodeState& state,
                                               DecodedMidiResult& out) noexcept {
    const int64_t nowMs = state.nowMs;
    if (lastStopPressMs_ > 0 && nowMs >= lastStopPressMs_ &&
        (nowMs - lastStopPressMs_) <= kDoubleStopPanicWindowMs) {
        lastStopPressMs_ = 0;
        ControlCommand cmd;
        cmd.type = ControlCommandType::TriggerPanic;
        out.addRtCommand(cmd);
        out.hostAction = HostActionType::Panic;
        return;
    }

    lastStopPressMs_ = nowMs;
    ControlCommand cmd;
    cmd.type = ControlCommandType::SetTransportStop;
    out.addRtCommand(cmd);
}

std::vector<OutboundFeedbackMessage> KeyLab88Mk2Profile::buildFeedbackMessages(
    const ControllerFeedbackState& state) {
    std::vector<OutboundFeedbackMessage> out;
    const bool pulseHigh = ((state.timerTickCount / 8) % 2) == 0;

    auto appendLcdIfDirty = [&](const std::string& line1, const std::string& line2) {
        if (lcdInitialized_ && line1 == lastLcdLine1_ && line2 == lastLcdLine2_) {
            return;
        }
        OutboundFeedbackMessage msg;
        msg.target = OutboundFeedbackMessage::TargetPort::Both;
        msg.bytes = formatKeyLabLcdSysEx(line1, line2);
        out.push_back(std::move(msg));
        lastLcdLine1_ = line1;
        lastLcdLine2_ = line2;
        lcdInitialized_ = true;
    };

    if (state.elapsedSinceStartMs < kBootSplashDurationMs) {
        appendLcdIfDirty("SECTOR", "WORKSTATION");
    } else {
        // One-time post-boot full LED/LCD resync after splash + AudioUnit init settle
        if (!postBootResyncDone_) {
            postBootResyncDone_ = true;
            lcdInitialized_ = false;
            ledCacheValid_.fill(false);
        }

        const int stripIdx = std::clamp(state.activeStripIndex, 0, kNumStrips - 1);
        std::string stripName = state.activeStripName.empty()
            ? ("Strip " + std::to_string(stripIdx + 1))
            : state.activeStripName;

        const std::string split = formatKeySplitLabel(state.activeMinNote, state.activeMaxNote);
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

        const int bpmInt = static_cast<int>(std::lround(state.bpm));
        const int bar = std::max(1, state.currentBar);
        const int beat = std::max(1, state.currentBeat);
        const std::string left = std::to_string(bpmInt) + "BPM " +
                                 std::to_string(bar) + "." + std::to_string(beat);
        const std::string modeTag = state.multiLayerMode ? "M" : "S";
        std::string line2;
        if (left.size() + 1 + modeTag.size() <= kLcdLineWidth) {
            const size_t pad = kLcdLineWidth - left.size() - modeTag.size();
            line2 = left + std::string(pad, ' ') + modeTag;
        } else {
            line2 = (left + " " + modeTag).substr(0, kLcdLineWidth);
        }

        appendLcdIfDirty(line1, line2);
    }

    if (state.multiLayerMode != lastMultiLayerState_) {
        lastMultiLayerState_ = state.multiLayerMode;
        invalidateSelectLeds();
    }

    int resyncTicks = selectResyncCountdown_.load(std::memory_order_acquire);
    if (resyncTicks > 0) {
        if (selectResyncCountdown_.compare_exchange_strong(
                resyncTicks, resyncTicks - 1, std::memory_order_acq_rel)) {
            if (resyncTicks == 1) {
                invalidateSelectLeds();
            }
        }
    }

    int sentThisTick = 0;
    auto trySendLed = [&](size_t cacheSlot, uint8_t ledId, RgbColor color) {
        if (sentThisTick >= kMaxLedSysExPerTick || cacheSlot >= kNumTrackedLeds) {
            return;
        }
        if (ledCacheValid_[cacheSlot] && ledCache_[cacheSlot] == color) {
            return;
        }
        const auto sysex = formatKeyLabLedSysEx(ledId, color);
        OutboundFeedbackMessage msg;
        msg.target = OutboundFeedbackMessage::TargetPort::Both;
        msg.bytes.assign(sysex.begin(), sysex.end());
        out.push_back(std::move(msg));
        ledCache_[cacheSlot] = color;
        ledCacheValid_[cacheSlot] = true;
        ++sentThisTick;
    };

    // Select 1..8 RGB LEDs (0x22..0x29) - NEVER send MCU noteOn(1, 0x18..0x1F)
    for (size_t i = 0; i < static_cast<size_t>(kNumStrips); ++i) {
        const bool activeOrArmed = state.stripArmed[i] || state.stripMonitoring[i];
        const RgbColor color = activeOrArmed
            ? kStripKeyLabColors[i]
            : kStripKeyLabFadedColors[i];
        trySendLed(kLedSlotSelectBase + i,
                   static_cast<uint8_t>(kLedSelectBase + i),
                   color);
    }

    // Select 9 / Master / Multi LED (0x2A) + monochrome 0x10 SysEx + MCU Note 0x4A on DAW out
    const RgbColor masterColor = state.multiLayerMode
        ? RgbColor{0x0A, 0x1F, 0x1F}
        : RgbColor{0x02, 0x05, 0x05};
    const bool masterWasValid = ledCacheValid_[kLedSlotSelectMaster];
    const bool masterChanged = !masterWasValid || !(ledCache_[kLedSlotSelectMaster] == masterColor);
    if (masterChanged && sentThisTick < kMaxLedSysExPerTick) {
        OutboundFeedbackMessage monoMsg;
        monoMsg.target = OutboundFeedbackMessage::TargetPort::Both;
        monoMsg.bytes = {
            0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x10,
            kLedSelectMaster,
            static_cast<uint8_t>(state.multiLayerMode ? 0x7F : 0x00),
            0xF7
        };
        out.push_back(std::move(monoMsg));

        OutboundFeedbackMessage mcuReadMsg;
        mcuReadMsg.target = OutboundFeedbackMessage::TargetPort::DawOut;
        mcuReadMsg.bytes = {
            0x90,
            static_cast<uint8_t>(kDawCommandRead),
            static_cast<uint8_t>(state.multiLayerMode ? 0x7F : 0x00)
        };
        out.push_back(std::move(mcuReadMsg));
    }
    trySendLed(kLedSlotSelectMaster, kLedSelectMaster, masterColor);

    // Pad 1..16 LEDs (0x70..0x7F)
    for (size_t p = 0; p < static_cast<size_t>(kNumLooperPads); ++p) {
        const PadState padState = state.padStates[p];
        RgbColor padColor = getPadLedColor(padState, pulseHigh);
        if (padState == PadState::Empty) {
            padColor = RgbColor{0x07, 0x07, 0x07};
        }
        trySendLed(kLedSlotPadBase + p,
                   static_cast<uint8_t>(kLedPadBase + p),
                   padColor);
    }

    // Transport LEDs (0x6C..0x6F)
    const RgbColor stopColor = (!state.isPlaying && !state.isRecording)
        ? RgbColor{0x1F, 0x1F, 0x1F}
        : RgbColor{0x07, 0x07, 0x07};
    const RgbColor playColor = state.isPlaying
        ? RgbColor{0x00, 0x1F, 0x04}
        : RgbColor{0x00, 0x08, 0x02};
    const RgbColor recordColor = state.isRecording
        ? (pulseHigh ? RgbColor{0x1F, 0x00, 0x00} : RgbColor{0x09, 0x00, 0x00})
        : RgbColor{0x08, 0x00, 0x00};
    const RgbColor loopColor = state.loopEnabled
        ? RgbColor{0x00, 0x18, 0x1F}
        : RgbColor{0x04, 0x07, 0x08};

    trySendLed(kLedSlotTransportStop, kLedTransportStop, stopColor);
    trySendLed(kLedSlotTransportPlay, kLedTransportPlay, playColor);
    trySendLed(kLedSlotTransportRecord, kLedTransportRecord, recordColor);
    trySendLed(kLedSlotTransportLoop, kLedTransportLoop, loopColor);

    return out;
}

// ============================================================================
// KeyLabMiniLabProfile
// ============================================================================

KeyLabMiniLabProfile::KeyLabMiniLabProfile() {
    reset();
}

bool KeyLabMiniLabProfile::matchesMidiPort(const std::string& portName) const {
    return isMiniLabBasePortName(portName) && !hasDawToken(portName);
}

bool KeyLabMiniLabProfile::matchesDawPort(const std::string& portName) const {
    return isMiniLabBasePortName(portName) && hasDawToken(portName);
}

void KeyLabMiniLabProfile::reset() {
    relativeStripGain_.fill(0.8f);
    lastProgram_ = -1;
    lastStopPressMs_ = 0;
}

DecodedMidiResult KeyLabMiniLabProfile::decodeMidiMessage(const uint8_t* bytes,
                                                         int numBytes,
                                                         bool isDawPort,
                                                         const ControllerDecodeState& state) {
    if (bytes == nullptr || numBytes <= 0) {
        return {};
    }
    if (bytes[0] == 0xF0) {
        DecodedMidiResult res;
        res.handled = true;
        return res;
    }
    if (isDawPort) {
        return decodeDawPortMessage(bytes, numBytes, state);
    }
    return decodeMidiPortMessage(bytes, numBytes, state);
}

DecodedMidiResult KeyLabMiniLabProfile::decodeMidiPortMessage(const uint8_t* bytes,
                                                             int numBytes,
                                                             const ControllerDecodeState& /*state*/) noexcept {
    DecodedMidiResult res;
    const uint8_t status = bytes[0];
    const uint8_t statusType = status & 0xF0;
    const int channel = static_cast<int>(status & 0x0F) + 1;

    // 16 Pads on Ch 10 (36..43 Bank A -> pads 0..7; 44..51 Bank B -> pads 8..15)
    if (statusType == 0x90 && numBytes >= 3 && channel == kMidiPortChannelPads) {
        const int note = static_cast<int>(bytes[1] & 0x7F);
        const int vel = static_cast<int>(bytes[2] & 0x7F);
        if (vel > 0 && note >= kPadBaseNote && note <= kPadMaxNote) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::TriggerLooperPad;
            cmd.targetIndex = note - kPadBaseNote;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
    }

    // Program Change -> Rig navigation
    if (statusType == 0xC0 && numBytes >= 2) {
        const int program = static_cast<int>(bytes[1] & 0x7F);
        if (lastProgram_ >= 0 && program != lastProgram_) {
            res.hostAction = (program > lastProgram_)
                ? HostActionType::RigNext
                : HostActionType::RigPrev;
        }
        lastProgram_ = program;
        res.handled = true;
        return res;
    }

    // Encoders & Rig/Bank Navigation CCs
    if (statusType == 0xB0 && numBytes >= 3) {
        const int cc = static_cast<int>(bytes[1] & 0x7F);
        const int val = static_cast<int>(bytes[2] & 0x7F);

        // Absolute strip gain encoders (CC 20..27)
        if (cc >= 20 && cc <= 27) {
            const int stripIdx = cc - 20;
            const float norm = normalizedFromCc7Bit(val);
            relativeStripGain_[static_cast<size_t>(stripIdx)] = norm;
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = stripIdx;
            cmd.floatValue = norm;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }

        // MiniLab MkII default encoder CCs (74, 71, 76, 77, 93, 73, 75, 114 -> strips 0..7)
        for (int i = 0; i < kNumStrips; ++i) {
            if (cc == kMiniLabDefaultEncoderCcs[static_cast<size_t>(i)]) {
                const float norm = normalizedFromCc7Bit(val);
                relativeStripGain_[static_cast<size_t>(i)] = norm;
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetStripGain;
                cmd.targetIndex = i;
                cmd.floatValue = norm;
                res.addRtCommand(cmd);
                res.handled = true;
                return res;
            }
        }

        // Master encoder (CC 28 or CC 85)
        if (cc == 28 || cc == kMasterFaderCc) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalizedFromCc7Bit(val);
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }

        // Relative sign-bit strip encoders (CC 102..109)
        if (cc >= 102 && cc <= 109) {
            const int stripIdx = cc - 102;
            const int delta = decodeRelativeSignBit(val);
            float gain = relativeStripGain_[static_cast<size_t>(stripIdx)];
            if (delta != 0) {
                gain = std::clamp(gain + static_cast<float>(delta) / 64.0f, 0.0f, 1.0f);
                relativeStripGain_[static_cast<size_t>(stripIdx)] = gain;
            }
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = stripIdx;
            cmd.floatValue = gain;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }

        // Rig / Bank navigation CCs
        if (cc == kDawJogWheelCc) {
            const int delta = decodeRelativeSignBit(val);
            if (delta != 0) {
                res.hostAction = HostActionType::RigSelectDelta;
                res.hostDelta = delta;
            }
            res.handled = true;
            return res;
        }
        if (cc == 113 || cc == 115) {
            if (val >= 64) {
                res.hostAction = HostActionType::RigConfirm;
            }
            res.handled = true;
            return res;
        }
        if (cc == 116) {
            if (val >= 64) {
                res.hostAction = HostActionType::RigPrev;
            }
            res.handled = true;
            return res;
        }
        if (cc == 117) {
            if (val >= 64) {
                res.hostAction = HostActionType::RigNext;
            }
            res.handled = true;
            return res;
        }
    }

    // Playable keys, PitchBend, Mod CC 1, Sustain CC 64, ChannelPressure, Aftertouch, unhandled CCs
    if (isChannelMidiPassThroughStatus(statusType) && numBytes >= 1 && numBytes <= 3) {
        res.rtMidi.status = bytes[0];
        res.rtMidi.data1 = (numBytes >= 2) ? bytes[1] : 0;
        res.rtMidi.data2 = (numBytes >= 3) ? bytes[2] : 0;
        res.rtMidi.sourcePort = 0;
        res.rtMidi.sampleOffset = 0;
        res.rtMidi.targetStrip = -1;
        res.hasRtMidi = true;
        res.handled = true;
    }

    return res;
}

DecodedMidiResult KeyLabMiniLabProfile::decodeDawPortMessage(const uint8_t* bytes,
                                                            int numBytes,
                                                            const ControllerDecodeState& state) noexcept {
    DecodedMidiResult res;
    const uint8_t status = bytes[0];
    const uint8_t statusType = status & 0xF0;
    const int channel = static_cast<int>(status & 0x0F) + 1;

    // MCU 14-bit pitch wheel faders
    if (statusType == 0xE0 && numBytes >= 3) {
        const int pitch14 = static_cast<int>(bytes[1] & 0x7F) |
                            (static_cast<int>(bytes[2] & 0x7F) << 7);
        const float norm = normalizedFromPitchBend(pitch14);
        if (channel >= 1 && channel <= kNumStrips) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = channel - 1;
            cmd.floatValue = norm;
            res.addRtCommand(cmd);
        } else if (channel == 9) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = norm;
            res.addRtCommand(cmd);
        }
        res.handled = true;
        return res;
    }

    if (statusType == 0xB0 && numBytes >= 3) {
        const int cc = static_cast<int>(bytes[1] & 0x7F);
        const int val = static_cast<int>(bytes[2] & 0x7F);

        if (cc >= 20 && cc <= 27) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = cc - 20;
            cmd.floatValue = normalizedFromCc7Bit(val);
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (cc == 28 || cc == kMasterFaderCc) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalizedFromCc7Bit(val);
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (cc >= 102 && cc <= 109) {
            const int stripIdx = cc - 102;
            const int delta = decodeRelativeSignBit(val);
            float gain = relativeStripGain_[static_cast<size_t>(stripIdx)];
            if (delta != 0) {
                gain = std::clamp(gain + static_cast<float>(delta) / 64.0f, 0.0f, 1.0f);
                relativeStripGain_[static_cast<size_t>(stripIdx)] = gain;
            }
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripGain;
            cmd.targetIndex = stripIdx;
            cmd.floatValue = gain;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (cc == kDawJogWheelCc) {
            const int delta = decodeRelativeSignBit(val);
            if (delta != 0) {
                res.hostAction = HostActionType::RigSelectDelta;
                res.hostDelta = delta;
            }
            res.handled = true;
            return res;
        }
        if (cc == 113 || cc == 115) {
            if (val >= 64) {
                res.hostAction = HostActionType::RigConfirm;
            }
            res.handled = true;
            return res;
        }
        if (cc == 116) {
            if (val >= 64) {
                res.hostAction = HostActionType::RigPrev;
            }
            res.handled = true;
            return res;
        }
        if (cc == 117) {
            if (val >= 64) {
                res.hostAction = HostActionType::RigNext;
            }
            res.handled = true;
            return res;
        }
        res.handled = true;
        return res;
    }

    if ((statusType == 0x80 || statusType == 0x90) && numBytes >= 3) {
        const int note = static_cast<int>(bytes[1] & 0x7F);
        const int vel = static_cast<int>(bytes[2] & 0x7F);
        if (statusType == 0x80 || vel == 0) {
            res.handled = true;
            return res;
        }

        if (note >= kDawSelectBaseA && note <= kDawSelectMaxA) {
            const int stripIdx = note - kDawSelectBaseA;
            ControlCommand armCmd;
            armCmd.type = ControlCommandType::SetStripArmed;
            armCmd.targetIndex = stripIdx;
            armCmd.boolValue = state.multiLayerMode
                ? !state.stripArmed[static_cast<size_t>(stripIdx)]
                : true;
            res.addRtCommand(armCmd);

            if (stripIdx >= kNumInstrumentStrips) {
                ControlCommand monCmd;
                monCmd.type = ControlCommandType::SetStripMonitoring;
                monCmd.targetIndex = stripIdx;
                monCmd.boolValue = !state.stripMonitoring[static_cast<size_t>(stripIdx)];
                res.addRtCommand(monCmd);
            }

            ControlCommand selCmd;
            selCmd.type = ControlCommandType::SelectActiveStrip;
            selCmd.targetIndex = stripIdx;
            res.addRtCommand(selCmd);
            res.handled = true;
            return res;
        }
        if (note >= kDawMuteBase && note <= kDawMuteMax) {
            const int stripIdx = note - kDawMuteBase;
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripMute;
            cmd.targetIndex = stripIdx;
            cmd.boolValue = !state.stripMuted[static_cast<size_t>(stripIdx)];
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note >= kDawSoloBase && note <= kDawSoloMax) {
            const int stripIdx = note - kDawSoloBase;
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripSolo;
            cmd.targetIndex = stripIdx;
            cmd.boolValue = !state.stripSoloed[static_cast<size_t>(stripIdx)];
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note >= kDawRecBase && note <= kDawRecMax) {
            const int stripIdx = note - kDawRecBase;
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetStripArmed;
            cmd.targetIndex = stripIdx;
            cmd.boolValue = !state.stripArmed[static_cast<size_t>(stripIdx)];
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportStop) {
            const int64_t nowMs = state.nowMs;
            if (lastStopPressMs_ > 0 && nowMs >= lastStopPressMs_ &&
                (nowMs - lastStopPressMs_) <= kDoubleStopPanicWindowMs) {
                lastStopPressMs_ = 0;
                ControlCommand cmd;
                cmd.type = ControlCommandType::TriggerPanic;
                res.addRtCommand(cmd);
                res.hostAction = HostActionType::Panic;
            } else {
                lastStopPressMs_ = nowMs;
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetTransportStop;
                res.addRtCommand(cmd);
            }
            res.handled = true;
            return res;
        }
        if (note == kDawTransportPlay) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetTransportPlay;
            cmd.boolValue = !state.isPlaying;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportRecord) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetTransportRecord;
            cmd.boolValue = !state.isRecording;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportLoop) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetLoopEnabled;
            cmd.boolValue = !state.loopEnabled;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawTransportMetronome) {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMetronomeEnabled;
            cmd.boolValue = !state.metronomeEnabled;
            res.addRtCommand(cmd);
            res.handled = true;
            return res;
        }
        if (note == kDawNavArrowLeft) {
            res.hostAction = HostActionType::RigPrev;
            res.handled = true;
            return res;
        }
        if (note == kDawNavArrowRight) {
            res.hostAction = HostActionType::RigNext;
            res.handled = true;
            return res;
        }
        if (note == kDawJogClickA || note == kDawJogClickB || note == kDawJogClickC) {
            res.hostAction = HostActionType::RigConfirm;
            res.handled = true;
            return res;
        }
    }

    return res;
}

std::vector<OutboundFeedbackMessage> KeyLabMiniLabProfile::buildFeedbackMessages(
    const ControllerFeedbackState& /*state*/) {
    return {};
}

// ============================================================================
// GenericMidiProfile
// ============================================================================

GenericMidiProfile::GenericMidiProfile(const MidiLearnMap* learnMap)
    : learnMap_(learnMap) {
}

bool GenericMidiProfile::matchesMidiPort(const std::string& portName) const {
    return !portName.empty() && !hasDawToken(portName);
}

bool GenericMidiProfile::matchesDawPort(const std::string& /*portName*/) const {
    return false;
}

DecodedMidiResult GenericMidiProfile::decodeMidiMessage(const uint8_t* bytes,
                                                       int numBytes,
                                                       bool /*isDawPort*/,
                                                       const ControllerDecodeState& state) {
    if (bytes == nullptr || numBytes <= 0) {
        return {};
    }

    const MidiLearnMap* activeMap = (state.learnMap != nullptr) ? state.learnMap : learnMap_;
    if (activeMap != nullptr) {
        DecodedMidiResult learned = activeMap->dispatchRt(bytes, numBytes, state);
        if (learned.handled) {
            return learned;
        }
    }

    DecodedMidiResult res;
    const uint8_t statusType = bytes[0] & 0xF0;
    if (isChannelMidiPassThroughStatus(statusType) && numBytes >= 1 && numBytes <= 3) {
        res.rtMidi.status = bytes[0];
        res.rtMidi.data1 = (numBytes >= 2) ? bytes[1] : 0;
        res.rtMidi.data2 = (numBytes >= 3) ? bytes[2] : 0;
        res.rtMidi.sourcePort = 0;
        res.rtMidi.sampleOffset = 0;
        res.rtMidi.targetStrip = -1;
        res.hasRtMidi = true;
        res.handled = true;
    }
    return res;
}

std::vector<OutboundFeedbackMessage> GenericMidiProfile::buildFeedbackMessages(
    const ControllerFeedbackState& /*state*/) {
    return {};
}

// ============================================================================
// Profile Registry & Auto-Detection
// ============================================================================

std::unique_ptr<MidiControllerProfile> createProfileById(const std::string& id,
                                                         const MidiLearnMap* learnMap) {
    if (id == "keylab_88_mk2") {
        return std::make_unique<KeyLab88Mk2Profile>();
    }
    if (id == "keylab_minilab") {
        return std::make_unique<KeyLabMiniLabProfile>();
    }
    return std::make_unique<GenericMidiProfile>(learnMap);
}

std::string detectBestProfileId(const std::vector<std::string>& midiInputPortNames) {
    KeyLab88Mk2Profile keylab88;
    for (const auto& port : midiInputPortNames) {
        if (keylab88.matchesMidiPort(port) || keylab88.matchesDawPort(port)) {
            return keylab88.id();
        }
    }

    KeyLabMiniLabProfile miniLab;
    for (const auto& port : midiInputPortNames) {
        if (miniLab.matchesMidiPort(port) || miniLab.matchesDawPort(port)) {
            return miniLab.id();
        }
    }

    return "generic";
}

std::vector<ProfileInfo> getAvailableProfiles() {
    return {
        {"keylab_88_mk2", "Arturia KeyLab 88 MkII", true},
        {"keylab_minilab", "Arturia MiniLab / KeyLab Mini", false},
        {"generic", "Generic MIDI Controller", false}
    };
}

} // namespace sector::midi
