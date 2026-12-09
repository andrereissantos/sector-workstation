#include "MidiLearnMap.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace sector::midi {

namespace {

std::string normalizeToken(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch == '_' || ch == '-' || ch == ' ') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool isStripScopedAction(MidiLearnAction action) noexcept {
    switch (action) {
        case MidiLearnAction::StripGain:
        case MidiLearnAction::StripArm:
        case MidiLearnAction::StripMute:
        case MidiLearnAction::StripSolo:
        case MidiLearnAction::StripSelect:
        case MidiLearnAction::StripMonitor:
        case MidiLearnAction::StripPan:
            return true;
        case MidiLearnAction::None:
        case MidiLearnAction::MasterGain:
        case MidiLearnAction::MultiLayer:
        case MidiLearnAction::TransportPlay:
        case MidiLearnAction::TransportStop:
        case MidiLearnAction::TransportRecord:
        case MidiLearnAction::TransportLoop:
        case MidiLearnAction::TransportMetronome:
        case MidiLearnAction::LooperPadTrigger:
        case MidiLearnAction::LooperPadClear:
        case MidiLearnAction::RigPrev:
        case MidiLearnAction::RigNext:
        case MidiLearnAction::RigConfirm:
        case MidiLearnAction::Panic:
            return false;
    }
    return false;
}

bool isPadScopedAction(MidiLearnAction action) noexcept {
    return action == MidiLearnAction::LooperPadTrigger ||
           action == MidiLearnAction::LooperPadClear;
}

int clampTargetIndexForAction(MidiLearnAction action, int rawIndex) noexcept {
    if (isStripScopedAction(action)) {
        return std::clamp(rawIndex, 0, kNumStrips - 1);
    }
    if (isPadScopedAction(action)) {
        return std::clamp(rawIndex, 0, kNumLooperPads - 1);
    }
    return 0;
}

std::string getStringOr(const juce::NamedValueSet& props,
                        const juce::Identifier& key,
                        const std::string& fallback) {
    if (const auto* value = props.getVarPointer(key); value != nullptr && value->isString()) {
        return value->toString().toStdString();
    }
    return fallback;
}

int getIntOr(const juce::NamedValueSet& props,
             const juce::Identifier& key,
             int fallback) {
    if (const auto* value = props.getVarPointer(key);
        value != nullptr && (value->isInt() || value->isInt64() || value->isDouble())) {
        return static_cast<int>(*value);
    }
    return fallback;
}

} // namespace

std::string actionToString(MidiLearnAction action) {
    switch (action) {
        case MidiLearnAction::None:               return "none";
        case MidiLearnAction::StripGain:          return "strip_gain";
        case MidiLearnAction::MasterGain:         return "master_gain";
        case MidiLearnAction::StripArm:           return "strip_arm";
        case MidiLearnAction::StripMute:          return "strip_mute";
        case MidiLearnAction::StripSolo:          return "strip_solo";
        case MidiLearnAction::StripSelect:        return "strip_select";
        case MidiLearnAction::StripMonitor:       return "strip_monitor";
        case MidiLearnAction::StripPan:           return "strip_pan";
        case MidiLearnAction::MultiLayer:         return "multi_layer";
        case MidiLearnAction::TransportPlay:      return "transport_play";
        case MidiLearnAction::TransportStop:      return "transport_stop";
        case MidiLearnAction::TransportRecord:    return "transport_record";
        case MidiLearnAction::TransportLoop:      return "transport_loop";
        case MidiLearnAction::TransportMetronome: return "transport_metronome";
        case MidiLearnAction::LooperPadTrigger:   return "looper_pad_trigger";
        case MidiLearnAction::LooperPadClear:     return "looper_pad_clear";
        case MidiLearnAction::RigPrev:            return "rig_prev";
        case MidiLearnAction::RigNext:            return "rig_next";
        case MidiLearnAction::RigConfirm:         return "rig_confirm";
        case MidiLearnAction::Panic:              return "panic";
    }
    return "none";
}

MidiLearnAction actionFromString(const std::string& text) {
    const std::string token = normalizeToken(text);
    if (token == "stripgain") return MidiLearnAction::StripGain;
    if (token == "mastergain") return MidiLearnAction::MasterGain;
    if (token == "striparm") return MidiLearnAction::StripArm;
    if (token == "stripmute") return MidiLearnAction::StripMute;
    if (token == "stripsolo") return MidiLearnAction::StripSolo;
    if (token == "stripselect" || token == "selectstrip") return MidiLearnAction::StripSelect;
    if (token == "stripmonitor") return MidiLearnAction::StripMonitor;
    if (token == "strippan") return MidiLearnAction::StripPan;
    if (token == "multilayer") return MidiLearnAction::MultiLayer;
    if (token == "transportplay") return MidiLearnAction::TransportPlay;
    if (token == "transportstop") return MidiLearnAction::TransportStop;
    if (token == "transportrecord") return MidiLearnAction::TransportRecord;
    if (token == "transportloop" || token == "loopenabled") return MidiLearnAction::TransportLoop;
    if (token == "transportmetronome" || token == "metronome") return MidiLearnAction::TransportMetronome;
    if (token == "looperpadtrigger" || token == "triggerpad") return MidiLearnAction::LooperPadTrigger;
    if (token == "looperpadclear" || token == "clearpad") return MidiLearnAction::LooperPadClear;
    if (token == "rigprev") return MidiLearnAction::RigPrev;
    if (token == "rignext") return MidiLearnAction::RigNext;
    if (token == "rigconfirm") return MidiLearnAction::RigConfirm;
    if (token == "panic") return MidiLearnAction::Panic;
    return MidiLearnAction::None;
}

std::string msgTypeToString(MidiLearnMsgType type) {
    switch (type) {
        case MidiLearnMsgType::CC:        return "cc";
        case MidiLearnMsgType::Note:      return "note";
        case MidiLearnMsgType::PitchBend: return "pitchbend";
    }
    return "cc";
}

std::optional<MidiLearnMsgType> msgTypeFromString(const std::string& text) {
    const std::string token = normalizeToken(text);
    if (token == "cc" || token == "controlchange") return MidiLearnMsgType::CC;
    if (token == "note" || token == "noteon") return MidiLearnMsgType::Note;
    if (token == "pitchbend" || token == "pitchwheel" || token == "pb") return MidiLearnMsgType::PitchBend;
    return std::nullopt;
}

std::string modeToString(MidiLearnMode mode) {
    switch (mode) {
        case MidiLearnMode::Momentary:  return "momentary";
        case MidiLearnMode::Toggle:     return "toggle";
        case MidiLearnMode::Continuous: return "continuous";
    }
    return "continuous";
}

std::optional<MidiLearnMode> modeFromString(const std::string& text) {
    const std::string token = normalizeToken(text);
    if (token == "momentary") return MidiLearnMode::Momentary;
    if (token == "toggle") return MidiLearnMode::Toggle;
    if (token == "continuous") return MidiLearnMode::Continuous;
    return std::nullopt;
}

std::string formatBindingLabel(int channel, MidiLearnMsgType type, int data1) {
    const std::string chPrefix = (channel >= 1 && channel <= 16)
        ? ("Ch " + std::to_string(channel) + " ")
        : "Any Ch ";
    switch (type) {
        case MidiLearnMsgType::CC:
            return chPrefix + "CC " + std::to_string(std::clamp(data1, 0, 127));
        case MidiLearnMsgType::Note:
            return chPrefix + "Note " + noteNumberToName(std::clamp(data1, 0, 127));
        case MidiLearnMsgType::PitchBend:
            return chPrefix + "PitchBend";
    }
    return chPrefix;
}

MidiLearnMap::MidiLearnMap() {
    for (auto& flag : toggleStates_) {
        flag.store(false, std::memory_order_relaxed);
    }
}

void MidiLearnMap::startLearn(const std::string& action,
                              int targetIndex,
                              const std::string& mode,
                              const std::string& label) {
    const MidiLearnAction parsedAction = actionFromString(action);
    const auto parsedMode = modeFromString(mode).value_or(MidiLearnMode::Momentary);
    startLearn(parsedAction, targetIndex, parsedMode, label);
}

void MidiLearnMap::startLearn(MidiLearnAction action,
                              int targetIndex,
                              MidiLearnMode mode,
                              const std::string& label) {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    if (action == MidiLearnAction::None) {
        pendingTarget_ = {};
        learningActive_.store(false, std::memory_order_release);
        return;
    }

    pendingTarget_.action = action;
    pendingTarget_.actionString = actionToString(action);
    pendingTarget_.targetIndex = clampTargetIndexForAction(action, targetIndex);
    pendingTarget_.mode = mode;
    pendingTarget_.label = label;
    learningActive_.store(true, std::memory_order_release);
}

void MidiLearnMap::cancelLearn() {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    learningActive_.store(false, std::memory_order_release);
    pendingTarget_ = {};
}

bool MidiLearnMap::isLearning() const noexcept {
    return learningActive_.load(std::memory_order_acquire);
}

MidiLearnBinding MidiLearnMap::getPendingLearnInfo() const {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    MidiLearnBinding info;
    info.action = pendingTarget_.actionString;
    info.targetIndex = pendingTarget_.targetIndex;
    info.mode = modeToString(pendingTarget_.mode);
    info.label = pendingTarget_.label;
    return info;
}

bool MidiLearnMap::parseCapturableMidi(const uint8_t* bytes,
                                       int numBytes,
                                       CapturedMidiEvent& outEvent) noexcept {
    if (bytes == nullptr || numBytes < 3) {
        return false;
    }
    const uint8_t status = bytes[0];
    if (status >= 0xF0) {
        return false; // Ignore SysEx and system realtime messages
    }
    const uint8_t statusType = status & 0xF0;
    const uint8_t channel = static_cast<uint8_t>((status & 0x0F) + 1);
    const uint8_t data1 = static_cast<uint8_t>(bytes[1] & 0x7F);
    const uint8_t data2 = static_cast<uint8_t>(bytes[2] & 0x7F);

    if (statusType == 0xB0) {
        outEvent.channel = channel;
        outEvent.msgType = MidiLearnMsgType::CC;
        outEvent.data1 = data1;
        return true;
    }
    if (statusType == 0x90 && data2 > 0) {
        outEvent.channel = channel;
        outEvent.msgType = MidiLearnMsgType::Note;
        outEvent.data1 = data1;
        return true;
    }
    if (statusType == 0xE0) {
        outEvent.channel = channel;
        outEvent.msgType = MidiLearnMsgType::PitchBend;
        outEvent.data1 = 0;
        return true;
    }
    return false;
}

bool MidiLearnMap::tryCaptureRt(const uint8_t* bytes,
                                int numBytes,
                                CapturedMidiEvent& outEvent) noexcept {
    if (!learningActive_.load(std::memory_order_acquire)) {
        return false;
    }
    CapturedMidiEvent candidate{};
    if (!parseCapturableMidi(bytes, numBytes, candidate)) {
        return false;
    }
    bool expected = true;
    if (!learningActive_.compare_exchange_strong(expected, false, std::memory_order_acq_rel)) {
        return false;
    }
    outEvent = candidate;
    return true;
}

std::optional<MidiLearnBinding> MidiLearnMap::commitCapturedEvent(const CapturedMidiEvent& ev) {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    if (pendingTarget_.action == MidiLearnAction::None) {
        learningActive_.store(false, std::memory_order_release);
        return std::nullopt;
    }

    MidiLearnBinding created;
    created.action = pendingTarget_.actionString;
    created.targetIndex = pendingTarget_.targetIndex;
    created.channel = std::clamp(static_cast<int>(ev.channel), 1, 16);
    created.msgType = msgTypeToString(ev.msgType);
    created.data1 = (ev.msgType == MidiLearnMsgType::PitchBend)
        ? 0
        : std::clamp(static_cast<int>(ev.data1), 0, 127);
    created.mode = modeToString(pendingTarget_.mode);
    created.label = pendingTarget_.label.empty()
        ? formatBindingLabel(created.channel, ev.msgType, created.data1)
        : pendingTarget_.label;

    pendingTarget_ = {};
    learningActive_.store(false, std::memory_order_release);

    return addOrReplaceLocked(std::move(created));
}

std::optional<MidiLearnBinding> MidiLearnMap::tryCapture(const uint8_t* bytes, int numBytes) {
    CapturedMidiEvent ev{};
    if (!tryCaptureRt(bytes, numBytes, ev)) {
        return std::nullopt;
    }
    return commitCapturedEvent(ev);
}

MidiLearnBinding MidiLearnMap::addOrReplaceMapping(MidiLearnBinding binding) {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    return addOrReplaceLocked(std::move(binding));
}

MidiLearnBinding MidiLearnMap::addOrReplaceLocked(MidiLearnBinding binding) {
    const MidiLearnAction parsedAction = actionFromString(binding.action);
    if (parsedAction == MidiLearnAction::None) {
        return {};
    }

    const MidiLearnMsgType parsedType = msgTypeFromString(binding.msgType).value_or(MidiLearnMsgType::CC);
    const MidiLearnMode parsedMode = modeFromString(binding.mode).value_or(MidiLearnMode::Continuous);

    binding.action = actionToString(parsedAction);
    binding.targetIndex = clampTargetIndexForAction(parsedAction, binding.targetIndex);
    binding.channel = std::clamp(binding.channel, 0, 16);
    binding.msgType = msgTypeToString(parsedType);
    binding.data1 = (parsedType == MidiLearnMsgType::PitchBend)
        ? 0
        : std::clamp(binding.data1, 0, 127);
    binding.mode = modeToString(parsedMode);

    if (binding.id.empty()) {
        binding.id = "learn_" + binding.msgType + "_ch" + std::to_string(binding.channel)
            + "_" + std::to_string(binding.data1);
    }
    if (binding.label.empty()) {
        binding.label = formatBindingLabel(binding.channel, parsedType, binding.data1);
    }

    bindings_.erase(
        std::remove_if(bindings_.begin(), bindings_.end(), [&](const MidiLearnBinding& existing) {
            const bool sameId = (!binding.id.empty() && existing.id == binding.id);
            const bool sameMidiInput =
                (existing.channel == binding.channel &&
                 existing.msgType == binding.msgType &&
                 existing.data1 == binding.data1);
            const bool sameTargetAction =
                (existing.action == binding.action &&
                 existing.targetIndex == binding.targetIndex);
            return sameId || sameMidiInput || sameTargetAction;
        }),
        bindings_.end());

    if (bindings_.size() >= kMaxMappings) {
        bindings_.erase(bindings_.begin());
    }

    bindings_.push_back(binding);
    rebuildRtSnapshotLocked();
    return binding;
}

bool MidiLearnMap::removeMapping(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    const auto oldSize = bindings_.size();
    bindings_.erase(
        std::remove_if(bindings_.begin(), bindings_.end(), [&](const MidiLearnBinding& b) {
            return b.id == id;
        }),
        bindings_.end());
    if (bindings_.size() == oldSize) {
        return false;
    }
    rebuildRtSnapshotLocked();
    return true;
}

void MidiLearnMap::clearAll() {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    bindings_.clear();
    rebuildRtSnapshotLocked();
}

std::vector<MidiLearnBinding> MidiLearnMap::getMappings() const {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    return bindings_;
}

void MidiLearnMap::rebuildRtSnapshotLocked() {
    rtSeq_.fetch_add(1, std::memory_order_release);

    size_t outCount = 0;
    for (const auto& b : bindings_) {
        if (outCount >= kMaxMappings) {
            break;
        }
        const MidiLearnAction action = actionFromString(b.action);
        if (action == MidiLearnAction::None) {
            continue;
        }
        RtLearnEntry entry{};
        entry.channel = static_cast<uint8_t>(std::clamp(b.channel, 0, 16));
        entry.msgType = msgTypeFromString(b.msgType).value_or(MidiLearnMsgType::CC);
        entry.data1 = (entry.msgType == MidiLearnMsgType::PitchBend)
            ? 0
            : static_cast<uint8_t>(std::clamp(b.data1, 0, 127));
        entry.mode = modeFromString(b.mode).value_or(MidiLearnMode::Continuous);
        entry.action = action;
        entry.targetIndex = static_cast<int16_t>(clampTargetIndexForAction(action, b.targetIndex));
        rtSnapshot_.entries[outCount] = entry;
        toggleStates_[outCount].store(false, std::memory_order_relaxed);
        ++outCount;
    }
    rtSnapshot_.count = outCount;

    rtSeq_.fetch_add(1, std::memory_order_release);
}

DecodedMidiResult MidiLearnMap::dispatchRt(const uint8_t* bytes,
                                           int numBytes,
                                           const EngineTelemetry& telemetry) const noexcept {
    const ControllerDecodeState state = ControllerDecodeState::fromTelemetry(telemetry, 0, this);
    return dispatchRt(bytes, numBytes, state);
}

DecodedMidiResult MidiLearnMap::dispatchRt(const uint8_t* bytes,
                                           int numBytes,
                                           const ControllerDecodeState& state) const noexcept {
    DecodedMidiResult res;
    if (bytes == nullptr || numBytes < 3) {
        return res;
    }

    const uint8_t status = bytes[0];
    if (status >= 0xF0) {
        return res;
    }

    const uint8_t statusType = status & 0xF0;
    const uint8_t channel = static_cast<uint8_t>((status & 0x0F) + 1);
    const uint8_t rawData1 = static_cast<uint8_t>(bytes[1] & 0x7F);
    const uint8_t rawData2 = static_cast<uint8_t>(bytes[2] & 0x7F);

    MidiLearnMsgType msgType = MidiLearnMsgType::CC;
    uint8_t lookupData1 = rawData1;
    bool isPress = false;
    bool isRelease = false;
    float normalized = 0.0f;

    if (statusType == 0xB0) {
        msgType = MidiLearnMsgType::CC;
        isPress = (rawData2 >= 64);
        isRelease = (rawData2 < 64);
        normalized = normalizedFromCc7Bit(rawData2);
    } else if (statusType == 0x90) {
        msgType = MidiLearnMsgType::Note;
        isPress = (rawData2 > 0);
        isRelease = (rawData2 == 0);
        normalized = normalizedFromCc7Bit(rawData2);
    } else if (statusType == 0x80) {
        msgType = MidiLearnMsgType::Note;
        isPress = false;
        isRelease = true;
        normalized = 0.0f;
    } else if (statusType == 0xE0) {
        msgType = MidiLearnMsgType::PitchBend;
        lookupData1 = 0;
        const int pitch14 = static_cast<int>(rawData1) | (static_cast<int>(rawData2) << 7);
        isPress = (pitch14 >= 8192);
        isRelease = !isPress;
        normalized = normalizedFromPitchBend(pitch14);
    } else {
        return res;
    }

    RtLearnEntry matched{};
    size_t matchedIdx = 0;
    bool found = false;

    for (int attempt = 0; attempt < 4; ++attempt) {
        const uint64_t seq1 = rtSeq_.load(std::memory_order_acquire);
        if ((seq1 & 1u) != 0) {
            continue;
        }

        const size_t count = std::min(rtSnapshot_.count, kMaxMappings);
        RtLearnEntry candidate{};
        size_t candidateIdx = 0;
        bool candidateFound = false;

        for (size_t i = 0; i < count; ++i) {
            const RtLearnEntry& entry = rtSnapshot_.entries[i];
            if (entry.msgType != msgType) {
                continue;
            }
            if (entry.channel != 0 && entry.channel != channel) {
                continue;
            }
            if (msgType != MidiLearnMsgType::PitchBend && entry.data1 != lookupData1) {
                continue;
            }
            candidate = entry;
            candidateIdx = i;
            candidateFound = true;
            if (entry.channel == channel) {
                break; // Exact channel match wins immediately over omni
            }
        }

        const uint64_t seq2 = rtSeq_.load(std::memory_order_acquire);
        if (seq1 == seq2) {
            matched = candidate;
            matchedIdx = candidateIdx;
            found = candidateFound;
            break;
        }
    }

    if (!found || matched.action == MidiLearnAction::None) {
        return res;
    }

    res.handled = true;
    const int idx = static_cast<int>(matched.targetIndex);
    const size_t idxU = (idx >= 0) ? static_cast<size_t>(idx) : size_t{0};

    auto evalBoolAction = [&](bool currentTelemetryValue, ControlCommandType cmdType) {
        if (matched.mode == MidiLearnMode::Toggle) {
            if (!isPress) {
                return;
            }
            const bool nextVal = !currentTelemetryValue;
            toggleStates_[matchedIdx].store(nextVal, std::memory_order_relaxed);
            ControlCommand cmd;
            cmd.type = cmdType;
            cmd.targetIndex = idx;
            cmd.boolValue = nextVal;
            res.addRtCommand(cmd);
        } else if (matched.mode == MidiLearnMode::Momentary) {
            ControlCommand cmd;
            cmd.type = cmdType;
            cmd.targetIndex = idx;
            cmd.boolValue = isPress;
            res.addRtCommand(cmd);
        } else { // Continuous
            ControlCommand cmd;
            cmd.type = cmdType;
            cmd.targetIndex = idx;
            cmd.boolValue = (normalized >= 0.5f);
            res.addRtCommand(cmd);
        }
    };

    switch (matched.action) {
        case MidiLearnAction::StripGain: {
            if (idx >= 0 && idx < kNumStrips) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetStripGain;
                cmd.targetIndex = idx;
                cmd.floatValue = normalized;
                res.addRtCommand(cmd);
            }
            break;
        }
        case MidiLearnAction::MasterGain: {
            ControlCommand cmd;
            cmd.type = ControlCommandType::SetMasterGain;
            cmd.floatValue = normalized;
            res.addRtCommand(cmd);
            break;
        }
        case MidiLearnAction::StripPan: {
            if (idx >= 0 && idx < kNumStrips) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetStripPan;
                cmd.targetIndex = idx;
                cmd.floatValue = std::clamp(normalized * 2.0f - 1.0f, -1.0f, 1.0f);
                res.addRtCommand(cmd);
            }
            break;
        }
        case MidiLearnAction::StripArm:
            if (idx >= 0 && idx < kNumStrips) {
                evalBoolAction(state.stripArmed[idxU], ControlCommandType::SetStripArmed);
            }
            break;
        case MidiLearnAction::StripMute:
            if (idx >= 0 && idx < kNumStrips) {
                evalBoolAction(state.stripMuted[idxU], ControlCommandType::SetStripMute);
            }
            break;
        case MidiLearnAction::StripSolo:
            if (idx >= 0 && idx < kNumStrips) {
                evalBoolAction(state.stripSoloed[idxU], ControlCommandType::SetStripSolo);
            }
            break;
        case MidiLearnAction::StripMonitor:
            if (idx >= 0 && idx < kNumStrips) {
                evalBoolAction(state.stripMonitoring[idxU], ControlCommandType::SetStripMonitoring);
            }
            break;
        case MidiLearnAction::MultiLayer:
            evalBoolAction(state.multiLayerMode, ControlCommandType::SetMultiLayerMode);
            break;
        case MidiLearnAction::TransportPlay:
            evalBoolAction(state.isPlaying, ControlCommandType::SetTransportPlay);
            break;
        case MidiLearnAction::TransportRecord:
            evalBoolAction(state.isRecording, ControlCommandType::SetTransportRecord);
            break;
        case MidiLearnAction::TransportLoop:
            evalBoolAction(state.loopEnabled, ControlCommandType::SetLoopEnabled);
            break;
        case MidiLearnAction::TransportMetronome:
            evalBoolAction(state.metronomeEnabled, ControlCommandType::SetMetronomeEnabled);
            break;
        case MidiLearnAction::StripSelect:
            if (isPress && !isRelease && idx >= 0 && idx < kNumStrips) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SelectActiveStrip;
                cmd.targetIndex = idx;
                res.addRtCommand(cmd);
            }
            break;
        case MidiLearnAction::TransportStop:
            if (isPress && !isRelease) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::SetTransportStop;
                res.addRtCommand(cmd);
            }
            break;
        case MidiLearnAction::LooperPadTrigger:
            if (isPress && !isRelease && idx >= 0 && idx < kNumLooperPads) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::TriggerLooperPad;
                cmd.targetIndex = idx;
                res.addRtCommand(cmd);
            }
            break;
        case MidiLearnAction::LooperPadClear:
            if (isPress && !isRelease && idx >= 0 && idx < kNumLooperPads) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::ClearLooperPad;
                cmd.targetIndex = idx;
                res.addRtCommand(cmd);
            }
            break;
        case MidiLearnAction::RigPrev:
            if (isPress && !isRelease) {
                res.hostAction = HostActionType::RigPrev;
            }
            break;
        case MidiLearnAction::RigNext:
            if (isPress && !isRelease) {
                res.hostAction = HostActionType::RigNext;
            }
            break;
        case MidiLearnAction::RigConfirm:
            if (isPress && !isRelease) {
                res.hostAction = HostActionType::RigConfirm;
            }
            break;
        case MidiLearnAction::Panic:
            if (isPress && !isRelease) {
                ControlCommand cmd;
                cmd.type = ControlCommandType::TriggerPanic;
                res.addRtCommand(cmd);
                res.hostAction = HostActionType::Panic;
            }
            break;
        case MidiLearnAction::None:
            res.handled = false;
            break;
    }

    return res;
}

juce::var MidiLearnMap::toVar() const {
    std::lock_guard<std::mutex> lock(mutationMutex_);
    juce::Array<juce::var> arr;
    for (const auto& b : bindings_) {
        auto* obj = new juce::DynamicObject();
        obj->setProperty("id", juce::String(b.id));
        obj->setProperty("action", juce::String(b.action));
        obj->setProperty("targetIndex", b.targetIndex);
        obj->setProperty("channel", b.channel);
        obj->setProperty("msgType", juce::String(b.msgType));
        obj->setProperty("data1", b.data1);
        obj->setProperty("mode", juce::String(b.mode));
        obj->setProperty("label", juce::String(b.label));
        arr.add(juce::var(obj));
    }
    return juce::var(arr);
}

bool MidiLearnMap::fromVar(const juce::var& value) {
    if (!value.isArray()) {
        return false;
    }

    const auto* arr = value.getArray();
    if (arr == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutationMutex_);
    bindings_.clear();

    for (const auto& item : *arr) {
        const auto* obj = item.getDynamicObject();
        if (obj == nullptr) {
            continue;
        }
        const auto& props = obj->getProperties();
        const std::string rawAction = getStringOr(props, "action", "");
        const MidiLearnAction parsedAction = actionFromString(rawAction);
        if (parsedAction == MidiLearnAction::None) {
            continue;
        }

        const auto parsedMsgType = msgTypeFromString(getStringOr(props, "msgType", "cc"));
        const auto parsedMode = modeFromString(getStringOr(props, "mode", "continuous"));
        if (!parsedMsgType.has_value() || !parsedMode.has_value()) {
            continue;
        }

        MidiLearnBinding b;
        b.id = getStringOr(props, "id", "");
        b.action = actionToString(parsedAction);
        b.targetIndex = clampTargetIndexForAction(parsedAction, getIntOr(props, "targetIndex", 0));
        b.channel = std::clamp(getIntOr(props, "channel", 0), 0, 16);
        b.msgType = msgTypeToString(*parsedMsgType);
        b.data1 = (*parsedMsgType == MidiLearnMsgType::PitchBend)
            ? 0
            : std::clamp(getIntOr(props, "data1", 0), 0, 127);
        b.mode = modeToString(*parsedMode);
        b.label = getStringOr(props, "label", "");

        addOrReplaceLocked(std::move(b));
    }

    rebuildRtSnapshotLocked();
    return true;
}

juce::String MidiLearnMap::toJsonString() const {
    return juce::JSON::toString(toVar(), false);
}

bool MidiLearnMap::fromJsonString(const juce::String& jsonText) {
    juce::var parsed;
    const auto result = juce::JSON::parse(jsonText, parsed);
    if (result.failed()) {
        return false;
    }
    return fromVar(parsed);
}

} // namespace sector::midi
