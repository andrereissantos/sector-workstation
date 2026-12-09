#include "WebUiBridge.h"
#include "UiAssetsBinaryData.h"

#include <optional>
#include <string>
#include <vector>

namespace sector::ui {

namespace {

std::optional<juce::WebBrowserComponent::Resource> serveEmbeddedUiResource(const juce::String& urlPath) {
    juce::String cleanPath = urlPath;
    if (cleanPath.isEmpty() || cleanPath == "/") {
        cleanPath = "/index.html";
    }
    if (cleanPath.startsWithChar('/')) {
        cleanPath = cleanPath.substring(1);
    }

    const void* data = nullptr;
    int size = 0;
    juce::String mime = "application/octet-stream";

    if (cleanPath == "index.html") {
        data = SectorUiAssets::index_html;
        size = SectorUiAssets::index_htmlSize;
        mime = "text/html; charset=utf-8";
    } else if (cleanPath == "styles.css") {
        data = SectorUiAssets::styles_css;
        size = SectorUiAssets::styles_cssSize;
        mime = "text/css; charset=utf-8";
    } else if (cleanPath == "app.js") {
        data = SectorUiAssets::app_js;
        size = SectorUiAssets::app_jsSize;
        mime = "application/javascript; charset=utf-8";
    } else {
        return std::nullopt;
    }

    const auto* bytePtr = static_cast<const std::byte*>(data);
    juce::WebBrowserComponent::Resource res;
    res.data.assign(bytePtr, bytePtr + size);
    res.mimeType = mime;
    return res;
}

const char* padStateToString(PadState state) noexcept {
    switch (state) {
        case PadState::Empty:       return "empty";
        case PadState::CountIn:     return "count_in";
        case PadState::Recording:   return "recording";
        case PadState::Playing:     return "playing";
        case PadState::Overdubbing: return "overdubbing";
        case PadState::Muted:       return "muted";
    }
    return "empty";
}

} // namespace

MainComponent::MainComponent(audio::AudioEngine& engine)
    : engine_(engine) {
    setSize(1440, 900);

    auto options = juce::WebBrowserComponent::Options{}
        .withBackend(juce::WebBrowserComponent::Options::Backend::defaultBackend)
        .withNativeIntegrationEnabled()
        .withResourceProvider(
            [](const juce::String& url) { return serveEmbeddedUiResource(url); },
            juce::URL{juce::WebBrowserComponent::getResourceProviderRoot()}.getOrigin())
        .withEventListener("sectorAction", [this](const juce::var& payload) {
            if (!payload.isObject()) return;
            const auto action = payload.getProperty("action", "").toString();

            if (action == "requestInit") {
                webView_->emitEventIfBrowserIsVisible("sectorState", buildTelemetryJsonObject());
                webView_->emitEventIfBrowserIsVisible("sectorPlugins", buildAvailablePluginsJsonObject());
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "requestPlugins") {
                webView_->emitEventIfBrowserIsVisible("sectorPlugins", buildAvailablePluginsJsonObject());
            } else if (action == "requestSetup") {
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "switchRig") {
                const auto rigId = payload.getProperty("rigId", "").toString().toStdString();
                if (engine_.switchToRig(rigId)) {
                    emitSetupAndState();
                }
            } else if (action == "stepRig") {
                const int delta = static_cast<int>(payload.getProperty("delta", 1));
                if (engine_.switchRigByStep(delta)) {
                    emitSetupAndState();
                }
            } else if (action == "saveRigAs") {
                const auto name = payload.getProperty("name", "").toString().trim().toStdString();
                if (!name.empty()) {
                    engine_.saveRigAs(name);
                    emitSetupAndState();
                }
            } else if (action == "deleteRig") {
                const auto rigId = payload.getProperty("rigId", "").toString().toStdString();
                if (engine_.deleteRig(rigId)) {
                    emitSetupAndState();
                }
            } else if (action == "addPluginFolder") {
                const auto fmt = payload.getProperty("format", "VST3").toString().toStdString();
                const auto path = payload.getProperty("path", "").toString().toStdString();
                if (engine_.addCustomPluginFolder(fmt, path)) {
                    webView_->emitEventIfBrowserIsVisible("sectorPlugins", buildAvailablePluginsJsonObject());
                    webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
                }
            } else if (action == "removePluginFolder") {
                const auto fmt = payload.getProperty("format", "VST3").toString().toStdString();
                const auto path = payload.getProperty("path", "").toString().toStdString();
                if (engine_.removeCustomPluginFolder(fmt, path)) {
                    webView_->emitEventIfBrowserIsVisible("sectorPlugins", buildAvailablePluginsJsonObject());
                    webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
                }
            } else if (action == "rescanPlugins") {
                engine_.rescanPlugins();
                webView_->emitEventIfBrowserIsVisible("sectorPlugins", buildAvailablePluginsJsonObject());
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "setMidiProfile") {
                const auto prof = payload.getProperty("profileId", "auto").toString().toStdString();
                engine_.setMidiProfilePreference(prof);
                emitSetupAndState();
            } else if (action == "refreshMidiDevices") {
                engine_.refreshMidiDevices();
                emitSetupAndState();
            } else if (action == "startMidiLearn") {
                const int actInt = static_cast<int>(payload.getProperty("targetAction", 0));
                const int targetIdx = static_cast<int>(payload.getProperty("targetIndex", 0));
                engine_.startMidiLearn(static_cast<ControlCommandType>(actInt), targetIdx);
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "cancelMidiLearn") {
                engine_.cancelMidiLearn();
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "removeMidiLearn") {
                const int idx = static_cast<int>(payload.getProperty("index", -1));
                engine_.removeMidiLearnBinding(idx);
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "clearMidiLearn") {
                engine_.clearMidiLearnBindings();
                webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
            } else if (action == "assignStripPlugin") {
                const int strip = static_cast<int>(payload.getProperty("strip", 0));
                const int slot = static_cast<int>(payload.getProperty("insertSlot", -1));
                const auto pluginName = payload.getProperty("pluginName", "").toString().toStdString();
                const auto format = payload.getProperty("format", "").toString().toStdString();
                const bool openEditor = static_cast<bool>(payload.getProperty("openEditor", false));
                const bool autoSave = static_cast<bool>(payload.getProperty("autoSave", true));

                bool ok = false;
                if (pluginName.empty()) {
                    ok = engine_.unloadPluginFromStrip(strip, slot);
                } else if (openEditor && engine_.isPluginCurrentlyLoaded(strip, pluginName, slot)) {
                    ok = engine_.openPluginEditorForStrip(strip, slot);
                } else {
                    ok = engine_.loadPluginIntoStrip(strip, pluginName, slot, format);
                    if (ok && openEditor) {
                        engine_.openPluginEditorForStrip(strip, slot);
                    }
                }
                if (ok && autoSave) {
                    engine_.saveCurrentRigToDisk();
                }

                auto stateObj = buildTelemetryJsonObject();
                if (auto* dyn = stateObj.getDynamicObject()) {
                    const juce::String msg = pluginName.empty()
                        ? ("Cleared Strip " + juce::String(strip + 1) + " to built-in engine & saved rig")
                        : (ok ? ("Mapped Strip " + juce::String(strip + 1) + " -> " + juce::String(pluginName) + " (saved)")
                              : ("Could not load plugin: " + juce::String(pluginName)));
                    dyn->setProperty("statusBanner", msg);
                }
                webView_->emitEventIfBrowserIsVisible("sectorState", stateObj);
            } else if (action == "renameStrip") {
                const int strip = static_cast<int>(payload.getProperty("strip", 0));
                const auto name = payload.getProperty("name", "").toString().trim().toStdString();
                if (!name.empty()) {
                    engine_.setStripDisplayName(strip, name);
                    engine_.saveCurrentRigToDisk();
                    webView_->emitEventIfBrowserIsVisible("sectorState", buildTelemetryJsonObject());
                }
            } else if (action == "setStripGain") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripGain;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 0));
                cmd.floatValue = static_cast<float>(payload.getProperty("value", 0.8));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setStripPan") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripPan;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 0));
                cmd.floatValue = static_cast<float>(payload.getProperty("value", 0.0));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setStripMute") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripMute;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 0));
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", false));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setStripSolo") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripSolo;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 0));
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", false));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setStripArmed") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripArmed;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 0));
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", true));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setStripMonitoring") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripMonitoring;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 6));
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", false));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setStripKeyZone") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetStripKeyZone;
                cmd.targetIndex = static_cast<int>(payload.getProperty("strip", 0));
                cmd.intValue = static_cast<int>(payload.getProperty("minNote", 21));
                cmd.intValue2 = static_cast<int>(payload.getProperty("maxNote", 108));
                cmd.intValue3 = static_cast<int>(payload.getProperty("octaveTranspose", 0));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "openPluginEditor") {
                const int strip = static_cast<int>(payload.getProperty("strip", 0));
                const int slot = static_cast<int>(payload.getProperty("insertSlot", -1));
                engine_.openPluginEditorForStrip(strip, slot);
            } else if (action == "setMasterGain") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetMasterGain;
                cmd.floatValue = static_cast<float>(payload.getProperty("value", 0.85));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setBpm") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetBpm;
                cmd.floatValue = static_cast<float>(payload.getProperty("value", 120.0));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setMetronome") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetMetronomeEnabled;
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", false));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setMultiLayer") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetMultiLayerMode;
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", false));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setLoopEnabled") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetLoopEnabled;
                cmd.boolValue = static_cast<bool>(payload.getProperty("value", true));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "transportPlay") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetTransportPlay;
                cmd.boolValue = !engine_.getTelemetry().isPlaying.load(std::memory_order_relaxed);
                engine_.enqueueControlCommand(cmd);
            } else if (action == "transportStop") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetTransportStop;
                engine_.enqueueControlCommand(cmd);
            } else if (action == "transportRecord") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetTransportRecord;
                cmd.boolValue = !engine_.getTelemetry().isRecording.load(std::memory_order_relaxed);
                engine_.enqueueControlCommand(cmd);
            } else if (action == "panic") {
                engine_.triggerPanic();
            } else if (action == "applyQuickScene") {
                const auto sceneId = payload.getProperty("sceneId", "grand_piano").toString().toStdString();
                engine_.applyQuickScene(sceneId);
                webView_->emitEventIfBrowserIsVisible("sectorState", buildTelemetryJsonObject());
            } else if (action == "triggerPad") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::TriggerLooperPad;
                cmd.targetIndex = static_cast<int>(payload.getProperty("pad", 0));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "clearPad") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::ClearLooperPad;
                cmd.targetIndex = static_cast<int>(payload.getProperty("pad", 0));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "setPadBars") {
                ControlCommand cmd{};
                cmd.type = ControlCommandType::SetPadLengthBars;
                cmd.targetIndex = static_cast<int>(payload.getProperty("pad", -1));
                cmd.intValue = static_cast<int>(payload.getProperty("bars", 4));
                engine_.enqueueControlCommand(cmd);
            } else if (action == "virtualKey") {
                const int note = std::clamp(static_cast<int>(payload.getProperty("note", 60)), 0, 127);
                const int vel = std::clamp(static_cast<int>(payload.getProperty("velocity", 105)), 0, 127);
                const bool isOn = static_cast<bool>(payload.getProperty("isNoteOn", true));
                const uint8_t status = isOn ? 0x90 : 0x80;
                engine_.enqueueVirtualKeyboardMidi(status, static_cast<uint8_t>(note), static_cast<uint8_t>(isOn ? vel : 0));
            } else if (action == "saveRig") {
                const bool ok = engine_.saveCurrentRigToDisk();
                auto stateObj = buildTelemetryJsonObject();
                if (auto* dyn = stateObj.getDynamicObject()) {
                    dyn->setProperty("statusBanner", ok ? "Saved rig to config/default_rig.json" : "Failed to save rig");
                }
                webView_->emitEventIfBrowserIsVisible("sectorState", stateObj);
            } else if (action == "exportStems") {
                const auto res = engine_.exportRecordedStems();
                auto stateObj = buildTelemetryJsonObject();
                if (auto* dyn = stateObj.getDynamicObject()) {
                    const juce::String msg = res.success
                        ? ("Exported " + juce::String(res.wavFilesWritten) + " WAV + " + juce::String(res.midiFilesWritten) + " MIDI stems")
                        : juce::String(res.errorMessage);
                    dyn->setProperty("statusBanner", msg);
                }
                webView_->emitEventIfBrowserIsVisible("sectorState", stateObj);
            }
        });

    webView_ = std::make_unique<juce::WebBrowserComponent>(options);
    addAndMakeVisible(*webView_);
    webView_->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());

    engine_.setStateChangedCallback([this]() {
        juce::MessageManager::callAsync([this]() {
            if (webView_ != nullptr) {
                emitSetupAndState();
            }
        });
    });

    startTimerHz(30);
}

MainComponent::~MainComponent() {
    engine_.setStateChangedCallback(nullptr);
    stopTimer();
    webView_.reset();
}

void MainComponent::emitSetupAndState() {
    if (webView_ == nullptr) return;
    webView_->emitEventIfBrowserIsVisible("sectorState", buildTelemetryJsonObject());
    webView_->emitEventIfBrowserIsVisible("sectorSetup", buildSetupJsonObject());
}

void MainComponent::resized() {
    if (webView_) {
        webView_->setBounds(getLocalBounds());
    }
}

void MainComponent::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xff0f1117));
}

void MainComponent::timerCallback() {
    ++uiTickCount_;
    if (webView_ != nullptr) {
        webView_->emitEventIfBrowserIsVisible("sectorState", buildTelemetryJsonObject());
    }
}

juce::var MainComponent::buildTelemetryJsonObject() const {
    const auto& t = engine_.getTelemetry();
    const auto& cfg = engine_.getRigConfig();

    auto* root = new juce::DynamicObject();
    root->setProperty("rigName", juce::String(cfg.rigName));
    root->setProperty("activeRigId", juce::String(engine_.getActiveRigId()));
    root->setProperty("audioDevice", juce::String(engine_.getActiveAudioDeviceName()));

    juce::Array<juce::var> rigListArr;
    for (const auto& r : engine_.listRigs()) {
        auto* rObj = new juce::DynamicObject();
        rObj->setProperty("id", juce::String(r.id));
        rObj->setProperty("rigName", juce::String(r.rigName));
        rObj->setProperty("bpm", r.bpm);
        rObj->setProperty("bankNumber", r.bankNumber);
        rObj->setProperty("isDefault", r.isDefault);
        rigListArr.add(juce::var(rObj));
    }
    root->setProperty("rigBanks", rigListArr);
    root->setProperty("midiPort", juce::String(engine_.getKeyLabMidiStatus()));
    root->setProperty("dawPort", juce::String(engine_.getKeyLabDawStatus()));
    root->setProperty("lcdLine1", juce::String(engine_.getLastLcdLine1()));
    root->setProperty("lcdLine2", juce::String(engine_.getLastLcdLine2()));
    root->setProperty("bpm", t.bpm.load(std::memory_order_relaxed));
    root->setProperty("beatsPerBar", t.beatsPerBar.load(std::memory_order_relaxed));
    root->setProperty("currentBar", t.currentBar.load(std::memory_order_relaxed));
    root->setProperty("currentBeat", t.currentBeat.load(std::memory_order_relaxed));
    root->setProperty("beatPhase", t.beatPhase.load(std::memory_order_relaxed));
    root->setProperty("isPlaying", t.isPlaying.load(std::memory_order_relaxed));
    root->setProperty("isRecording", t.isRecording.load(std::memory_order_relaxed));
    root->setProperty("loopEnabled", t.loopEnabled.load(std::memory_order_relaxed));
    root->setProperty("metronomeEnabled", t.metronomeEnabled.load(std::memory_order_relaxed));
    root->setProperty("multiLayerMode", t.multiLayerMode.load(std::memory_order_relaxed));
    root->setProperty("activeStripIndex", t.activeStripIndex.load(std::memory_order_relaxed));
    root->setProperty("masterGain", t.masterGain.load(std::memory_order_relaxed));
    root->setProperty("masterPeakL", t.masterPeakLeft.load(std::memory_order_relaxed));
    root->setProperty("masterPeakR", t.masterPeakRight.load(std::memory_order_relaxed));

    // Active 88-key notes array
    juce::Array<juce::var> activeNotes;
    const uint64_t lo = t.activeNotesLow.load(std::memory_order_relaxed);
    const uint64_t hi = t.activeNotesHigh.load(std::memory_order_relaxed);
    for (int n = 21; n <= 108; ++n) {
        const bool down = (n < 64) ? (((lo >> n) & 1ULL) != 0) : (((hi >> (n - 64)) & 1ULL) != 0);
        if (down) activeNotes.add(n);
    }
    root->setProperty("activeNotes", activeNotes);

    // 8 Channel Strips
    juce::Array<juce::var> stripsArr;
    for (int i = 0; i < kNumStrips; ++i) {
        const auto idx = static_cast<size_t>(i);
        const auto& sCfg = cfg.strips[idx];
        const auto& st = t.strips[idx];
        auto* sObj = new juce::DynamicObject();
        sObj->setProperty("index", i);
        sObj->setProperty("name", juce::String(sCfg.name));
        sObj->setProperty("icon", juce::String(sCfg.icon));
        sObj->setProperty("colorHex", juce::String(sCfg.colorHex.empty() ? kStripHexColors[idx] : sCfg.colorHex.c_str()));
        sObj->setProperty("type", sCfg.type == StripType::Instrument ? "instrument" : (sCfg.type == StripType::MicInput ? "mic" : "hiz"));
        sObj->setProperty("pluginName", juce::String(sCfg.type == StripType::Instrument ? sCfg.instrumentPlugin : sCfg.insertPlugins[0]));
        sObj->setProperty("insert1", juce::String(sCfg.insertPlugins[0]));
        sObj->setProperty("insert2", juce::String(sCfg.insertPlugins[1]));
        sObj->setProperty("gain", st.gain.load(std::memory_order_relaxed));
        sObj->setProperty("pan", st.pan.load(std::memory_order_relaxed));
        sObj->setProperty("peakL", st.peakLeft.load(std::memory_order_relaxed));
        sObj->setProperty("peakR", st.peakRight.load(std::memory_order_relaxed));
        sObj->setProperty("muted", st.muted.load(std::memory_order_relaxed));
        sObj->setProperty("soloed", st.soloed.load(std::memory_order_relaxed));
        sObj->setProperty("armed", st.armed.load(std::memory_order_relaxed));
        sObj->setProperty("monitoring", st.inputMonitoring.load(std::memory_order_relaxed));
        sObj->setProperty("minNote", st.minNote.load(std::memory_order_relaxed));
        sObj->setProperty("maxNote", st.maxNote.load(std::memory_order_relaxed));
        sObj->setProperty("octaveTranspose", st.octaveTranspose.load(std::memory_order_relaxed));
        sObj->setProperty("activeVoices", st.activeVoiceCount.load(std::memory_order_relaxed));
        stripsArr.add(juce::var(sObj));
    }
    root->setProperty("strips", stripsArr);

    // 16 Hybrid Looper Pads
    juce::Array<juce::var> padsArr;
    for (int p = 0; p < kNumLooperPads; ++p) {
        const auto pIdx = static_cast<size_t>(p);
        auto* pObj = new juce::DynamicObject();
        pObj->setProperty("index", p);
        pObj->setProperty("kind", p < kNumMidiLooperPads ? "midi" : "audio");
        pObj->setProperty("state", juce::String(padStateToString(static_cast<PadState>(t.padStates[pIdx].load(std::memory_order_relaxed)))));
        pObj->setProperty("progress", t.padProgress[pIdx].load(std::memory_order_relaxed));
        pObj->setProperty("bars", t.padBars[pIdx].load(std::memory_order_relaxed));
        pObj->setProperty("ownerStrip", t.padOwnerStrip[pIdx].load(std::memory_order_relaxed));
        padsArr.add(juce::var(pObj));
    }
    root->setProperty("pads", padsArr);

    return juce::var(root);
}

juce::var MainComponent::buildInitialConfigJsonObject() const {
    return buildTelemetryJsonObject();
}

juce::var MainComponent::buildAvailablePluginsJsonObject() const {
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> list;
    for (const auto& p : engine_.getDiscoveredPlugins()) {
        auto* item = new juce::DynamicObject();
        item->setProperty("name", juce::String(p.name));
        item->setProperty("format", juce::String(p.format));
        list.add(juce::var(item));
    }
    root->setProperty("plugins", list);
    return juce::var(root);
}

juce::var MainComponent::buildSetupJsonObject() const {
    auto* root = new juce::DynamicObject();
    const auto& settings = engine_.getAppSettings();
    const auto midiInv = engine_.getMidiDeviceInventory();

    // Audio Devices
    juce::Array<juce::var> audioArr;
    for (const auto& dev : engine_.getAudioDeviceInventory()) {
        auto* dObj = new juce::DynamicObject();
        dObj->setProperty("name", juce::String(dev.name));
        dObj->setProperty("typeName", juce::String(dev.typeName));
        dObj->setProperty("inputChannels", dev.inputChannels);
        dObj->setProperty("outputChannels", dev.outputChannels);
        dObj->setProperty("isActive", dev.isActive);
        audioArr.add(juce::var(dObj));
    }
    root->setProperty("audioDevices", audioArr);
    root->setProperty("sampleRate", engine_.getTelemetry().sampleRate.load(std::memory_order_relaxed));
    root->setProperty("blockSize", engine_.getTelemetry().blockSize.load(std::memory_order_relaxed));

    // MIDI Inputs, Outputs & Controller Profiles
    juce::Array<juce::var> midiInArr;
    for (const auto& p : midiInv.midiInputs) {
        auto* pObj = new juce::DynamicObject();
        pObj->setProperty("name", juce::String(p.name));
        pObj->setProperty("isOpen", p.isOpen);
        pObj->setProperty("isDawPort", p.isDawPort);
        pObj->setProperty("matchedProfileId", juce::String(p.matchedProfileId));
        midiInArr.add(juce::var(pObj));
    }
    root->setProperty("midiInputs", midiInArr);

    juce::Array<juce::var> midiOutArr;
    for (const auto& p : midiInv.midiOutputs) {
        auto* pObj = new juce::DynamicObject();
        pObj->setProperty("name", juce::String(p.name));
        pObj->setProperty("isOpen", p.isOpen);
        pObj->setProperty("isDawPort", p.isDawPort);
        midiOutArr.add(juce::var(pObj));
    }
    root->setProperty("midiOutputs", midiOutArr);

    root->setProperty("activeProfileId", juce::String(midiInv.activeProfileId));
    root->setProperty("activeProfileDisplayName", juce::String(midiInv.activeProfileDisplayName));
    root->setProperty("profilePreference", juce::String(midiInv.profilePreference));

    juce::Array<juce::var> profilesArr;
    for (const auto& prof : midiInv.availableProfiles) {
        auto* profObj = new juce::DynamicObject();
        profObj->setProperty("id", juce::String(prof.id));
        profObj->setProperty("displayName", juce::String(prof.displayName));
        profilesArr.add(juce::var(profObj));
    }
    root->setProperty("availableProfiles", profilesArr);

    // Plugin Folders (Default + Editable Custom AU/VST3)
    const juce::File homeDir = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    juce::Array<juce::var> defaultFolders;
    defaultFolders.add("/Library/Audio/Plug-Ins/Components (AU)");
    defaultFolders.add(homeDir.getChildFile("Library/Audio/Plug-Ins/Components").getFullPathName() + " (AU)");
    defaultFolders.add("/Library/Audio/Plug-Ins/VST3 (VST3)");
    defaultFolders.add(homeDir.getChildFile("Library/Audio/Plug-Ins/VST3").getFullPathName() + " (VST3)");
    root->setProperty("defaultPluginFolders", defaultFolders);

    juce::Array<juce::var> customAu;
    for (const auto& f : settings.customAuFolders) customAu.add(juce::String(f));
    root->setProperty("customAuFolders", customAu);

    juce::Array<juce::var> customVst3;
    for (const auto& f : settings.customVst3Folders) customVst3.add(juce::String(f));
    root->setProperty("customVst3Folders", customVst3);

    int auCount = 0;
    int vst3Count = 0;
    for (const auto& p : engine_.getDiscoveredPlugins()) {
        if (p.format == "AU") ++auCount;
        else if (p.format == "VST3") ++vst3Count;
    }
    root->setProperty("auPluginCount", auCount);
    root->setProperty("vst3PluginCount", vst3Count);

    // Rig Banks
    root->setProperty("activeRigId", juce::String(engine_.getActiveRigId()));
    juce::Array<juce::var> rigsArr;
    for (const auto& r : engine_.listRigs()) {
        auto* rObj = new juce::DynamicObject();
        rObj->setProperty("id", juce::String(r.id));
        rObj->setProperty("rigName", juce::String(r.rigName));
        rObj->setProperty("bpm", r.bpm);
        rObj->setProperty("bankNumber", r.bankNumber);
        rObj->setProperty("filePath", juce::String(r.filePath));
        rObj->setProperty("isDefault", r.isDefault);
        rigsArr.add(juce::var(rObj));
    }
    root->setProperty("rigBanks", rigsArr);

    // MIDI Learn Bindings
    juce::Array<juce::var> learnArr;
    for (const auto& b : settings.midiLearnBindings) {
        auto* bObj = new juce::DynamicObject();
        bObj->setProperty("id", juce::String(b.id));
        bObj->setProperty("action", juce::String(b.action));
        bObj->setProperty("targetIndex", b.targetIndex);
        bObj->setProperty("channel", b.channel);
        bObj->setProperty("msgType", juce::String(b.msgType));
        bObj->setProperty("data1", b.data1);
        bObj->setProperty("mode", juce::String(b.mode));
        bObj->setProperty("label", juce::String(b.label));
        learnArr.add(juce::var(bObj));
    }
    root->setProperty("midiLearnBindings", learnArr);

    return juce::var(root);
}

} // namespace sector::ui
