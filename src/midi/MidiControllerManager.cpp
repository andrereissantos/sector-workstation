#include "MidiControllerManager.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sector::midi {

namespace {

constexpr uint32_t kReconnectCheckIntervalTicks = 45; // ~1.5 s at 30 Hz

} // namespace

MidiControllerManager::MidiControllerManager(EngineTelemetry& telemetry,
                                             StripNameProvider stripNameProvider)
    : telemetry_(telemetry),
      stripNameProvider_(std::move(stripNameProvider)),
      activeProfile_(createProfileById("generic", &learnMap_)) {
}

MidiControllerManager::~MidiControllerManager() {
    stop();
}

void MidiControllerManager::start() {
    stop();

    openMatchingPorts();

    callbacksEnabled_.store(true, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    for (auto& slot : inputSlots_) {
        if (slot.input != nullptr) {
            slot.input->start();
        }
    }

    startTimeMs_ = juce::Time::currentTimeMillis();
    timerTickCount_ = 0;
    postBootResyncDone_ = false;
    lastMultiLayerState_ = false;

    if (activeProfile_ != nullptr) {
        ControllerFeedbackState initialFb{};
        initialFb.elapsedSinceStartMs = 0;
        initialFb.timerTickCount = 0;
        sendFeedbackMessages(activeProfile_->buildFeedbackMessages(initialFb));
        if (activeProfile_->hasLcdDisplay()) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastLcdLine1_ = activeProfile_->getLastLcdLine1();
            lastLcdLine2_ = activeProfile_->getLastLcdLine2();
        }
    }

    startTimerHz(30);
}

void MidiControllerManager::stop() {
    running_.store(false, std::memory_order_release);
    stopTimer();
    cancelPendingUpdate();
    callbacksEnabled_.store(false, std::memory_order_release);
    closeAllPorts();
}

void MidiControllerManager::triggerPanic() {
    ControlCommand cmd;
    cmd.type = ControlCommandType::TriggerPanic;
    messageControlFifo_.push(cmd);

    sendPanicMidiToOutputs();
}

void MidiControllerManager::setProfilePreference(const std::string& profileIdOrAuto) {
    const std::string normalized = profileIdOrAuto.empty() ? "auto" : profileIdOrAuto;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (profilePreference_ == normalized) {
            return;
        }
        profilePreference_ = normalized;
    }

    if (running_.load(std::memory_order_acquire)) {
        start();
    } else {
        std::lock_guard<std::mutex> lock(stateMutex_);
        const std::string targetId = (profilePreference_ == "auto")
            ? std::string("generic")
            : profilePreference_;
        activeProfile_ = createProfileById(targetId, &learnMap_);
        activeProfile_->reset();
    }
}

std::string MidiControllerManager::getProfilePreference() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return profilePreference_;
}

std::string MidiControllerManager::getActiveProfileId() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return activeProfile_ ? activeProfile_->id() : "generic";
}

std::string MidiControllerManager::getActiveProfileDisplayName() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return activeProfile_ ? activeProfile_->displayName() : "Generic MIDI Controller";
}

std::string MidiControllerManager::resolveProfileIdForPorts(
    const std::vector<std::string>& inputPortNames) const {
    const std::string pref = getProfilePreference();
    if (pref == "auto" || pref.empty()) {
        return detectBestProfileId(inputPortNames);
    }
    return pref;
}

DeviceInventory MidiControllerManager::getDeviceInventory() const {
    DeviceInventory inv;
    const auto inputDevices = juce::MidiInput::getAvailableDevices();
    const auto outputDevices = juce::MidiOutput::getAvailableDevices();

    std::string activeId;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        inv.profilePreference = profilePreference_;
        if (activeProfile_ != nullptr) {
            inv.activeProfileId = activeProfile_->id();
            inv.activeProfileDisplayName = activeProfile_->displayName();
            activeId = inv.activeProfileId;
        }
        inv.connectedMidiPortName = connectedMidiPortName_;
        inv.connectedDawPortName = connectedDawPortName_;
        inv.lastLcdLine1 = lastLcdLine1_;
        inv.lastLcdLine2 = lastLcdLine2_;
    }

    inv.midiPortConnected = midiPortConnected_.load(std::memory_order_acquire);
    inv.dawPortConnected = dawPortConnected_.load(std::memory_order_acquire);
    inv.availableProfiles = getAvailableProfiles();

    for (const auto& d : inputDevices) {
        MidiPortInfo info;
        info.name = d.name.toStdString();
        info.identifier = d.identifier.toStdString();
        for (const auto& slot : inputSlots_) {
            if (slot.active && slot.deviceId == d.identifier) {
                info.isOpen = true;
                info.isDawPort = slot.isDawPort;
                info.matchedProfileId = activeId;
                break;
            }
        }
        inv.midiInputs.push_back(std::move(info));
    }

    for (const auto& d : outputDevices) {
        MidiPortInfo info;
        info.name = d.name.toStdString();
        info.identifier = d.identifier.toStdString();
        info.isOpen = (midiOutput_ && d.name.toStdString() == inv.connectedMidiPortName) ||
                      (dawOutput_ && d.name.toStdString() == inv.connectedDawPortName);
        inv.midiOutputs.push_back(std::move(info));
    }

    return inv;
}

void MidiControllerManager::refreshDevices() {
    if (running_.load(std::memory_order_acquire)) {
        start();
    }
}

std::string MidiControllerManager::getConnectedMidiPortName() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return connectedMidiPortName_;
}

std::string MidiControllerManager::getConnectedDawPortName() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return connectedDawPortName_;
}

std::string MidiControllerManager::getLastLcdLine1() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return lastLcdLine1_;
}

std::string MidiControllerManager::getLastLcdLine2() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return lastLcdLine2_;
}

void MidiControllerManager::setHostActionCallback(HostActionCallback cb) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    hostActionCallback_ = std::move(cb);
}

void MidiControllerManager::setLearnCapturedCallback(LearnCapturedCallback cb) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    learnCapturedCallback_ = std::move(cb);
}

int MidiControllerManager::drainMidiEventsRt(RtMidiEvent* outEvents, int maxEvents) noexcept {
    if (outEvents == nullptr || maxEvents <= 0) {
        return 0;
    }
    int count = 0;
    for (auto& slot : inputSlots_) {
        while (count < maxEvents) {
            RtMidiEvent ev{};
            if (!slot.midiFifo.pop(ev)) {
                break;
            }
            outEvents[count++] = ev;
        }
        if (count >= maxEvents) {
            break;
        }
    }
    return count;
}

int MidiControllerManager::drainControlCommandsRt(ControlCommand* outCommands, int maxCommands) noexcept {
    if (outCommands == nullptr || maxCommands <= 0) {
        return 0;
    }
    int count = 0;

    // Drain dedicated Message-Thread SPSC FIFO first (triggerPanic)
    while (count < maxCommands) {
        ControlCommand cmd{};
        if (!messageControlFifo_.pop(cmd)) {
            break;
        }
        outCommands[count++] = cmd;
    }

    // Drain each per-port SPSC FIFO
    for (auto& slot : inputSlots_) {
        while (count < maxCommands) {
            ControlCommand cmd{};
            if (!slot.controlFifo.pop(cmd)) {
                break;
            }
            outCommands[count++] = cmd;
        }
        if (count >= maxCommands) {
            break;
        }
    }
    return count;
}

bool MidiControllerManager::popRtMidi(RtMidiEvent& outEvent) noexcept {
    for (auto& slot : inputSlots_) {
        if (slot.midiFifo.pop(outEvent)) {
            return true;
        }
    }
    return false;
}

bool MidiControllerManager::popControlCommand(ControlCommand& outCommand) noexcept {
    if (messageControlFifo_.pop(outCommand)) {
        return true;
    }
    for (auto& slot : inputSlots_) {
        if (slot.controlFifo.pop(outCommand)) {
            return true;
        }
    }
    return false;
}

void MidiControllerManager::configureTestSlot(size_t slotIndex,
                                              bool isDawPort,
                                              const std::string& portName) {
    if (slotIndex >= kMaxInputPorts) {
        return;
    }
    auto& slot = inputSlots_[slotIndex];
    slot.active = true;
    slot.isDawPort = isDawPort;
    slot.portName = portName;
    slot.midiFifo.reset();
    slot.controlFifo.reset();
    slot.hostActionFifo.reset();
    slot.debugLogFifo.reset();
    slot.learnCaptureFifo.reset();
}

void MidiControllerManager::processTestMidiMessage(size_t slotIndex,
                                                   const juce::MidiMessage& message,
                                                   int64_t nowMs) {
    if (slotIndex >= kMaxInputPorts) {
        return;
    }
    const int64_t ts = (nowMs > 0) ? nowMs : juce::Time::currentTimeMillis();
    processSlotMessageRt(slotIndex, message, ts);
}

int MidiControllerManager::drainPendingHostActionsForTest(std::vector<HostActionItem>& outActions) {
    int count = 0;
    HostActionCallback actionCb;
    LearnCapturedCallback learnCb;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        actionCb = hostActionCallback_;
        learnCb = learnCapturedCallback_;
    }

    for (auto& slot : inputSlots_) {
        CapturedMidiEvent captured{};
        while (slot.learnCaptureFifo.pop(captured)) {
            const auto binding = learnMap_.commitCapturedEvent(captured);
            if (binding.has_value() && learnCb) {
                learnCb(*binding);
            }
        }

        HostActionItem item{};
        while (slot.hostActionFifo.pop(item)) {
            if (item.action == HostActionType::Panic) {
                sendPanicMidiToOutputs();
            } else if (actionCb) {
                actionCb(item.action, item.delta);
            }
            outActions.push_back(item);
            ++count;
        }
    }
    return count;
}

void MidiControllerManager::handleIncomingMidiMessage(juce::MidiInput* source,
                                                    const juce::MidiMessage& message) {
    if (!callbacksEnabled_.load(std::memory_order_acquire) || source == nullptr) {
        return;
    }

    const int64_t nowMs = juce::Time::currentTimeMillis();
    for (size_t s = 0; s < kMaxInputPorts; ++s) {
        if (inputSlots_[s].active && inputSlots_[s].input.get() == source) {
            processSlotMessageRt(s, message, nowMs);
            return;
        }
    }
}

void MidiControllerManager::processSlotMessageRt(size_t slotIndex,
                                                 const juce::MidiMessage& message,
                                                 int64_t nowMs) noexcept {
    InputPortSlot& slot = inputSlots_[slotIndex];
    const uint8_t* raw = message.getRawData();
    const int size = message.getRawDataSize();
    if (raw == nullptr || size <= 0) {
        return;
    }

    if (learnMap_.isLearning()) {
        CapturedMidiEvent captured{};
        if (learnMap_.tryCaptureRt(raw, size, captured)) {
            slot.learnCaptureFifo.push(captured);
            triggerAsyncUpdate();
            return;
        }
    }

    if (activeProfile_ == nullptr) {
        return;
    }

    const ControllerDecodeState state = ControllerDecodeState::fromTelemetry(
        telemetry_, nowMs, &learnMap_);
    const DecodedMidiResult result = activeProfile_->decodeMidiMessage(
        raw, size, slot.isDawPort, state);

    if (result.queueDawDebugLog) {
        slot.debugLogFifo.push(result.debugLogEvent);
    }

    result.forEachRtCommand([&](const ControlCommand& cmd) {
        slot.controlFifo.push(cmd);
    });

    if (result.hasRtMidi) {
        RtMidiEvent ev = result.rtMidi;
        ev.sourcePort = slot.isDawPort ? uint8_t{1} : uint8_t{0};
        slot.midiFifo.push(ev);
    }

    if (result.hostAction != HostActionType::None) {
        slot.hostActionFifo.push(HostActionItem{result.hostAction, result.hostDelta});
        triggerAsyncUpdate();
    }
}

void MidiControllerManager::openMatchingPorts() {
    const auto inputDevices = juce::MidiInput::getAvailableDevices();
    const auto outputDevices = juce::MidiOutput::getAvailableDevices();

    std::vector<std::string> inputNames;
    inputNames.reserve(static_cast<size_t>(inputDevices.size()));
    for (const auto& d : inputDevices) {
        inputNames.push_back(d.name.toStdString());
    }

    const std::string resolvedProfileId = resolveProfileIdForPorts(inputNames);
    std::unique_ptr<MidiControllerProfile> profile = createProfileById(resolvedProfileId, &learnMap_);
    profile->reset();

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        activeProfile_ = std::move(profile);
        connectedMidiPortName_.clear();
        connectedDawPortName_.clear();
    }

    for (auto& slot : inputSlots_) {
        slot.input.reset();
        slot.portName.clear();
        slot.deviceId.clear();
        slot.active = false;
        slot.isDawPort = false;
        slot.midiFifo.reset();
        slot.controlFifo.reset();
        slot.hostActionFifo.reset();
        slot.debugLogFifo.reset();
        slot.learnCaptureFifo.reset();
    }
    messageControlFifo_.reset();

    size_t nextSlot = 0;
    bool midiInConnected = false;
    bool dawInConnected = false;
    std::string midiPortName;
    std::string dawPortName;

    juce::Logger::writeToLog("MidiControllerManager: Active profile = "
        + juce::String(activeProfile_->id())
        + " (inputs: " + juce::String(inputDevices.size()) + ")");

    for (const auto& device : inputDevices) {
        if (nextSlot >= kMaxInputPorts) {
            break;
        }
        const std::string name = device.name.toStdString();
        const bool isDaw = activeProfile_->matchesDawPort(name);
        const bool isMidi = !isDaw && activeProfile_->matchesMidiPort(name);
        if (!isDaw && !isMidi) {
            continue;
        }

        auto opened = juce::MidiInput::openDevice(device.identifier, this);
        if (opened != nullptr) {
            auto& slot = inputSlots_[nextSlot++];
            slot.input = std::move(opened);
            slot.portName = name;
            slot.deviceId = device.identifier;
            slot.isDawPort = isDaw;
            slot.active = true;
            if (isDaw) {
                dawInConnected = true;
                if (dawPortName.empty()) {
                    dawPortName = name;
                }
            } else {
                midiInConnected = true;
                if (midiPortName.empty()) {
                    midiPortName = name;
                }
            }
        }
    }

    for (const auto& device : outputDevices) {
        const std::string name = device.name.toStdString();
        if (midiOutput_ == nullptr && activeProfile_->matchesMidiPort(name)) {
            midiOutput_ = juce::MidiOutput::openDevice(device.identifier);
            if (midiOutput_ != nullptr && midiPortName.empty()) {
                midiPortName = name;
            }
        } else if (dawOutput_ == nullptr && activeProfile_->matchesDawPort(name)) {
            dawOutput_ = juce::MidiOutput::openDevice(device.identifier);
            if (dawOutput_ != nullptr) {
                dawPortName = name;
            }
        }
    }

    midiPortConnected_.store(midiInConnected, std::memory_order_release);
    dawPortConnected_.store(dawOutput_ != nullptr || dawInConnected, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        connectedMidiPortName_ = midiPortName;
        connectedDawPortName_ = dawPortName;
    }
}

void MidiControllerManager::closeAllPorts() {
    for (auto& slot : inputSlots_) {
        if (slot.input != nullptr) {
            slot.input->stop();
            slot.input.reset();
        }
        slot.active = false;
        slot.isDawPort = false;
        slot.portName.clear();
        slot.deviceId.clear();
    }

    midiOutput_.reset();
    dawOutput_.reset();

    midiPortConnected_.store(false, std::memory_order_release);
    dawPortConnected_.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        connectedMidiPortName_.clear();
        connectedDawPortName_.clear();
    }
}

void MidiControllerManager::checkAndReconnectPorts() {
    if (activeProfile_ == nullptr) {
        return;
    }

    const auto inputDevices = juce::MidiInput::getAvailableDevices();
    std::vector<std::string> inputNames;
    inputNames.reserve(static_cast<size_t>(inputDevices.size()));
    for (const auto& d : inputDevices) {
        inputNames.push_back(d.name.toStdString());
    }

    // In auto mode, switch immediately if a higher-priority controller was hot-plugged
    const std::string desiredProfile = resolveProfileIdForPorts(inputNames);
    if (desiredProfile != activeProfile_->id()) {
        juce::Logger::writeToLog("MidiControllerManager: Hot-plug profile switch -> "
            + juce::String(desiredProfile));
        start();
        return;
    }

    bool needsReopen = false;

    for (const auto& d : inputDevices) {
        const std::string name = d.name.toStdString();
        const bool shouldMatch = activeProfile_->matchesMidiPort(name) ||
                                 activeProfile_->matchesDawPort(name);
        if (!shouldMatch) {
            continue;
        }
        bool alreadyOpen = false;
        for (const auto& slot : inputSlots_) {
            if (slot.active && slot.deviceId == d.identifier) {
                alreadyOpen = true;
                break;
            }
        }
        if (!alreadyOpen) {
            needsReopen = true;
            break;
        }
    }

    if (!needsReopen) {
        for (const auto& slot : inputSlots_) {
            if (!slot.active) {
                continue;
            }
            bool stillPresent = false;
            for (const auto& d : inputDevices) {
                if (d.identifier == slot.deviceId) {
                    stillPresent = true;
                    break;
                }
            }
            if (!stillPresent) {
                needsReopen = true;
                break;
            }
        }
    }

    if (needsReopen) {
        juce::Logger::writeToLog("MidiControllerManager: MIDI endpoint change detected; reopening ports...");
        start();
    }
}

void MidiControllerManager::handleAsyncUpdate() {
    dispatchHostActionsAndLearn();
}

void MidiControllerManager::dispatchHostActionsAndLearn() {
    HostActionCallback actionCb;
    LearnCapturedCallback learnCb;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        actionCb = hostActionCallback_;
        learnCb = learnCapturedCallback_;
    }

    for (auto& slot : inputSlots_) {
        CapturedMidiEvent captured{};
        while (slot.learnCaptureFifo.pop(captured)) {
            const auto binding = learnMap_.commitCapturedEvent(captured);
            if (binding.has_value() && learnCb) {
                learnCb(*binding);
            }
        }

        HostActionItem item{};
        while (slot.hostActionFifo.pop(item)) {
            if (item.action == HostActionType::Panic) {
                sendPanicMidiToOutputs();
            } else if (actionCb) {
                actionCb(item.action, item.delta);
            }
        }
    }
}

void MidiControllerManager::timerCallback() {
    dispatchHostActionsAndLearn();

    for (auto& slot : inputSlots_) {
        RtMidiEvent dbg{};
        while (slot.debugLogFifo.pop(dbg)) {
            if ((dbg.status & 0xF0) == 0x90 && dbg.data2 == 0) {
                continue;
            }
            juce::Logger::writeToLog("MIDI DAW RX: 0x"
                + juce::String::toHexString(dbg.status).paddedLeft('0', 2) + " 0x"
                + juce::String::toHexString(dbg.data1).paddedLeft('0', 2) + " 0x"
                + juce::String::toHexString(dbg.data2).paddedLeft('0', 2));
        }
    }

    ++timerTickCount_;
    if ((timerTickCount_ % kReconnectCheckIntervalTicks) == 0) {
        checkAndReconnectPorts();
    }

    if (activeProfile_ == nullptr) {
        return;
    }

    ControllerFeedbackState fb{};
    fb.elapsedSinceStartMs = juce::Time::currentTimeMillis() - startTimeMs_;
    fb.timerTickCount = timerTickCount_ - 1;
    fb.activeStripIndex = std::clamp(
        telemetry_.activeStripIndex.load(std::memory_order_relaxed),
        0,
        kNumStrips - 1);
    fb.activeStripName = stripNameProvider_
        ? stripNameProvider_(fb.activeStripIndex)
        : ("Strip " + std::to_string(fb.activeStripIndex + 1));

    const auto& stripTel = telemetry_.strips[static_cast<size_t>(fb.activeStripIndex)];
    fb.activeMinNote = stripTel.minNote.load(std::memory_order_relaxed);
    fb.activeMaxNote = stripTel.maxNote.load(std::memory_order_relaxed);
    fb.bpm = telemetry_.bpm.load(std::memory_order_relaxed);
    fb.currentBar = telemetry_.currentBar.load(std::memory_order_relaxed);
    fb.currentBeat = telemetry_.currentBeat.load(std::memory_order_relaxed);
    fb.isPlaying = telemetry_.isPlaying.load(std::memory_order_relaxed);
    fb.isRecording = telemetry_.isRecording.load(std::memory_order_relaxed);
    fb.loopEnabled = telemetry_.loopEnabled.load(std::memory_order_relaxed);
    fb.multiLayerMode = telemetry_.multiLayerMode.load(std::memory_order_relaxed);

    for (size_t i = 0; i < static_cast<size_t>(kNumStrips); ++i) {
        fb.stripArmed[i] = telemetry_.strips[i].armed.load(std::memory_order_relaxed);
        fb.stripMonitoring[i] = telemetry_.strips[i].inputMonitoring.load(std::memory_order_relaxed);
    }

    for (size_t p = 0; p < static_cast<size_t>(kNumLooperPads); ++p) {
        const uint8_t rawState = telemetry_.padStates[p].load(std::memory_order_relaxed);
        fb.padStates[p] = (rawState <= static_cast<uint8_t>(PadState::Muted))
            ? static_cast<PadState>(rawState)
            : PadState::Empty;
    }

    const auto messages = activeProfile_->buildFeedbackMessages(fb);
    sendFeedbackMessages(messages);

    if (activeProfile_->hasLcdDisplay()) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        lastLcdLine1_ = activeProfile_->getLastLcdLine1();
        lastLcdLine2_ = activeProfile_->getLastLcdLine2();
    }
}

void MidiControllerManager::sendFeedbackMessages(
    const std::vector<OutboundFeedbackMessage>& messages) {
    for (const auto& item : messages) {
        if (item.bytes.empty()) {
            continue;
        }
        const juce::MidiMessage msg(item.bytes.data(), static_cast<int>(item.bytes.size()));
        const bool sendMidi = (item.target == OutboundFeedbackMessage::TargetPort::MidiOut ||
                               item.target == OutboundFeedbackMessage::TargetPort::Both);
        const bool sendDaw = (item.target == OutboundFeedbackMessage::TargetPort::DawOut ||
                              item.target == OutboundFeedbackMessage::TargetPort::Both);
        if (sendMidi && midiOutput_ != nullptr) {
            midiOutput_->sendMessageNow(msg);
        }
        if (sendDaw && dawOutput_ != nullptr) {
            dawOutput_->sendMessageNow(msg);
        }
    }
}

void MidiControllerManager::sendPanicMidiToOutputs() {
    if (midiOutput_ == nullptr) {
        return;
    }
    const auto events = buildPanicMidiEvents();
    for (const auto& ev : events) {
        midiOutput_->sendMessageNow(juce::MidiMessage(ev.status, ev.data1, ev.data2));
    }
}

} // namespace sector::midi
