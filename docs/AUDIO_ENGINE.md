# Audio Engine & Application Lifecycle

Key files:
- [src/app/Main.cpp](../src/app/Main.cpp)
- [include/AudioEngine.h](../include/AudioEngine.h)
- [src/audio/AudioEngine.cpp](../src/audio/AudioEngine.cpp)

## Application Entrypoint (`src/app/Main.cpp`)

`SectorWorkstationApplication` (`juce::JUCEApplication`) bootstraps the app:
1. Installs `ConsoleLogger` (`[SectorWorkstation] ...`) as `juce::Logger`.
2. Resolves `projectRoot` from compile definition `SECTOR_PROJECT_ROOT` (falling back to current working directory).
3. Instantiates `sector::audio::AudioEngine` and calls `audioEngine_->initialise(projectRoot)`.
4. Creates `MainWindow` (`juce::DocumentWindow`, native macOS title bar, resize limits `1180x720` to `3840x2160`) owning `sector::ui::MainComponent`.
5. On `shutdown()`, destroys `MainWindow` first, then calls `audioEngine_->shutdown()`.

## Initialization Sequence (`AudioEngine::initialise`)

1. **Directories & Config**:
   - Sets `configDir_ = projectRootDir_/config`, `settingsFile_ = configDir_/settings.json`, `defaultRigFile_ = configDir_/default_rig.json`, `recordingsDir_ = projectRootDir_/recordings`.
   - Loads `AppSettings` from `config/settings.json` (or saves defaults if absent).
   - Configures `RigBankManager` with `configDir_` and ensures `config/default_rig.json` exists.
   - Loads the active rig from `appSettings_.activeRigId` (falling back to `default_rig`, or `config::createDefaultRig()`).
2. **Plugin Formats & Scanning**:
   - Registers `juce::AudioUnitPluginFormat` and `juce::VST3PluginFormat`.
   - Calls `scanInstalledPlugins()` scanning default OS paths plus `appSettings_.customAuFolders` and `appSettings_.customVst3Folders`.
3. **Audio Device Setup (`juce::AudioDeviceManager`)**:
   - Enumerates available CoreAudio devices and prefers devices matching `"Focusrite"` or `"Scarlett"` (falling back to default system device).
   - Opens unified full-duplex audio targeting `48000 Hz` (`kDefaultSampleRate`) and `128` samples (`kDefaultBlockSize`), dynamically adapting to the interface's actual input/output channel count.
   - Registers `AudioEngine` as the `juce::AudioIODeviceCallback`.
4. **Graph & Plugin Restore**:
   - `audioDeviceAboutToStart` pre-allocates `graphBuffer_`, `looperCaptureBuffer_`, `looperOutputBuffer_`, and `lastMasterResampleBuffer_` (never allocated in the audio callback), calls `looperEngine_.prepare(sampleRate, blockSize)`, and builds `juce::AudioProcessorGraph`.
   - `restoreSavedPluginsOnBoot()` instantiates saved AU/VST3 instruments (Strips 0..5) and insert FX (Strips 0..7, slots 0..1) and restores their Base64 `setStateInformation` blobs.
5. **MIDI Controller Bridge**:
   - Instantiates `midi::KeyLabBridge` wired to `telemetry_`, `keyLabMidiFifo_`, `keyLabControlFifo_`, and strip display names.
   - Applies `appSettings_.midiProfilePreference` and `appSettings_.midiLearnBindings`.
   - Registers `HostActionCallback` (`RigPrev`, `RigNext`, `RigSelectDelta`, `RigConfirm`, `Panic`) and `LearnCapturedCallback` (persists learned bindings to `settings.json` and notifies UI).

## `juce::AudioProcessorGraph` Topology

```text
MIDI Input Node ──┬──► Strip 0..5 (StripAudioProcessor: KeyZone + Spillover + Instrument + FX1 + FX2 + Gain/Pan/Mute) ──┐
                  │                                                                                                     ├──► MasterSumProcessor ──► Audio Output Node
Audio In Ch 0 ────┼──► Strip 6 (Mic In: Input Monitoring + FX1 + FX2 + Gain/Pan/Mute) ─────────────────────────────────┤
Audio In Ch 1 ────┴──► Strip 7 (Hi-Z In: Input Monitoring + FX1 + FX2 + Gain/Pan/Mute) ────────────────────────────────┘
```

### `StripAudioProcessor`
- **Instrument Strips (0..5)**:
  - Filters incoming MIDI by `minNote` / `maxNote`, applies `octaveTranspose` and `VelocityCurve` via `midi::filterAndTransformNote`.
  - Tracks `midi::SustainSpilloverTracker`: when a strip is disarmed while keys or `CC64` sustain are held, new Note-On events are blocked while Note-Offs and `CC64 < 64` release pass through so notes decay naturally without hanging.
  - Feeds filtered MIDI into `instrumentPlugins_[stripIndex]`.
  - Processes the resulting stereo audio serially through `insertPlugins_[stripIndex][0]` and `insertPlugins_[stripIndex][1]` (if loaded).
  - Applies strip gain, constant-power/linear pan, mute/solo logic, and updates `StripRuntimeTelemetry` peak meters and `activeVoiceCount`.
- **Audio Input Strips (6..7)**:
  - Strip 6 receives Focusrite Input Channel 0 (Mic); Strip 7 receives Focusrite Input Channel 1 (Guitar/Bass Hi-Z).
  - When `inputMonitoring` is enabled (or soloed/armed for monitoring), routes mono input to stereo through `insertPlugins_[stripIndex][0]` and `insertPlugins_[stripIndex][1]`, then gain/pan/mute to Master Bus.

### `MasterSumProcessor`
- Sums all 8 strip outputs, applies `masterGain`, mixes in `looperOutputBuffer_` (audio looper playback + metronome click), and publishes `masterPeakLeft` / `masterPeakRight` to `EngineTelemetry`.

## Real-Time Audio Callback (`audioDeviceIOCallbackWithContext`)

Each audio block executes in strict deterministic order:
1. Drain `keyLabControlFifo_` and `uiControlFifo_` into `applySingleControlCommandRt(...)`, updating `EngineTelemetry` atomics or calling `LooperEngine::*Rt` methods.
2. Drain `keyLabMidiFifo_` and `uiMidiFifo_` into pre-allocated `blockMidiEvents_` (up to 256 events/block).
   - Update `activeNotesMask` bitmask (`EngineTelemetry`) for UI keyboard highlighting.
3. Prepare `looperCaptureBuffer_` (from Focusrite inputs or `lastMasterResampleBuffer_` if resampling) and run `looperEngine_.processBlock(...)`.
   - Emits `looperEmittedMidi_` events tagged with `targetStrip` (`0..5`) so each MIDI loop pad plays back through the strip that recorded it.
4. Populate `graphMidiBuffer_` from live MIDI + looper-emitted MIDI, run `graph_->processBlock(graphBuffer_, graphMidiBuffer_)`, mix `looperOutputBuffer_`, and copy to `outputChannelData`.

## Plugin Management & Multi-Rig Switching (Message Thread)

- **Plugin Loading (`loadPluginIntoStrip` / `unloadPluginFromStrip`)**:
  - `insertSlot == -1` targets the strip's instrument slot (`0..5` only); `insertSlot == 0` or `1` targets FX insert slot 1 or 2 on any strip (`0..7`).
  - Suspends/updates graph connections safely on the Message Thread, captures state via `getStateInformation`, and saves to `rigConfig_`.
- **Native Plugin Windows (`openPluginEditorForStrip`)**:
  - Opens an on-demand `PluginEditorWindow` (`juce::DocumentWindow`) hosting `createEditorIfNeeded()` for the instrument or FX insert plugin.
- **Multi-Rig Switching (`switchToRig`, `switchRigByStep`, `saveRigAs`, `deleteRig`)**:
  - Persists the current rig state (including fresh Base64 plugin blobs), loads the target rig from `RigBankManager`, syncs atomics, restores plugins, updates `appSettings_.activeRigId` in `config/settings.json`, and fires `onStateChanged_`.
- **Custom Plugin Folders (`addCustomPluginFolder`, `removeCustomPluginFolder`, `rescanPlugins`)**:
  - Updates `appSettings_.customAuFolders` / `customVst3Folders`, saves `settings.json`, re-runs `scanInstalledPlugins()`, and updates `discoveredPlugins_`.
