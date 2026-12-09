#pragma once

#include "AppSettings.h"
#include "KeyLabBridge.h"
#include "LockFreeFifo.h"
#include "LooperEngine.h"
#include "MidiLogic.h"
#include "RigBankManager.h"
#include "RigConfig.h"
#include "Types.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace sector::audio {

struct DiscoveredPlugin {
    std::string name;
    std::string format;   // "AU" or "VST3"
    std::string filePath; // Full path to .component or .vst3 bundle
};

struct AudioDeviceInventoryItem {
    std::string name;
    std::string typeName;
    int inputChannels = 0;
    int outputChannels = 0;
    bool isActive = false;
};

// Full-Duplex Audio Engine owning:
// - juce::AudioDeviceManager targeting Focusrite Scarlett 2i2 USB (48 kHz, 128 samples, dynamic channels)
// - juce::AudioProcessorGraph hosting 8 strips (6 instrument strips + Mic In 1 + Hi-Z In 2) + Master Bus
// - Real-time lock-free SPSC FIFOs for MIDI and ControlCommand ingestion
// - 16-Pad Hybrid LooperEngine + KeyLab 88 MkII Hardware Bridge
// - Native AudioUnit/VST3 plugin loader + on-demand juce::AudioProcessorEditor windows ("Tweak Sound")
class AudioEngine final : private juce::AudioIODeviceCallback {
public:
    AudioEngine();
    ~AudioEngine() override;

    // Initializes AudioDeviceManager (preferring Focusrite/Scarlett), scans installed AU/VST3 plugins,
    // builds AudioProcessorGraph, loads config/default_rig.json (or default rig), and starts KeyLabBridge.
    bool initialise(const juce::File& projectRootDir);
    void shutdown();

    // Thread-safe enqueue from UI / message thread (lock-free SPSC push)
    bool enqueueControlCommand(const ControlCommand& cmd) noexcept;
    bool enqueueVirtualKeyboardMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept;

    // Non-RT actions (must be called on message thread)
    void applyQuickScene(const std::string& sceneId);
    bool openPluginEditorForStrip(int stripIndex, int insertSlot = -1);
    bool loadPluginIntoStrip(int stripIndex, const std::string& pluginName, int insertSlot = -1, const std::string& preferredFormat = "");
    bool isPluginCurrentlyLoaded(int stripIndex, const std::string& pluginName, int insertSlot = -1) const;
    bool unloadPluginFromStrip(int stripIndex, int insertSlot = -1);
    void setStripDisplayName(int stripIndex, const std::string& newName);
    bool saveCurrentRigToDisk();
    looper::StemExportResult exportRecordedStems();
    void triggerPanic();

    // Multi-Rig / Song Bank switching (message thread)
    std::vector<config::RigBankEntry> listRigs() const;
    std::string getActiveRigId() const { return appSettings_.activeRigId; }
    bool switchToRig(const std::string& rigId);
    bool switchRigByStep(int delta);
    std::string saveRigAs(const std::string& displayName);
    bool deleteRig(const std::string& rigId);

    // Setup: Plugin Folders, Hardware Inventory & MIDI Profiles / Learn (message thread)
    bool addCustomPluginFolder(const std::string& format, const std::string& folderPath);
    bool removeCustomPluginFolder(const std::string& format, const std::string& folderPath);
    void rescanPlugins();
    const config::AppSettings& getAppSettings() const noexcept { return appSettings_; }
    std::vector<AudioDeviceInventoryItem> getAudioDeviceInventory() const;
    midi::DeviceInventory getMidiDeviceInventory() const;
    void setMidiProfilePreference(const std::string& profileIdOrAuto);
    void refreshMidiDevices();
    void startMidiLearn(ControlCommandType action, int targetIndex);
    void cancelMidiLearn();
    bool removeMidiLearnBinding(int index);
    void clearMidiLearnBindings();
    void setStateChangedCallback(std::function<void()> cb) { onStateChanged_ = std::move(cb); }

    // Accessors for UI & diagnostics
    const EngineTelemetry& getTelemetry() const noexcept { return telemetry_; }
    const RigStateConfig& getRigConfig() const noexcept { return rigConfig_; }
    const std::vector<std::string>& getDiscoveredAudioUnits() const noexcept { return discoveredPluginNames_; }
    const std::vector<DiscoveredPlugin>& getDiscoveredPlugins() const noexcept { return discoveredPlugins_; }
    std::string getActiveAudioDeviceName() const { return activeAudioDeviceName_; }
    std::string getKeyLabMidiStatus() const;
    std::string getKeyLabDawStatus() const;
    std::string getLastLcdLine1() const;
    std::string getLastLcdLine2() const;
    std::string getStripDisplayName(int stripIndex) const;

private:
    // juce::AudioIODeviceCallback (STRICTLY REAL-TIME: zero allocations, locks, or I/O)
    void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                          int numInputChannels,
                                          float* const* outputChannelData,
                                          int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

    void scanInstalledPlugins();
    void restoreSavedPluginsOnBoot();
    void buildAudioGraph(double sampleRate, int blockSize);
    void syncConfigToAtomics();
    void drainControlCommandsRt() noexcept;
    void applySingleControlCommandRt(const ControlCommand& cmd) noexcept;
    void updateActiveNoteBitmaskRt(uint8_t status, uint8_t note, uint8_t velocity) noexcept;

    // Internal graph nodes
    class StripAudioProcessor;
    class MasterSumProcessor;
    class PluginEditorWindow;

    juce::File projectRootDir_;
    juce::File configDir_;
    juce::File settingsFile_;
    juce::File defaultRigFile_;
    juce::File recordingsDir_;

    config::AppSettings appSettings_{};
    config::RigBankManager rigBankManager_{};
    std::function<void()> onStateChanged_;

    mutable juce::AudioDeviceManager deviceManager_;
    juce::AudioPluginFormatManager pluginFormatManager_;
    juce::KnownPluginList knownPlugins_;
    std::vector<std::string> discoveredPluginNames_;
    std::vector<DiscoveredPlugin> discoveredPlugins_;

    std::unique_ptr<juce::AudioProcessorGraph> graph_;
    juce::AudioProcessorGraph::Node::Ptr audioInputNode_;
    juce::AudioProcessorGraph::Node::Ptr audioOutputNode_;
    juce::AudioProcessorGraph::Node::Ptr midiInputNode_;
    std::array<juce::AudioProcessorGraph::Node::Ptr, kNumStrips> stripNodes_{};
    std::array<std::unique_ptr<juce::AudioPluginInstance>, kNumInstrumentStrips> instrumentPlugins_{};
    std::array<std::array<std::unique_ptr<juce::AudioPluginInstance>, kNumInsertSlots>, kNumStrips> insertPlugins_{};
    std::array<std::unique_ptr<PluginEditorWindow>, kNumStrips> pluginEditorWindows_{};

    // Pre-allocated audio callback scratch buffers (sized in audioDeviceAboutToStart, NEVER in callback)
    juce::AudioBuffer<float> graphBuffer_;
    juce::AudioBuffer<float> looperCaptureBuffer_;
    juce::AudioBuffer<float> looperOutputBuffer_;
    juce::AudioBuffer<float> lastMasterResampleBuffer_;
    juce::MidiBuffer graphMidiBuffer_;
    std::array<RtMidiEvent, 256> blockMidiEvents_{};
    std::array<RtMidiEvent, looper::LooperEngine::kMaxEmittedMidiPerBlock> looperEmittedMidi_{};

    // Lock-free communication queues
    LockFreeFifo<RtMidiEvent, 1024> keyLabMidiFifo_;
    LockFreeFifo<RtMidiEvent, 256> uiMidiFifo_;
    LockFreeFifo<ControlCommand, 256> keyLabControlFifo_;
    LockFreeFifo<ControlCommand, 256> uiControlFifo_;

    EngineTelemetry telemetry_{};
    RigStateConfig rigConfig_{};
    looper::LooperEngine looperEngine_;
    std::unique_ptr<midi::KeyLabBridge> keyLabBridge_;

    std::atomic<bool> graphReady_{false};
    std::atomic<bool> panicPending_{false};
    std::string activeAudioDeviceName_ = "None";
    double currentSampleRate_ = kDefaultSampleRate;
    int currentBlockSize_ = kDefaultBlockSize;
};

} // namespace sector::audio
