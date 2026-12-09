#include "AudioEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sector::audio {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;

// Zero-allocation, lock-free 16-voice fallback synthesizer so every instrument strip
// is immediately playable with low latency even before an external AU plugin is loaded.
class FallbackPolySynth {
public:
    static constexpr size_t kMaxVoices = 16;

    void prepare(double sampleRate, int timbreIndex) noexcept {
        sampleRate_ = (sampleRate > 0.0) ? sampleRate : kDefaultSampleRate;
        timbreIndex_ = timbreIndex;
        reset();
    }

    void reset() noexcept {
        for (auto& v : voices_) {
            v = Voice{};
        }
        sustainHeld_ = false;
    }

    void noteOn(int note, uint8_t velocity) noexcept {
        if (note < 0 || note > 127 || velocity == 0) {
            noteOff(note);
            return;
        }
        size_t slot = kMaxVoices;
        float minEnv = 2.0f;
        size_t quietest = 0;
        for (size_t i = 0; i < kMaxVoices; ++i) {
            if (voices_[i].active && voices_[i].note == note) {
                slot = i;
                break;
            }
            if (!voices_[i].active && slot == kMaxVoices) {
                slot = i;
            }
            if (voices_[i].env < minEnv) {
                minEnv = voices_[i].env;
                quietest = i;
            }
        }
        if (slot == kMaxVoices) {
            slot = quietest;
        }
        auto& v = voices_[slot];
        const double freq = 440.0 * std::pow(2.0, (static_cast<double>(note) - 69.0) / 12.0);
        v.active = true;
        v.held = true;
        v.sustained = false;
        v.note = note;
        v.phase = 0.0f;
        v.phase2 = 0.0f;
        v.phaseInc = static_cast<float>(freq / sampleRate_);
        v.velocity = static_cast<float>(velocity) / 127.0f;
        v.env = 0.001f;
        v.stage = Stage::Attack;
    }

    void noteOff(int note) noexcept {
        for (auto& v : voices_) {
            if (v.active && v.note == note) {
                v.held = false;
                if (sustainHeld_) {
                    v.sustained = true;
                } else {
                    v.stage = Stage::Release;
                }
            }
        }
    }

    void setSustain(bool down) noexcept {
        sustainHeld_ = down;
        if (!down) {
            for (auto& v : voices_) {
                if (v.active && v.sustained && !v.held) {
                    v.sustained = false;
                    v.stage = Stage::Release;
                }
            }
        }
    }

    void allNotesOff() noexcept {
        sustainHeld_ = false;
        for (auto& v : voices_) {
            if (v.active) {
                v.held = false;
                v.sustained = false;
                v.stage = Stage::Release;
            }
        }
    }

    int render(float* left, float* right, int numSamples) noexcept {
        const float sr = static_cast<float>(sampleRate_);
        const float attackRate = (timbreIndex_ == 2) ? (1.0f / (0.14f * sr))
                               : (timbreIndex_ == 5) ? (1.0f / (0.04f * sr))
                                                     : (1.0f / (0.004f * sr));
        const float decayRate  = (timbreIndex_ == 0) ? (1.0f / (1.8f * sr))
                               : (timbreIndex_ == 1) ? (1.0f / (1.4f * sr))
                               : (timbreIndex_ == 4) ? (1.0f / (0.45f * sr))
                                                     : (1.0f / (2.5f * sr));
        const float sustainLvl = (timbreIndex_ == 0) ? 0.12f
                               : (timbreIndex_ == 1) ? 0.28f
                               : (timbreIndex_ == 4) ? 0.45f
                                                     : 0.78f;
        const float releaseRate = (timbreIndex_ == 2) ? (1.0f / (0.55f * sr))
                                : (timbreIndex_ == 3) ? (1.0f / (0.06f * sr))
                                                      : (1.0f / (0.28f * sr));

        int activeVoices = 0;
        for (auto& v : voices_) {
            if (!v.active) continue;
            ++activeVoices;

            for (int n = 0; n < numSamples; ++n) {
                if (v.stage == Stage::Attack) {
                    v.env += attackRate;
                    if (v.env >= 1.0f) {
                        v.env = 1.0f;
                        v.stage = Stage::Decay;
                    }
                } else if (v.stage == Stage::Decay) {
                    if (v.env > sustainLvl) {
                        v.env = std::max(sustainLvl, v.env - decayRate);
                    }
                } else {
                    v.env -= releaseRate;
                    if (v.env <= 0.0001f) {
                        v.env = 0.0f;
                        v.active = false;
                        break;
                    }
                }

                float sample = 0.0f;
                const float p = v.phase * kTwoPi;
                switch (timbreIndex_) {
                    case 0: // Grand Piano
                        sample = 0.65f * std::sin(p) + 0.25f * std::sin(2.0f * p) + 0.10f * std::sin(3.0f * p);
                        break;
                    case 1: // Electric Piano
                        sample = 0.75f * std::sin(p) + 0.20f * std::sin(4.0f * p) * v.env + 0.08f * std::sin(2.0f * p);
                        break;
                    case 2: // Strings
                        sample = 0.45f * (2.0f * v.phase - 1.0f) * 0.5f
                               + 0.45f * (2.0f * v.phase2 - 1.0f) * 0.5f
                               + 0.35f * std::sin(p);
                        break;
                    case 3: // B-3 Organ
                        sample = 0.45f * std::sin(p) + 0.30f * std::sin(2.0f * p)
                               + 0.18f * std::sin(3.0f * p) + 0.12f * std::sin(4.0f * p);
                        break;
                    case 4: // Funk Bass
                        sample = 0.55f * (v.phase < 0.5f ? 0.6f : -0.6f) + 0.45f * std::sin(p);
                        break;
                    default: // Modern Synth
                        sample = 0.50f * std::sin(p) + 0.30f * std::sin(2.0f * v.phase2 * kTwoPi)
                               + 0.20f * (2.0f * v.phase - 1.0f) * 0.5f;
                        break;
                }

                v.phase += v.phaseInc;
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                v.phase2 += v.phaseInc * 1.0035f;
                if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;

                const float out = sample * v.env * v.velocity * 0.18f;
                left[n] += out;
                right[n] += out;
            }
        }
        return activeVoices;
    }

private:
    enum class Stage : uint8_t { Attack, Decay, Release };
    struct Voice {
        bool active = false;
        bool held = false;
        bool sustained = false;
        int note = 0;
        float phase = 0.0f;
        float phase2 = 0.0f;
        float phaseInc = 0.0f;
        float velocity = 0.0f;
        float env = 0.0f;
        Stage stage = Stage::Release;
    };

    double sampleRate_ = kDefaultSampleRate;
    int timbreIndex_ = 0;
    bool sustainHeld_ = false;
    std::array<Voice, kMaxVoices> voices_{};
};

} // namespace

// Floating native AudioUnit/VST3 GUI window ("Tweak Sound")
class AudioEngine::PluginEditorWindow final : public juce::DocumentWindow {
public:
    PluginEditorWindow(const juce::String& title,
                       juce::AudioProcessorEditor* editor,
                       std::function<void()> onClose)
        : juce::DocumentWindow(title, juce::Colour(0xff141720), juce::DocumentWindow::closeButton),
          onClose_(std::move(onClose)) {
        setUsingNativeTitleBar(true);
        setContentOwned(editor, true);
        setResizable(editor->isResizable(), false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }

    void closeButtonPressed() override {
        setVisible(false);
        if (onClose_) {
            onClose_();
        }
    }

private:
    std::function<void()> onClose_;
};

// Graph node representing one of the 8 channel strips (Strips 0..5 Instrument, 6 Mic In 1, 7 Hi-Z In 2)
class AudioEngine::StripAudioProcessor final : public juce::AudioProcessor {
public:
    StripAudioProcessor(int stripIndex, StripType type, EngineTelemetry& telemetry)
        : juce::AudioProcessor(BusesProperties()
                                   .withInput("Input", juce::AudioChannelSet::stereo(), true)
                                   .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          stripIndex_(stripIndex),
          stripIndexU_(static_cast<size_t>(stripIndex)),
          stripType_(type),
          telemetry_(telemetry) {}

    const juce::String getName() const override {
        return "SectorStrip_" + juce::String(stripIndex_ + 1);
    }

    void prepareToPlay(double sampleRate, int samplesPerBlock) override {
        sampleRate_ = sampleRate;
        blockSize_ = samplesPerBlock;
        fallbackSynth_.prepare(sampleRate, stripIndex_);
        spillover_.reset();
        smoothedGain_.reset(sampleRate, 0.015);
        smoothedGain_.setCurrentAndTargetValue(telemetry_.strips[stripIndexU_].gain.load(std::memory_order_relaxed));
        filteredMidi_.ensureSize(4096);
        if (auto* inst = externalInstrument_.load(std::memory_order_acquire)) {
            inst->prepareToPlay(sampleRate, samplesPerBlock);
        }
        for (size_t s = 0; s < static_cast<size_t>(kNumInsertSlots); ++s) {
            if (auto* fx = externalInserts_[s].load(std::memory_order_acquire)) {
                fx->prepareToPlay(sampleRate, samplesPerBlock);
            }
        }
    }

    void releaseResources() override {
        fallbackSynth_.reset();
        spillover_.reset();
    }

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override {
        return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }

    void setExternalInstrument(juce::AudioPluginInstance* plugin) noexcept {
        externalInstrument_.store(plugin, std::memory_order_release);
    }

    void setExternalInsert(int slot, juce::AudioPluginInstance* plugin) noexcept {
        if (slot >= 0 && slot < kNumInsertSlots) {
            externalInserts_[static_cast<size_t>(slot)].store(plugin, std::memory_order_release);
        }
    }

    void triggerPanicRt() noexcept {
        panicFlag_.store(true, std::memory_order_release);
    }

    // STRICTLY REAL-TIME: zero heap allocations, locks, syscalls, or logging.
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override {
        juce::ScopedNoDenormals noDenormals;
        const int numSamples = buffer.getNumSamples();
        const int numCh = buffer.getNumChannels();
        auto& st = telemetry_.strips[stripIndexU_];

        bool anySolo = false;
        for (size_t i = 0; i < static_cast<size_t>(kNumStrips); ++i) {
            if (telemetry_.strips[i].soloed.load(std::memory_order_relaxed)) {
                anySolo = true;
                break;
            }
        }

        const bool muted = st.muted.load(std::memory_order_relaxed) || (anySolo && !st.soloed.load(std::memory_order_relaxed));
        const bool armed = st.armed.load(std::memory_order_relaxed);
        const bool monitoring = st.inputMonitoring.load(std::memory_order_relaxed);
        const float targetGain = muted ? 0.0f : st.gain.load(std::memory_order_relaxed);
        const float pan = std::clamp(st.pan.load(std::memory_order_relaxed), -1.0f, 1.0f);
        smoothedGain_.setTargetValue(targetGain);

        if (stripType_ == StripType::Instrument) {
            buffer.clear();
            filteredMidi_.clear();

            KeyZoneConfig zone{};
            zone.minNote = st.minNote.load(std::memory_order_relaxed);
            zone.maxNote = st.maxNote.load(std::memory_order_relaxed);
            zone.octaveTranspose = st.octaveTranspose.load(std::memory_order_relaxed);
            zone.velocityCurve = static_cast<VelocityCurve>(st.velocityCurve.load(std::memory_order_relaxed));

            if (panicFlag_.exchange(false, std::memory_order_acq_rel)) {
                spillover_.reset();
                fallbackSynth_.allNotesOff();
                for (int ch = 1; ch <= 16; ++ch) {
                    filteredMidi_.addEvent(juce::MidiMessage::controllerEvent(ch, 123, 0), 0);
                    filteredMidi_.addEvent(juce::MidiMessage::controllerEvent(ch, 64, 0), 0);
                }
            }

            for (const auto metadata : midiMessages) {
                const auto msg = metadata.getMessage();
                const int offset = std::clamp(metadata.samplePosition, 0, std::max(0, numSamples - 1));

                const int msgCh = msg.getChannel();
                const bool isLooperDirect = (msgCh >= 11 && msgCh <= 16);
                if (isLooperDirect && (msgCh - 11) != stripIndex_) {
                    continue;
                }
                const bool effectiveArmed = isLooperDirect ? true : armed;

                if (msg.isNoteOn() && msg.getVelocity() > 0) {
                    const auto res = midi::filterAndTransformNote(msg.getNoteNumber(), msg.getVelocity(), true, zone);
                    if (res.pass && spillover_.processNoteOn(res.noteNumber, effectiveArmed)) {
                        filteredMidi_.addEvent(juce::MidiMessage::noteOn(1, res.noteNumber, res.velocity), offset);
                        fallbackSynth_.noteOn(res.noteNumber, res.velocity);
                    }
                } else if (msg.isNoteOff() || (msg.isNoteOn() && msg.getVelocity() == 0)) {
                    const auto res = midi::filterAndTransformNote(msg.getNoteNumber(), 0, false, zone);
                    if (spillover_.processNoteOff(res.noteNumber)) {
                        filteredMidi_.addEvent(juce::MidiMessage::noteOff(1, res.noteNumber), offset);
                        fallbackSynth_.noteOff(res.noteNumber);
                    }
                } else if (msg.isController() && msg.getControllerNumber() == 64) {
                    const uint8_t val = static_cast<uint8_t>(msg.getControllerValue());
                    if (spillover_.processSustainPedal(val, effectiveArmed)) {
                        filteredMidi_.addEvent(juce::MidiMessage::controllerEvent(1, 64, val), offset);
                        fallbackSynth_.setSustain(val >= 64);
                    }
                } else if (effectiveArmed) {
                    filteredMidi_.addEvent(msg, offset);
                }
            }

            if (auto* inst = externalInstrument_.load(std::memory_order_acquire)) {
                inst->processBlock(buffer, filteredMidi_);
                st.activeVoiceCount.store(spillover_.getActiveNoteCount(), std::memory_order_relaxed);
            } else if (numCh >= 2) {
                const int voices = fallbackSynth_.render(buffer.getWritePointer(0), buffer.getWritePointer(1), numSamples);
                st.activeVoiceCount.store(voices, std::memory_order_relaxed);
            }

            // Per-strip serial AU/VST3 FX inserts on Virtual Instrument strips (Strips 0..5)
            filteredMidi_.clear();
            for (size_t s = 0; s < static_cast<size_t>(kNumInsertSlots); ++s) {
                if (auto* fx = externalInserts_[s].load(std::memory_order_acquire)) {
                    fx->processBlock(buffer, filteredMidi_);
                }
            }
        } else {
            if (numCh >= 2) {
                std::memcpy(buffer.getWritePointer(1), buffer.getReadPointer(0), static_cast<size_t>(numSamples) * sizeof(float));
            }

            filteredMidi_.clear();
            for (size_t s = 0; s < static_cast<size_t>(kNumInsertSlots); ++s) {
                if (auto* fx = externalInserts_[s].load(std::memory_order_acquire)) {
                    fx->processBlock(buffer, filteredMidi_);
                }
            }

            float prePeak = 0.0f;
            if (numCh >= 1) {
                const float* ch0 = buffer.getReadPointer(0);
                for (int n = 0; n < numSamples; ++n) {
                    prePeak = std::max(prePeak, std::abs(ch0[n]));
                }
            }
            if (!monitoring) {
                buffer.clear();
                st.peakLeft.store(prePeak * 0.5f, std::memory_order_relaxed);
                st.peakRight.store(prePeak * 0.5f, std::memory_order_relaxed);
                return;
            }
        }

        const float leftPan = std::cos((pan + 1.0f) * 0.25f * 3.14159265f);
        const float rightPan = std::sin((pan + 1.0f) * 0.25f * 3.14159265f);
        float peakL = 0.0f;
        float peakR = 0.0f;
        float* ptrL = (numCh >= 1) ? buffer.getWritePointer(0) : nullptr;
        float* ptrR = (numCh >= 2) ? buffer.getWritePointer(1) : nullptr;

        for (int n = 0; n < numSamples; ++n) {
            const float g = smoothedGain_.getNextValue();
            if (ptrL != nullptr) {
                ptrL[n] *= g * leftPan * 1.41421356f;
                peakL = std::max(peakL, std::abs(ptrL[n]));
            }
            if (ptrR != nullptr) {
                ptrR[n] *= g * rightPan * 1.41421356f;
                peakR = std::max(peakR, std::abs(ptrR[n]));
            }
        }

        const float prevL = st.peakLeft.load(std::memory_order_relaxed);
        const float prevR = st.peakRight.load(std::memory_order_relaxed);
        st.peakLeft.store(std::max(peakL, prevL * 0.85f), std::memory_order_relaxed);
        st.peakRight.store(std::max(peakR, prevR * 0.85f), std::memory_order_relaxed);
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return stripType_ == StripType::Instrument; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

private:
    int stripIndex_ = 0;
    size_t stripIndexU_ = 0;
    StripType stripType_ = StripType::Instrument;
    EngineTelemetry& telemetry_;
    double sampleRate_ = kDefaultSampleRate;
    int blockSize_ = kDefaultBlockSize;

    midi::SustainSpilloverTracker spillover_{};
    FallbackPolySynth fallbackSynth_{};
    juce::SmoothedValue<float> smoothedGain_{0.8f};
    juce::MidiBuffer filteredMidi_;

    std::atomic<juce::AudioPluginInstance*> externalInstrument_{nullptr};
    std::array<std::atomic<juce::AudioPluginInstance*>, kNumInsertSlots> externalInserts_{nullptr, nullptr};
    std::atomic<bool> panicFlag_{false};
};

// ============================================================================
// AudioEngine Implementation
// ============================================================================

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::initialise(const juce::File& projectRootDir) {
    projectRootDir_ = projectRootDir;
    configDir_ = projectRootDir_.getChildFile("config");
    settingsFile_ = configDir_.getChildFile("settings.json");
    defaultRigFile_ = configDir_.getChildFile("default_rig.json");
    recordingsDir_ = projectRootDir_.getChildFile("recordings");

    rigBankManager_.setConfigDirectory(configDir_);
    config::loadAppSettingsFromFile(settingsFile_, appSettings_);

    pluginFormatManager_.addFormat(std::make_unique<juce::AudioUnitPluginFormat>());
    pluginFormatManager_.addFormat(std::make_unique<juce::VST3PluginFormat>());

    if (!rigBankManager_.loadRig(appSettings_.activeRigId, rigConfig_)) {
        appSettings_.activeRigId = "default_rig";
        if (!rigBankManager_.loadRig("default_rig", rigConfig_)) {
            rigConfig_ = config::createDefaultRig();
        }
    }

    syncConfigToAtomics();
    scanInstalledPlugins();

    juce::Logger::writeToLog("=== Sector Workstation: Audio Hardware Discovery ===");
    deviceManager_.initialise(2, 2, nullptr, true);

    juce::String targetDeviceName;
    for (auto* deviceType : deviceManager_.getAvailableDeviceTypes()) {
        deviceType->scanForDevices();
        const auto outputNames = deviceType->getDeviceNames(false);
        for (const auto& name : outputNames) {
            juce::Logger::writeToLog("  Audio Device: " + name);
            if (targetDeviceName.isEmpty() &&
                (name.containsIgnoreCase("Focusrite") || name.containsIgnoreCase("Scarlett"))) {
                targetDeviceName = name;
            }
        }
    }

    juce::AudioDeviceManager::AudioDeviceSetup setup = deviceManager_.getAudioDeviceSetup();
    if (targetDeviceName.isNotEmpty()) {
        setup.inputDeviceName = targetDeviceName;
        setup.outputDeviceName = targetDeviceName;
    }
    setup.sampleRate = kDefaultSampleRate;
    setup.bufferSize = kDefaultBlockSize;
    setup.useDefaultInputChannels = true;
    setup.useDefaultOutputChannels = true;

    const auto err = deviceManager_.setAudioDeviceSetup(setup, true);
    if (err.isNotEmpty()) {
        juce::Logger::writeToLog("Warning configuring target audio device (" + targetDeviceName + "): " + err);
    }

    if (auto* dev = deviceManager_.getCurrentAudioDevice()) {
        activeAudioDeviceName_ = dev->getName().toStdString();
        currentSampleRate_ = dev->getCurrentSampleRate();
        currentBlockSize_ = dev->getCurrentBufferSizeSamples();
        const int activeIns = dev->getActiveInputChannels().countNumberOfSetBits();
        const int activeOuts = dev->getActiveOutputChannels().countNumberOfSetBits();

        telemetry_.sampleRate.store(currentSampleRate_, std::memory_order_relaxed);
        telemetry_.blockSize.store(currentBlockSize_, std::memory_order_relaxed);
        telemetry_.activeInputChannels.store(activeIns, std::memory_order_relaxed);
        telemetry_.activeOutputChannels.store(activeOuts, std::memory_order_relaxed);

        juce::Logger::writeToLog("  Active Full-Duplex Device: " + dev->getName()
            + " | SR=" + juce::String(currentSampleRate_, 0) + " Hz"
            + " | Block=" + juce::String(currentBlockSize_) + " samples"
            + " | Ch=" + juce::String(activeIns) + " in / " + juce::String(activeOuts) + " out");
    } else {
        activeAudioDeviceName_ = "No Audio Device";
        juce::Logger::writeToLog("  Warning: No active audio device opened.");
    }

    buildAudioGraph(currentSampleRate_, currentBlockSize_);
    restoreSavedPluginsOnBoot();
    looperEngine_.prepare(currentSampleRate_, currentBlockSize_);
    for (int p = 0; p < kNumLooperPads; ++p) {
        looperEngine_.setPadLengthBarsRt(p, rigConfig_.padLengthBars[static_cast<size_t>(p)]);
    }
    looperEngine_.setBpmRt(rigConfig_.bpm);
    looperEngine_.setMetronomeEnabledRt(rigConfig_.metronomeEnabled);
    looperEngine_.setLoopEnabledRt(rigConfig_.loopEnabled);

    deviceManager_.addAudioCallback(this);

    keyLabBridge_ = std::make_unique<midi::KeyLabBridge>(
        telemetry_,
        keyLabMidiFifo_,
        keyLabControlFifo_,
        [this](int stripIdx) { return getStripDisplayName(stripIdx); });

    keyLabBridge_->manager().setProfilePreference(appSettings_.midiProfilePreference);
    for (const auto& b : appSettings_.midiLearnBindings) {
        keyLabBridge_->manager().getLearnMap().addOrReplaceMapping(b);
    }
    keyLabBridge_->manager().setHostActionCallback([this](midi::HostActionType action, int delta) {
        switch (action) {
            case midi::HostActionType::RigPrev:
                switchRigByStep(-1);
                break;
            case midi::HostActionType::RigNext:
                switchRigByStep(1);
                break;
            case midi::HostActionType::RigSelectDelta:
                if (delta != 0) switchRigByStep(delta > 0 ? 1 : -1);
                break;
            case midi::HostActionType::RigConfirm:
                saveCurrentRigToDisk();
                if (onStateChanged_) onStateChanged_();
                break;
            case midi::HostActionType::Panic:
                triggerPanic();
                break;
            case midi::HostActionType::ToggleViewSetup:
            case midi::HostActionType::None:
                break;
        }
    });
    keyLabBridge_->manager().setLearnCapturedCallback([this](const midi::MidiLearnBinding&) {
        if (keyLabBridge_) {
            appSettings_.midiLearnBindings = keyLabBridge_->manager().getLearnMap().getMappings();
            config::saveAppSettingsToFile(appSettings_, settingsFile_);
        }
        if (onStateChanged_) onStateChanged_();
    });

    keyLabBridge_->start();

    return true;
}

void AudioEngine::shutdown() {
    // Auto-save latest rig state (selected strip, faders, key splits, and every loaded plugin's
    // current getStateInformation() preset) BEFORE stopping/destroying plugin instances.
    if (graph_ != nullptr && configDir_.getFullPathName().isNotEmpty()) {
        const bool saved = saveCurrentRigToDisk();
        config::saveAppSettingsToFile(appSettings_, settingsFile_);
        juce::Logger::writeToLog(saved
            ? "Auto-saved latest rig & plugin states for '" + juce::String(appSettings_.activeRigId) + "'"
            : "Warning: Failed to auto-save rig on shutdown");
    }

    graphReady_.store(false, std::memory_order_release);

    if (keyLabBridge_) {
        keyLabBridge_->stop();
        keyLabBridge_.reset();
    }

    deviceManager_.removeAudioCallback(this);
    deviceManager_.closeAudioDevice();

    for (auto& win : pluginEditorWindows_) {
        win.reset();
    }

    if (graph_) {
        graph_->releaseResources();
        graph_->clear();
        graph_.reset();
    }

    for (auto& inst : instrumentPlugins_) {
        inst.reset();
    }
    for (auto& stripInserts : insertPlugins_) {
        for (auto& fx : stripInserts) {
            fx.reset();
        }
    }
}

void AudioEngine::scanInstalledPlugins() {
    discoveredPluginNames_.clear();
    discoveredPlugins_.clear();

    const juce::File userHome = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    std::vector<std::tuple<juce::File, const char*, const char*>> searchSpecs = {
        {juce::File("/Library/Audio/Plug-Ins/Components"), "*.component", "AU"},
        {userHome.getChildFile("Library/Audio/Plug-Ins/Components"), "*.component", "AU"},
        {juce::File("/Library/Audio/Plug-Ins/VST3"), "*.vst3", "VST3"},
        {userHome.getChildFile("Library/Audio/Plug-Ins/VST3"), "*.vst3", "VST3"}
    };

    for (const auto& folder : appSettings_.customAuFolders) {
        searchSpecs.emplace_back(juce::File(folder), "*.component", "AU");
    }
    for (const auto& folder : appSettings_.customVst3Folders) {
        searchSpecs.emplace_back(juce::File(folder), "*.vst3", "VST3");
    }

    for (const auto& [dir, pattern, fmt] : searchSpecs) {
        if (!dir.isDirectory()) continue;
        for (const auto& entry : dir.findChildFiles(juce::File::findDirectories, false, pattern)) {
            const std::string fullPath = entry.getFullPathName().toStdString();
            const bool dup = std::any_of(discoveredPlugins_.begin(), discoveredPlugins_.end(),
                                         [&](const DiscoveredPlugin& existing) { return existing.filePath == fullPath; });
            if (dup) continue;

            DiscoveredPlugin item;
            item.name = entry.getFileNameWithoutExtension().toStdString();
            item.format = fmt;
            item.filePath = fullPath;
            discoveredPlugins_.push_back(std::move(item));
            if (std::string(fmt) == "AU") {
                discoveredPluginNames_.push_back(entry.getFileNameWithoutExtension().toStdString());
            }
        }
    }

    std::sort(discoveredPluginNames_.begin(), discoveredPluginNames_.end());
    std::sort(discoveredPlugins_.begin(), discoveredPlugins_.end(),
              [](const DiscoveredPlugin& a, const DiscoveredPlugin& b) {
                  if (a.name != b.name) return a.name < b.name;
                  return a.format < b.format;
              });

    juce::Logger::writeToLog("=== Sector Workstation: Discovered "
        + juce::String(discoveredPlugins_.size()) + " Plugins ("
        + juce::String(discoveredPluginNames_.size()) + " AU + "
        + juce::String(discoveredPlugins_.size() - discoveredPluginNames_.size()) + " VST3) ===");
}

void AudioEngine::restoreSavedPluginsOnBoot() {
    for (int i = 0; i < kNumInstrumentStrips; ++i) {
        const auto& cfg = rigConfig_.strips[static_cast<size_t>(i)];
        if (!cfg.instrumentPlugin.empty() && !cfg.instrumentStateBase64.empty()) {
            juce::Logger::writeToLog("Auto-restoring Strip " + juce::String(i + 1)
                + " plugin '" + juce::String(cfg.instrumentPlugin) + "' with saved preset state...");
            loadPluginIntoStrip(i, cfg.instrumentPlugin, -1);
        }
    }

    for (int i = 0; i < kNumStrips; ++i) {
        const auto& cfg = rigConfig_.strips[static_cast<size_t>(i)];
        for (int s = 0; s < kNumInsertSlots; ++s) {
            const auto sU = static_cast<size_t>(s);
            if (!cfg.insertPlugins[sU].empty() && !cfg.insertStatesBase64[sU].empty()) {
                juce::Logger::writeToLog("Auto-restoring Strip " + juce::String(i + 1)
                    + " insert " + juce::String(s + 1) + " '" + juce::String(cfg.insertPlugins[sU]) + "' with saved preset state...");
                loadPluginIntoStrip(i, cfg.insertPlugins[sU], s);
            }
        }
    }
}

void AudioEngine::buildAudioGraph(double sampleRate, int blockSize) {
    graphReady_.store(false, std::memory_order_release);

    graph_ = std::make_unique<juce::AudioProcessorGraph>();
    graph_->setPlayConfigDetails(2, 2, sampleRate, blockSize);

    using IOProc = juce::AudioProcessorGraph::AudioGraphIOProcessor;
    audioInputNode_ = graph_->addNode(std::make_unique<IOProc>(IOProc::audioInputNode));
    audioOutputNode_ = graph_->addNode(std::make_unique<IOProc>(IOProc::audioOutputNode));
    midiInputNode_ = graph_->addNode(std::make_unique<IOProc>(IOProc::midiInputNode));

    for (int i = 0; i < kNumStrips; ++i) {
        const auto idx = static_cast<size_t>(i);
        const auto type = (i < kNumInstrumentStrips) ? StripType::Instrument
                        : (i == 6 ? StripType::MicInput : StripType::HiZInput);
        auto node = graph_->addNode(std::make_unique<StripAudioProcessor>(i, type, telemetry_));
        stripNodes_[idx] = node;

        if (i < kNumInstrumentStrips) {
            graph_->addConnection({{midiInputNode_->nodeID, juce::AudioProcessorGraph::midiChannelIndex},
                                   {node->nodeID, juce::AudioProcessorGraph::midiChannelIndex}});
        } else {
            const int hwInputCh = (i == 6) ? 0 : 1;
            graph_->addConnection({{audioInputNode_->nodeID, hwInputCh}, {node->nodeID, 0}});
        }

        graph_->addConnection({{node->nodeID, 0}, {audioOutputNode_->nodeID, 0}});
        graph_->addConnection({{node->nodeID, 1}, {audioOutputNode_->nodeID, 1}});
    }

    graph_->prepareToPlay(sampleRate, blockSize);
    graphReady_.store(true, std::memory_order_release);
}

void AudioEngine::syncConfigToAtomics() {
    telemetry_.bpm.store(rigConfig_.bpm, std::memory_order_relaxed);
    telemetry_.beatsPerBar.store(rigConfig_.beatsPerBar, std::memory_order_relaxed);
    telemetry_.metronomeEnabled.store(rigConfig_.metronomeEnabled, std::memory_order_relaxed);
    telemetry_.multiLayerMode.store(rigConfig_.multiLayerMode, std::memory_order_relaxed);
    telemetry_.loopEnabled.store(rigConfig_.loopEnabled, std::memory_order_relaxed);
    telemetry_.masterGain.store(rigConfig_.masterGain, std::memory_order_relaxed);

    int firstArmed = std::clamp(rigConfig_.activeStripIndex, 0, kNumStrips - 1);
    bool anyArmedFound = false;
    for (int i = 0; i < kNumStrips; ++i) {
        const auto idx = static_cast<size_t>(i);
        const auto& cfg = rigConfig_.strips[idx];
        auto& st = telemetry_.strips[idx];
        st.gain.store(cfg.gain, std::memory_order_relaxed);
        st.pan.store(cfg.pan, std::memory_order_relaxed);
        st.muted.store(cfg.muted, std::memory_order_relaxed);
        st.soloed.store(cfg.soloed, std::memory_order_relaxed);
        st.armed.store(cfg.armed, std::memory_order_relaxed);
        st.inputMonitoring.store(cfg.inputMonitoring, std::memory_order_relaxed);
        st.minNote.store(cfg.keyZone.minNote, std::memory_order_relaxed);
        st.maxNote.store(cfg.keyZone.maxNote, std::memory_order_relaxed);
        st.octaveTranspose.store(cfg.keyZone.octaveTranspose, std::memory_order_relaxed);
        st.velocityCurve.store(static_cast<uint8_t>(cfg.keyZone.velocityCurve), std::memory_order_relaxed);
        if (!anyArmedFound && i < kNumInstrumentStrips && cfg.armed) {
            anyArmedFound = true;
            if (rigConfig_.activeStripIndex < 0 || rigConfig_.activeStripIndex >= kNumStrips) {
                firstArmed = i;
            }
        }
    }
    telemetry_.activeStripIndex.store(firstArmed, std::memory_order_relaxed);
}

void AudioEngine::audioDeviceAboutToStart(juce::AudioIODevice* device) {
    if (device == nullptr) return;
    currentSampleRate_ = device->getCurrentSampleRate();
    currentBlockSize_ = std::max(64, device->getCurrentBufferSizeSamples());
    const int allocSize = std::max(currentBlockSize_, 2048);

    graphBuffer_.setSize(2, allocSize, false, true, false);
    looperCaptureBuffer_.setSize(2, allocSize, false, true, false);
    looperOutputBuffer_.setSize(2, allocSize, false, true, false);
    lastMasterResampleBuffer_.setSize(2, allocSize, false, true, false);
    graphMidiBuffer_.ensureSize(8192);

    telemetry_.sampleRate.store(currentSampleRate_, std::memory_order_relaxed);
    telemetry_.blockSize.store(currentBlockSize_, std::memory_order_relaxed);
    telemetry_.activeInputChannels.store(device->getActiveInputChannels().countNumberOfSetBits(), std::memory_order_relaxed);
    telemetry_.activeOutputChannels.store(device->getActiveOutputChannels().countNumberOfSetBits(), std::memory_order_relaxed);

    if (graph_) {
        graph_->prepareToPlay(currentSampleRate_, currentBlockSize_);
    }
    looperEngine_.prepare(currentSampleRate_, currentBlockSize_);
    for (int p = 0; p < kNumLooperPads; ++p) {
        looperEngine_.setPadLengthBarsRt(p, rigConfig_.padLengthBars[static_cast<size_t>(p)]);
    }
    looperEngine_.setBpmRt(rigConfig_.bpm);
}

void AudioEngine::audioDeviceStopped() {
    if (graph_) {
        graph_->releaseResources();
    }
}

bool AudioEngine::enqueueControlCommand(const ControlCommand& cmd) noexcept {
    return uiControlFifo_.push(cmd);
}

bool AudioEngine::enqueueVirtualKeyboardMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept {
    RtMidiEvent ev{};
    ev.status = status;
    ev.data1 = data1;
    ev.data2 = data2;
    ev.sourcePort = 2;
    ev.sampleOffset = 0;
    ev.targetStrip = -1;
    return uiMidiFifo_.push(ev);
}

void AudioEngine::updateActiveNoteBitmaskRt(uint8_t status, uint8_t note, uint8_t velocity) noexcept {
    const uint8_t type = status & 0xF0;
    if (note > 127) return;

    if (type == 0x90 && velocity > 0) {
        if (note < 64) {
            telemetry_.activeNotesLow.fetch_or(uint64_t{1} << note, std::memory_order_relaxed);
        } else {
            telemetry_.activeNotesHigh.fetch_or(uint64_t{1} << (note - 64), std::memory_order_relaxed);
        }
    } else if (type == 0x80 || (type == 0x90 && velocity == 0)) {
        if (note < 64) {
            telemetry_.activeNotesLow.fetch_and(~(uint64_t{1} << note), std::memory_order_relaxed);
        } else {
            telemetry_.activeNotesHigh.fetch_and(~(uint64_t{1} << (note - 64)), std::memory_order_relaxed);
        }
    }
}

void AudioEngine::drainControlCommandsRt() noexcept {
    ControlCommand cmd{};
    while (keyLabControlFifo_.pop(cmd)) {
        applySingleControlCommandRt(cmd);
    }
    while (uiControlFifo_.pop(cmd)) {
        applySingleControlCommandRt(cmd);
    }
}

void AudioEngine::applySingleControlCommandRt(const ControlCommand& cmd) noexcept {
    const int idx = cmd.targetIndex;
    const auto idxU = (idx >= 0) ? static_cast<size_t>(idx) : size_t{0};
    switch (cmd.type) {
        case ControlCommandType::SetStripGain:
            if (idx >= 0 && idx < kNumStrips) {
                telemetry_.strips[idxU].gain.store(std::clamp(cmd.floatValue, 0.0f, 1.0f), std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetStripPan:
            if (idx >= 0 && idx < kNumStrips) {
                telemetry_.strips[idxU].pan.store(std::clamp(cmd.floatValue, -1.0f, 1.0f), std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetStripMute:
            if (idx >= 0 && idx < kNumStrips) {
                telemetry_.strips[idxU].muted.store(cmd.boolValue, std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetStripSolo:
            if (idx >= 0 && idx < kNumStrips) {
                telemetry_.strips[idxU].soloed.store(cmd.boolValue, std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetStripArmed:
            if (idx >= 0 && idx < kNumInstrumentStrips) {
                const bool multi = telemetry_.multiLayerMode.load(std::memory_order_relaxed);
                if (!multi && cmd.boolValue) {
                    for (size_t s = 0; s < static_cast<size_t>(kNumInstrumentStrips); ++s) {
                        telemetry_.strips[s].armed.store(s == idxU, std::memory_order_relaxed);
                    }
                } else {
                    telemetry_.strips[idxU].armed.store(cmd.boolValue, std::memory_order_relaxed);
                }
                if (cmd.boolValue) {
                    telemetry_.activeStripIndex.store(idx, std::memory_order_relaxed);
                }
            } else if (idx >= kNumInstrumentStrips && idx < kNumStrips) {
                telemetry_.strips[idxU].armed.store(cmd.boolValue, std::memory_order_relaxed);
                telemetry_.activeStripIndex.store(idx, std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetStripMonitoring:
            if (idx >= kNumInstrumentStrips && idx < kNumStrips) {
                telemetry_.strips[idxU].inputMonitoring.store(cmd.boolValue, std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetStripKeyZone:
            if (idx >= 0 && idx < kNumInstrumentStrips) {
                const int lo = std::clamp(cmd.intValue, 0, 127);
                const int hi = std::clamp(cmd.intValue2, lo, 127);
                telemetry_.strips[idxU].minNote.store(lo, std::memory_order_relaxed);
                telemetry_.strips[idxU].maxNote.store(hi, std::memory_order_relaxed);
                telemetry_.strips[idxU].octaveTranspose.store(std::clamp(cmd.intValue3, -4, 4), std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::SetMasterGain:
            telemetry_.masterGain.store(std::clamp(cmd.floatValue, 0.0f, 1.0f), std::memory_order_relaxed);
            break;
        case ControlCommandType::SetMultiLayerMode:
            telemetry_.multiLayerMode.store(cmd.boolValue, std::memory_order_relaxed);
            break;
        case ControlCommandType::SetMetronomeEnabled:
            telemetry_.metronomeEnabled.store(cmd.boolValue, std::memory_order_relaxed);
            looperEngine_.setMetronomeEnabledRt(cmd.boolValue);
            break;
        case ControlCommandType::SetLoopEnabled:
            telemetry_.loopEnabled.store(cmd.boolValue, std::memory_order_relaxed);
            looperEngine_.setLoopEnabledRt(cmd.boolValue);
            break;
        case ControlCommandType::SetTransportPlay:
            telemetry_.isPlaying.store(cmd.boolValue, std::memory_order_relaxed);
            looperEngine_.setPlayingRt(cmd.boolValue);
            break;
        case ControlCommandType::SetTransportStop:
            telemetry_.isPlaying.store(false, std::memory_order_relaxed);
            telemetry_.isRecording.store(false, std::memory_order_relaxed);
            looperEngine_.stopAllRt();
            break;
        case ControlCommandType::SetTransportRecord:
            telemetry_.isRecording.store(cmd.boolValue, std::memory_order_relaxed);
            break;
        case ControlCommandType::SetBpm: {
            const double clamped = std::clamp(static_cast<double>(cmd.floatValue), 40.0, 240.0);
            telemetry_.bpm.store(clamped, std::memory_order_relaxed);
            looperEngine_.setBpmRt(clamped);
            break;
        }
        case ControlCommandType::TriggerLooperPad: {
            int activeInst = telemetry_.activeStripIndex.load(std::memory_order_relaxed);
            if (activeInst < 0 || activeInst >= kNumInstrumentStrips) activeInst = 0;
            const bool globalRec = telemetry_.isRecording.load(std::memory_order_relaxed);
            looperEngine_.triggerPadRt(idx, activeInst, globalRec);
            break;
        }
        case ControlCommandType::ClearLooperPad:
            looperEngine_.clearPadRt(idx);
            break;
        case ControlCommandType::SetPadLengthBars:
            looperEngine_.setPadLengthBarsRt(idx, cmd.intValue);
            break;
        case ControlCommandType::SelectActiveStrip:
            if (idx >= 0 && idx < kNumStrips) {
                telemetry_.activeStripIndex.store(idx, std::memory_order_relaxed);
            }
            break;
        case ControlCommandType::TriggerPanic:
            panicPending_.store(true, std::memory_order_release);
            telemetry_.activeNotesLow.store(0, std::memory_order_relaxed);
            telemetry_.activeNotesHigh.store(0, std::memory_order_relaxed);
            telemetry_.isPlaying.store(false, std::memory_order_relaxed);
            telemetry_.isRecording.store(false, std::memory_order_relaxed);
            looperEngine_.panicRt();
            for (size_t s = 0; s < static_cast<size_t>(kNumInstrumentStrips); ++s) {
                if (stripNodes_[s] != nullptr) {
                    if (auto* proc = dynamic_cast<StripAudioProcessor*>(stripNodes_[s]->getProcessor())) {
                        proc->triggerPanicRt();
                    }
                }
            }
            break;
    }
}

// STRICTLY REAL-TIME AUDIO CALLBACK:
// Zero heap allocations, zero mutexes, zero syscalls, zero logging.
void AudioEngine::audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                                   int numInputChannels,
                                                   float* const* outputChannelData,
                                                   int numOutputChannels,
                                                   int numSamples,
                                                   const juce::AudioIODeviceCallbackContext&) {
    juce::ScopedNoDenormals noDenormals;

    for (int ch = 0; ch < numOutputChannels; ++ch) {
        if (outputChannelData[ch] != nullptr) {
            std::memset(outputChannelData[ch], 0, static_cast<size_t>(numSamples) * sizeof(float));
        }
    }

    if (!graphReady_.load(std::memory_order_acquire) || graph_ == nullptr || numSamples <= 0) {
        return;
    }
    if (numSamples > graphBuffer_.getNumSamples()) {
        return;
    }

    // 1. Drain lock-free control commands from KeyLab DAW & UI
    drainControlCommandsRt();

    // 2. Drain lock-free live MIDI events from KeyLab MIDI & Virtual 88-Key UI
    graphMidiBuffer_.clear();
    int liveMidiCount = 0;
    RtMidiEvent ev{};
    while (liveMidiCount < static_cast<int>(blockMidiEvents_.size()) && keyLabMidiFifo_.pop(ev)) {
        blockMidiEvents_[static_cast<size_t>(liveMidiCount++)] = ev;
        updateActiveNoteBitmaskRt(ev.status, ev.data1, ev.data2);
        graphMidiBuffer_.addEvent(juce::MidiMessage(ev.status, ev.data1, ev.data2), 0);
    }
    while (liveMidiCount < static_cast<int>(blockMidiEvents_.size()) && uiMidiFifo_.pop(ev)) {
        blockMidiEvents_[static_cast<size_t>(liveMidiCount++)] = ev;
        updateActiveNoteBitmaskRt(ev.status, ev.data1, ev.data2);
        graphMidiBuffer_.addEvent(juce::MidiMessage(ev.status, ev.data1, ev.data2), 0);
    }

    if (panicPending_.exchange(false, std::memory_order_acq_rel)) {
        const auto panicEvents = midi::buildPanicMidiEvents();
        for (const auto& pe : panicEvents) {
            graphMidiBuffer_.addEvent(juce::MidiMessage(pe.status, pe.data1, pe.data2), 0);
        }
    }

    // 3. Copy hardware Focusrite inputs dynamically into graphBuffer_ (2 channels)
    juce::AudioBuffer<float> blockGraphView(graphBuffer_.getArrayOfWritePointers(), 2, numSamples);
    blockGraphView.clear();
    if (numInputChannels >= 1 && inputChannelData[0] != nullptr) {
        std::memcpy(blockGraphView.getWritePointer(0), inputChannelData[0], static_cast<size_t>(numSamples) * sizeof(float));
    }
    if (numInputChannels >= 2 && inputChannelData[1] != nullptr) {
        std::memcpy(blockGraphView.getWritePointer(1), inputChannelData[1], static_cast<size_t>(numSamples) * sizeof(float));
    }

    // 4. Prepare looper capture buffer (armed Focusrite inputs directly, or previous master resample block)
    juce::AudioBuffer<float> blockLooperCapture(looperCaptureBuffer_.getArrayOfWritePointers(), 2, numSamples);
    juce::AudioBuffer<float> blockLooperOut(looperOutputBuffer_.getArrayOfWritePointers(), 2, numSamples);
    blockLooperCapture.clear();
    blockLooperOut.clear();

    const bool micArmed = telemetry_.strips[6].armed.load(std::memory_order_relaxed);
    const bool hizArmed = telemetry_.strips[7].armed.load(std::memory_order_relaxed);
    if (micArmed || hizArmed) {
        if (micArmed && numInputChannels >= 1 && inputChannelData[0] != nullptr) {
            blockLooperCapture.addFrom(0, 0, inputChannelData[0], numSamples);
            blockLooperCapture.addFrom(1, 0, inputChannelData[0], numSamples);
        }
        if (hizArmed && numInputChannels >= 2 && inputChannelData[1] != nullptr) {
            blockLooperCapture.addFrom(0, 0, inputChannelData[1], numSamples);
            blockLooperCapture.addFrom(1, 0, inputChannelData[1], numSamples);
        }
    } else {
        blockLooperCapture.copyFrom(0, 0, lastMasterResampleBuffer_, 0, 0, numSamples);
        blockLooperCapture.copyFrom(1, 0, lastMasterResampleBuffer_, 1, 0, numSamples);
    }

    // 5. Run 16-Pad Hybrid Looper so MIDI Pads 1..8 feed directly into AudioProcessorGraph on this exact block
    int activeInstStrip = telemetry_.activeStripIndex.load(std::memory_order_relaxed);
    if (activeInstStrip < 0 || activeInstStrip >= kNumInstrumentStrips) activeInstStrip = 0;

    int looperEmittedCount = 0;
    looperEngine_.processBlock(blockLooperCapture,
                               blockMidiEvents_.data(),
                               liveMidiCount,
                               activeInstStrip,
                               blockLooperOut,
                               looperEmittedMidi_,
                               looperEmittedCount,
                               telemetry_);

    for (int i = 0; i < looperEmittedCount; ++i) {
        const auto& lm = looperEmittedMidi_[static_cast<size_t>(i)];
        const int targetCh = 11 + std::clamp(lm.targetStrip, 0, kNumInstrumentStrips - 1);
        const uint8_t statusWithCh = static_cast<uint8_t>((lm.status & 0xF0) | ((targetCh - 1) & 0x0F));
        graphMidiBuffer_.addEvent(juce::MidiMessage(statusWithCh, lm.data1, lm.data2),
                                  std::clamp(lm.sampleOffset, 0, numSamples - 1));
        updateActiveNoteBitmaskRt(lm.status, lm.data1, lm.data2);
    }

    // 6. Render 8-strip AudioProcessorGraph
    graph_->processBlock(blockGraphView, graphMidiBuffer_);

    // Store graph output for master resample capture on next micro-block
    lastMasterResampleBuffer_.copyFrom(0, 0, blockGraphView, 0, 0, numSamples);
    lastMasterResampleBuffer_.copyFrom(1, 0, blockGraphView, 1, 0, numSamples);

    // 7. Sum 8-strip graph output + 16-pad Looper stereo output + Fader 9 Master Gain + soft limiter
    const float masterGain = telemetry_.masterGain.load(std::memory_order_relaxed);
    const float* graphL = blockGraphView.getReadPointer(0);
    const float* graphR = blockGraphView.getReadPointer(1);
    const float* loopL = blockLooperOut.getReadPointer(0);
    const float* loopR = blockLooperOut.getReadPointer(1);

    float masterPeakL = 0.0f;
    float masterPeakR = 0.0f;

    for (int n = 0; n < numSamples; ++n) {
        const float sumL = std::tanh((graphL[n] + loopL[n]) * masterGain);
        const float sumR = std::tanh((graphR[n] + loopR[n]) * masterGain);
        masterPeakL = std::max(masterPeakL, std::abs(sumL));
        masterPeakR = std::max(masterPeakR, std::abs(sumR));

        if (numOutputChannels >= 1 && outputChannelData[0] != nullptr) {
            outputChannelData[0][n] = sumL;
        }
        if (numOutputChannels >= 2 && outputChannelData[1] != nullptr) {
            outputChannelData[1][n] = sumR;
        }
    }

    const float prevML = telemetry_.masterPeakLeft.load(std::memory_order_relaxed);
    const float prevMR = telemetry_.masterPeakRight.load(std::memory_order_relaxed);
    telemetry_.masterPeakLeft.store(std::max(masterPeakL, prevML * 0.85f), std::memory_order_relaxed);
    telemetry_.masterPeakRight.store(std::max(masterPeakR, prevMR * 0.85f), std::memory_order_relaxed);
}

// ============================================================================
// Non-RT Message-Thread Actions
// ============================================================================

void AudioEngine::applyQuickScene(const std::string& sceneId) {
    rigConfig_ = config::applyQuickScene(sceneId, rigConfig_);
    syncConfigToAtomics();
    looperEngine_.setBpmRt(rigConfig_.bpm);
    juce::Logger::writeToLog("Applied Quick-Scene: " + juce::String(rigConfig_.rigName));
}

bool AudioEngine::loadPluginIntoStrip(int stripIndex,
                                      const std::string& pluginName,
                                      int insertSlot,
                                      const std::string& preferredFormat) {
    if (stripIndex < 0 || stripIndex >= kNumStrips) {
        return false;
    }
    if (pluginName.empty()) {
        return unloadPluginFromStrip(stripIndex, insertSlot);
    }

    const auto idxU = static_cast<size_t>(stripIndex);
    const auto slotU = static_cast<size_t>(std::clamp(insertSlot < 0 ? 0 : insertSlot, 0, kNumInsertSlots - 1));

    // Resolve plugin bundle path (matching preferredFormat AU/VST3 first, then any format)
    juce::File pluginFile;
    for (const auto& p : discoveredPlugins_) {
        if (p.name == pluginName && (preferredFormat.empty() || p.format == preferredFormat)) {
            pluginFile = juce::File(p.filePath);
            break;
        }
    }
    if (!pluginFile.exists()) {
        for (const auto& p : discoveredPlugins_) {
            if (p.name == pluginName) {
                pluginFile = juce::File(p.filePath);
                break;
            }
        }
    }
    if (!pluginFile.exists()) {
        pluginFile = juce::File("/Library/Audio/Plug-Ins/Components").getChildFile(juce::String(pluginName) + ".component");
    }
    if (!pluginFile.exists()) {
        pluginFile = juce::File("/Library/Audio/Plug-Ins/VST3").getChildFile(juce::String(pluginName) + ".vst3");
    }
    if (!pluginFile.exists()) {
        juce::Logger::writeToLog("Plugin bundle not found: " + juce::String(pluginName));
        return false;
    }

    juce::OwnedArray<juce::PluginDescription> descs;
    for (int i = 0; i < pluginFormatManager_.getNumFormats(); ++i) {
        auto* fmt = pluginFormatManager_.getFormat(i);
        if (fmt->fileMightContainThisPluginType(pluginFile.getFullPathName())) {
            fmt->findAllTypesForFile(descs, pluginFile.getFullPathName());
            if (!descs.isEmpty()) break;
        }
    }

    if (descs.isEmpty()) {
        juce::Logger::writeToLog("No plugin descriptions found inside: " + pluginFile.getFullPathName());
        return false;
    }

    juce::String errorMsg;
    auto instance = pluginFormatManager_.createPluginInstance(*descs[0], currentSampleRate_, currentBlockSize_, errorMsg);
    if (instance == nullptr) {
        juce::Logger::writeToLog("Failed to instantiate plugin " + juce::String(pluginName) + ": " + errorMsg);
        return false;
    }

    instance->prepareToPlay(currentSampleRate_, currentBlockSize_);

    // Close any previous editor window before replacing plugin instance
    pluginEditorWindows_[idxU].reset();

    // Only restore saved Base64 state if the plugin name matches what the state was saved for
    auto& stripCfg = rigConfig_.strips[idxU];
    const bool isInstrumentSlot = (stripIndex < kNumInstrumentStrips && insertSlot < 0);
    const bool samePlugin = isInstrumentSlot
                                ? (stripCfg.instrumentPlugin == pluginName)
                                : (stripCfg.insertPlugins[slotU] == pluginName);
    if (samePlugin) {
        const std::string& stateB64 = isInstrumentSlot
                                          ? stripCfg.instrumentStateBase64
                                          : stripCfg.insertStatesBase64[slotU];
        if (!stateB64.empty()) {
            juce::MemoryBlock stateBlock;
            if (config::decodeStateBase64(stateB64, stateBlock) && stateBlock.getSize() > 0) {
                instance->setStateInformation(stateBlock.getData(), static_cast<int>(stateBlock.getSize()));
                juce::Logger::writeToLog("  Restored " + juce::String(stateBlock.getSize())
                    + " bytes of saved preset state for '" + juce::String(pluginName) + "'");
            }
        }
    } else {
        if (isInstrumentSlot) {
            stripCfg.instrumentStateBase64.clear();
        } else {
            stripCfg.insertStatesBase64[slotU].clear();
        }
    }

    auto* stripProc = (stripNodes_[idxU] != nullptr)
                          ? dynamic_cast<StripAudioProcessor*>(stripNodes_[idxU]->getProcessor())
                          : nullptr;
    if (stripProc == nullptr) {
        return false;
    }

    if (isInstrumentSlot) {
        stripProc->setExternalInstrument(nullptr);
        instrumentPlugins_[idxU] = std::move(instance);
        stripProc->setExternalInstrument(instrumentPlugins_[idxU].get());
        stripCfg.instrumentPlugin = pluginName;
    } else {
        stripProc->setExternalInsert(static_cast<int>(slotU), nullptr);
        insertPlugins_[idxU][slotU] = std::move(instance);
        stripProc->setExternalInsert(static_cast<int>(slotU), insertPlugins_[idxU][slotU].get());
        stripCfg.insertPlugins[slotU] = pluginName;
    }

    juce::Logger::writeToLog("Loaded plugin '" + juce::String(pluginName) + "' (" + descs[0]->pluginFormatName
        + ") into Strip " + juce::String(stripIndex + 1)
        + (isInstrumentSlot ? "" : (" FX " + juce::String(slotU + 1))));
    return true;
}

bool AudioEngine::isPluginCurrentlyLoaded(int stripIndex, const std::string& pluginName, int insertSlot) const {
    if (stripIndex < 0 || stripIndex >= kNumStrips || pluginName.empty()) {
        return false;
    }
    const auto idxU = static_cast<size_t>(stripIndex);
    const bool isInstrumentSlot = (stripIndex < kNumInstrumentStrips && insertSlot < 0);
    if (isInstrumentSlot) {
        return instrumentPlugins_[idxU] != nullptr && rigConfig_.strips[idxU].instrumentPlugin == pluginName;
    }
    const auto slotU = static_cast<size_t>(std::clamp(insertSlot < 0 ? 0 : insertSlot, 0, kNumInsertSlots - 1));
    return insertPlugins_[idxU][slotU] != nullptr && rigConfig_.strips[idxU].insertPlugins[slotU] == pluginName;
}

bool AudioEngine::unloadPluginFromStrip(int stripIndex, int insertSlot) {
    if (stripIndex < 0 || stripIndex >= kNumStrips) {
        return false;
    }
    const auto idxU = static_cast<size_t>(stripIndex);
    pluginEditorWindows_[idxU].reset();

    auto* stripProc = (stripNodes_[idxU] != nullptr)
                          ? dynamic_cast<StripAudioProcessor*>(stripNodes_[idxU]->getProcessor())
                          : nullptr;

    const bool isInstrumentSlot = (stripIndex < kNumInstrumentStrips && insertSlot < 0);
    if (isInstrumentSlot) {
        if (stripProc != nullptr) {
            stripProc->setExternalInstrument(nullptr);
        }
        instrumentPlugins_[idxU].reset();
        rigConfig_.strips[idxU].instrumentPlugin.clear();
        rigConfig_.strips[idxU].instrumentStateBase64.clear();
        juce::Logger::writeToLog("Cleared plugin on Strip " + juce::String(stripIndex + 1) + " (using built-in fallback synth)");
    } else {
        const auto slotU = static_cast<size_t>(std::clamp(insertSlot < 0 ? 0 : insertSlot, 0, kNumInsertSlots - 1));
        if (stripProc != nullptr) {
            stripProc->setExternalInsert(static_cast<int>(slotU), nullptr);
        }
        insertPlugins_[idxU][slotU].reset();
        rigConfig_.strips[idxU].insertPlugins[slotU].clear();
        rigConfig_.strips[idxU].insertStatesBase64[slotU].clear();
        juce::Logger::writeToLog("Cleared insert slot " + juce::String(slotU + 1) + " on Strip " + juce::String(stripIndex + 1));
    }
    return true;
}

void AudioEngine::setStripDisplayName(int stripIndex, const std::string& newName) {
    if (stripIndex < 0 || stripIndex >= kNumStrips || newName.empty()) {
        return;
    }
    rigConfig_.strips[static_cast<size_t>(stripIndex)].name = newName;
}

bool AudioEngine::openPluginEditorForStrip(int stripIndex, int insertSlot) {
    if (stripIndex < 0 || stripIndex >= kNumStrips) {
        return false;
    }
    const auto idxU = static_cast<size_t>(stripIndex);
    const bool isInstrumentSlot = (stripIndex < kNumInstrumentStrips && insertSlot < 0);

    juce::AudioPluginInstance* targetPlugin = nullptr;
    if (isInstrumentSlot) {
        if (instrumentPlugins_[idxU] == nullptr) {
            loadPluginIntoStrip(stripIndex, rigConfig_.strips[idxU].instrumentPlugin, -1);
        }
        targetPlugin = instrumentPlugins_[idxU].get();
    } else {
        const int slot = std::clamp(insertSlot < 0 ? 0 : insertSlot, 0, kNumInsertSlots - 1);
        const auto slotU = static_cast<size_t>(slot);
        if (insertPlugins_[idxU][slotU] == nullptr) {
            loadPluginIntoStrip(stripIndex, rigConfig_.strips[idxU].insertPlugins[slotU], slot);
        }
        targetPlugin = insertPlugins_[idxU][slotU].get();
    }

    if (targetPlugin == nullptr) {
        return false;
    }

    const juce::String winTitle = "Sector Workstation - " + juce::String(rigConfig_.strips[idxU].name) + " (" + targetPlugin->getName() + ")";
    if (pluginEditorWindows_[idxU] != nullptr && pluginEditorWindows_[idxU]->getName() == winTitle) {
        pluginEditorWindows_[idxU]->setVisible(true);
        pluginEditorWindows_[idxU]->toFront(true);
        return true;
    }

    if (auto* editor = targetPlugin->createEditorIfNeeded()) {
        pluginEditorWindows_[idxU] = std::make_unique<PluginEditorWindow>(
            winTitle,
            editor,
            [this]() { saveCurrentRigToDisk(); });
        return true;
    }
    return false;
}

bool AudioEngine::saveCurrentRigToDisk() {
    rigConfig_.bpm = telemetry_.bpm.load(std::memory_order_relaxed);
    rigConfig_.metronomeEnabled = telemetry_.metronomeEnabled.load(std::memory_order_relaxed);
    rigConfig_.multiLayerMode = telemetry_.multiLayerMode.load(std::memory_order_relaxed);
    rigConfig_.loopEnabled = telemetry_.loopEnabled.load(std::memory_order_relaxed);
    rigConfig_.masterGain = telemetry_.masterGain.load(std::memory_order_relaxed);
    rigConfig_.activeStripIndex = telemetry_.activeStripIndex.load(std::memory_order_relaxed);

    for (int i = 0; i < kNumStrips; ++i) {
        const auto idxU = static_cast<size_t>(i);
        auto& cfg = rigConfig_.strips[idxU];
        const auto& st = telemetry_.strips[idxU];
        cfg.gain = st.gain.load(std::memory_order_relaxed);
        cfg.pan = st.pan.load(std::memory_order_relaxed);
        cfg.muted = st.muted.load(std::memory_order_relaxed);
        cfg.soloed = st.soloed.load(std::memory_order_relaxed);
        cfg.armed = st.armed.load(std::memory_order_relaxed);
        cfg.inputMonitoring = st.inputMonitoring.load(std::memory_order_relaxed);
        cfg.keyZone.minNote = st.minNote.load(std::memory_order_relaxed);
        cfg.keyZone.maxNote = st.maxNote.load(std::memory_order_relaxed);
        cfg.keyZone.octaveTranspose = st.octaveTranspose.load(std::memory_order_relaxed);

        if (i < kNumInstrumentStrips && instrumentPlugins_[idxU] != nullptr) {
            juce::MemoryBlock block;
            instrumentPlugins_[idxU]->getStateInformation(block);
            cfg.instrumentStateBase64 = config::encodeStateBase64(block);
        }
        for (size_t s = 0; s < static_cast<size_t>(kNumInsertSlots); ++s) {
            if (insertPlugins_[idxU][s] != nullptr) {
                juce::MemoryBlock block;
                insertPlugins_[idxU][s]->getStateInformation(block);
                cfg.insertStatesBase64[s] = config::encodeStateBase64(block);
            }
        }
    }

    for (size_t p = 0; p < static_cast<size_t>(kNumLooperPads); ++p) {
        const int bars = telemetry_.padBars[p].load(std::memory_order_relaxed);
        if (bars > 0) rigConfig_.padLengthBars[p] = bars;
    }

    return rigBankManager_.saveRig(appSettings_.activeRigId, rigConfig_);
}

std::vector<config::RigBankEntry> AudioEngine::listRigs() const {
    return rigBankManager_.listRigs(appSettings_.setlistOrder);
}

bool AudioEngine::switchToRig(const std::string& rigId) {
    if (rigId.empty()) return false;
    if (rigId == appSettings_.activeRigId) return true;

    // 1. Persist current rig & loaded plugin states before switching
    saveCurrentRigToDisk();

    // 2. Load target rig JSON
    RigStateConfig nextRig{};
    if (!rigBankManager_.loadRig(rigId, nextRig)) {
        return false;
    }

    // 3. Unload existing live plugin instances cleanly (audio-thread pointers nulled first)
    for (int i = 0; i < kNumStrips; ++i) {
        const auto idxU = static_cast<size_t>(i);
        pluginEditorWindows_[idxU].reset();
        auto* stripProc = (stripNodes_[idxU] != nullptr)
                              ? dynamic_cast<StripAudioProcessor*>(stripNodes_[idxU]->getProcessor())
                              : nullptr;
        if (i < kNumInstrumentStrips) {
            if (stripProc != nullptr) stripProc->setExternalInstrument(nullptr);
            instrumentPlugins_[idxU].reset();
        }
        for (size_t s = 0; s < static_cast<size_t>(kNumInsertSlots); ++s) {
            if (stripProc != nullptr) stripProc->setExternalInsert(static_cast<int>(s), nullptr);
            insertPlugins_[idxU][s].reset();
        }
    }

    // 4. Swap config, sync atomics & looper clock, restore saved plugins
    rigConfig_ = std::move(nextRig);
    appSettings_.activeRigId = rigId;
    config::saveAppSettingsToFile(appSettings_, settingsFile_);

    syncConfigToAtomics();
    for (int p = 0; p < kNumLooperPads; ++p) {
        looperEngine_.setPadLengthBarsRt(p, rigConfig_.padLengthBars[static_cast<size_t>(p)]);
    }
    looperEngine_.setBpmRt(rigConfig_.bpm);
    looperEngine_.setMetronomeEnabledRt(rigConfig_.metronomeEnabled);
    looperEngine_.setLoopEnabledRt(rigConfig_.loopEnabled);

    restoreSavedPluginsOnBoot();
    juce::Logger::writeToLog("Switched live rig to '" + juce::String(rigConfig_.rigName) + "' [" + juce::String(rigId) + "]");
    if (onStateChanged_) onStateChanged_();
    return true;
}

bool AudioEngine::switchRigByStep(int delta) {
    const std::string nextId = rigBankManager_.getAdjacentRigId(
        appSettings_.activeRigId, delta, appSettings_.setlistOrder);
    if (nextId.empty() || nextId == appSettings_.activeRigId) {
        return false;
    }
    return switchToRig(nextId);
}

std::string AudioEngine::saveRigAs(const std::string& displayName) {
    saveCurrentRigToDisk();
    const std::string newId = rigBankManager_.createRig(displayName, rigConfig_);
    if (!newId.empty()) {
        appSettings_.activeRigId = newId;
        rigConfig_.rigName = displayName.empty() ? newId : displayName;
        config::saveAppSettingsToFile(appSettings_, settingsFile_);
        if (onStateChanged_) onStateChanged_();
    }
    return newId;
}

bool AudioEngine::deleteRig(const std::string& rigId) {
    if (rigId.empty() || rigId == "default_rig") {
        return false;
    }
    if (rigId == appSettings_.activeRigId) {
        switchToRig("default_rig");
    }
    const bool ok = rigBankManager_.deleteRig(rigId);
    if (ok && onStateChanged_) onStateChanged_();
    return ok;
}

bool AudioEngine::addCustomPluginFolder(const std::string& format, const std::string& folderPath) {
    const bool added = (format == "AU")
                           ? config::addCustomPluginFolder(appSettings_.customAuFolders, folderPath)
                           : config::addCustomPluginFolder(appSettings_.customVst3Folders, folderPath);
    if (added) {
        config::saveAppSettingsToFile(appSettings_, settingsFile_);
        scanInstalledPlugins();
    }
    return added;
}

bool AudioEngine::removeCustomPluginFolder(const std::string& format, const std::string& folderPath) {
    const bool removed = (format == "AU")
                             ? config::removeCustomPluginFolder(appSettings_.customAuFolders, folderPath)
                             : config::removeCustomPluginFolder(appSettings_.customVst3Folders, folderPath);
    if (removed) {
        config::saveAppSettingsToFile(appSettings_, settingsFile_);
        scanInstalledPlugins();
    }
    return removed;
}

void AudioEngine::rescanPlugins() {
    scanInstalledPlugins();
}

std::vector<AudioDeviceInventoryItem> AudioEngine::getAudioDeviceInventory() const {
    std::vector<AudioDeviceInventoryItem> items;
    auto* currentDev = deviceManager_.getCurrentAudioDevice();
    const juce::String currentName = currentDev ? currentDev->getName() : juce::String{};

    for (auto* deviceType : deviceManager_.getAvailableDeviceTypes()) {
        const auto outNames = deviceType->getDeviceNames(false);
        const auto inNames = deviceType->getDeviceNames(true);
        for (const auto& name : outNames) {
            AudioDeviceInventoryItem item;
            item.name = name.toStdString();
            item.typeName = deviceType->getTypeName().toStdString();
            item.isActive = (name == currentName);
            if (item.isActive && currentDev != nullptr) {
                item.inputChannels = currentDev->getActiveInputChannels().countNumberOfSetBits();
                item.outputChannels = currentDev->getActiveOutputChannels().countNumberOfSetBits();
            } else {
                item.inputChannels = inNames.contains(name) ? 2 : 0;
                item.outputChannels = 2;
            }
            items.push_back(std::move(item));
        }
    }
    return items;
}

midi::DeviceInventory AudioEngine::getMidiDeviceInventory() const {
    if (keyLabBridge_) {
        return keyLabBridge_->manager().getDeviceInventory();
    }
    return {};
}

void AudioEngine::setMidiProfilePreference(const std::string& profileIdOrAuto) {
    appSettings_.midiProfilePreference = profileIdOrAuto.empty() ? "auto" : profileIdOrAuto;
    config::saveAppSettingsToFile(appSettings_, settingsFile_);
    if (keyLabBridge_) {
        keyLabBridge_->manager().setProfilePreference(appSettings_.midiProfilePreference);
    }
}

void AudioEngine::refreshMidiDevices() {
    if (keyLabBridge_) {
        keyLabBridge_->manager().refreshDevices();
    }
}

void AudioEngine::startMidiLearn(ControlCommandType action, int targetIndex) {
    if (!keyLabBridge_) return;
    midi::MidiLearnAction learnAction = midi::MidiLearnAction::MasterGain;
    midi::MidiLearnMode learnMode = midi::MidiLearnMode::Continuous;
    switch (action) {
        case ControlCommandType::SetStripGain:      learnAction = midi::MidiLearnAction::StripGain; learnMode = midi::MidiLearnMode::Continuous; break;
        case ControlCommandType::SetStripPan:       learnAction = midi::MidiLearnAction::StripPan; learnMode = midi::MidiLearnMode::Continuous; break;
        case ControlCommandType::SetStripMute:      learnAction = midi::MidiLearnAction::StripMute; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetStripSolo:      learnAction = midi::MidiLearnAction::StripSolo; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetStripArmed:     learnAction = midi::MidiLearnAction::StripArm; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetStripMonitoring:learnAction = midi::MidiLearnAction::StripMonitor; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetMasterGain:     learnAction = midi::MidiLearnAction::MasterGain; learnMode = midi::MidiLearnMode::Continuous; break;
        case ControlCommandType::SetMultiLayerMode: learnAction = midi::MidiLearnAction::MultiLayer; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetTransportPlay:  learnAction = midi::MidiLearnAction::TransportPlay; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetTransportStop:  learnAction = midi::MidiLearnAction::TransportStop; learnMode = midi::MidiLearnMode::Momentary; break;
        case ControlCommandType::SetTransportRecord:learnAction = midi::MidiLearnAction::TransportRecord; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetLoopEnabled:    learnAction = midi::MidiLearnAction::TransportLoop; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::SetMetronomeEnabled:learnAction = midi::MidiLearnAction::TransportMetronome; learnMode = midi::MidiLearnMode::Toggle; break;
        case ControlCommandType::TriggerLooperPad:  learnAction = midi::MidiLearnAction::LooperPadTrigger; learnMode = midi::MidiLearnMode::Momentary; break;
        case ControlCommandType::ClearLooperPad:    learnAction = midi::MidiLearnAction::LooperPadClear; learnMode = midi::MidiLearnMode::Momentary; break;
        case ControlCommandType::SelectActiveStrip: learnAction = midi::MidiLearnAction::StripSelect; learnMode = midi::MidiLearnMode::Momentary; break;
        case ControlCommandType::TriggerPanic:      learnAction = midi::MidiLearnAction::Panic; learnMode = midi::MidiLearnMode::Momentary; break;
        case ControlCommandType::SetStripKeyZone:
        case ControlCommandType::SetBpm:
        case ControlCommandType::SetPadLengthBars:
            learnAction = midi::MidiLearnAction::None;
            break;
    }
    keyLabBridge_->manager().getLearnMap().startLearn(learnAction, targetIndex, learnMode);
}

void AudioEngine::cancelMidiLearn() {
    if (keyLabBridge_) {
        keyLabBridge_->manager().getLearnMap().cancelLearn();
    }
}

bool AudioEngine::removeMidiLearnBinding(int index) {
    if (!keyLabBridge_ || index < 0) return false;
    auto& learnMap = keyLabBridge_->manager().getLearnMap();
    const auto mappings = learnMap.getMappings();
    const auto idxU = static_cast<size_t>(index);
    if (idxU >= mappings.size()) return false;
    const bool ok = learnMap.removeMapping(mappings[idxU].id);
    if (ok) {
        appSettings_.midiLearnBindings = learnMap.getMappings();
        config::saveAppSettingsToFile(appSettings_, settingsFile_);
    }
    return ok;
}

void AudioEngine::clearMidiLearnBindings() {
    if (!keyLabBridge_) return;
    keyLabBridge_->manager().getLearnMap().clearAll();
    appSettings_.midiLearnBindings.clear();
    config::saveAppSettingsToFile(appSettings_, settingsFile_);
}

looper::StemExportResult AudioEngine::exportRecordedStems() {
    return looperEngine_.exportActiveStems(recordingsDir_);
}

void AudioEngine::triggerPanic() {
    if (keyLabBridge_) {
        keyLabBridge_->triggerPanic();
    } else {
        ControlCommand cmd{};
        cmd.type = ControlCommandType::TriggerPanic;
        enqueueControlCommand(cmd);
    }
}

std::string AudioEngine::getKeyLabMidiStatus() const {
    return (keyLabBridge_ && keyLabBridge_->isMidiPortConnected())
               ? keyLabBridge_->getConnectedMidiPortName()
               : "Not Connected";
}

std::string AudioEngine::getKeyLabDawStatus() const {
    return (keyLabBridge_ && keyLabBridge_->isDawPortConnected())
               ? keyLabBridge_->getConnectedDawPortName()
               : "Not Connected";
}

std::string AudioEngine::getLastLcdLine1() const {
    return keyLabBridge_ ? keyLabBridge_->getLastLcdLine1() : "SECTOR";
}

std::string AudioEngine::getLastLcdLine2() const {
    return keyLabBridge_ ? keyLabBridge_->getLastLcdLine2() : "WORKSTATION";
}

std::string AudioEngine::getStripDisplayName(int stripIndex) const {
    if (stripIndex < 0 || stripIndex >= kNumStrips) return "Strip";
    return rigConfig_.strips[static_cast<size_t>(stripIndex)].name;
}

} // namespace sector::audio
