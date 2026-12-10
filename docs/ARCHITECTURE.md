# System Architecture

**Sector Workstation** is a real-time macOS live performance host built with C++20 and JUCE 8 (`8.0.11`). It combines 6 virtual instrument strips, 2 live hardware audio input strips (Mic + Hi-Z Guitar/Bass), 2 serial AU/VST3 FX insert slots per strip, a 16-pad synchronized hybrid MIDI/Audio looper, multi-rig song bank switching, and a hardware-synced WKWebView touchscreen UI.

## Repository Layout

```text
sector-workstation/
├── CMakeLists.txt              # Build targets: SectorWorkstation, SectorSmokeTest, SectorIntegrationTest
├── AGENTS.md                   # Quick orientation & hard engineering rules for AI agents
├── README.md                   # User-facing setup, prerequisites & usage guide
├── SPEC.md                     # Original project specification
├── assets/icon.png             # App bundle icon
├── config/
│   ├── settings.json           # AppSettings (custom AU/VST3 folders, MIDI profile, active rig, MIDI Learn)
│   ├── default_rig.json        # Default 8-strip rig state + Base64 plugin blobs
│   └── rigs/*.json             # Additional song bank rigs managed by RigBankManager
├── docs/                       # Subsystem architecture & reference documentation
├── include/                    # Public C++20 headers & core types
├── src/
│   ├── app/Main.cpp            # JUCEApplication & MainWindow entrypoint
│   ├── audio/AudioEngine.cpp   # AudioDeviceManager, AudioProcessorGraph, plugin host, RT callback
│   ├── config/                 # RigConfig, RigBankManager, AppSettings JSON persistence
│   ├── looper/LooperEngine.cpp # Master clock, 16-pad hybrid looper, 24-bit WAV & .mid exporter
│   ├── midi/                   # MidiControllerManager, profiles, MidiLearnMap, MidiLogic, KeyLabBridge
│   └── ui/WebUiBridge.cpp      # WKWebView host, native JS<->C++ bridge, 30 Hz telemetry push
├── tests/
│   ├── core_logic_test.cpp     # Pure deterministic smoke test (SectorSmokeTest)
│   ├── integration_test.cpp    # Headless JUCE integration tests (SectorIntegrationTest)
│   └── e2e/                    # E2E probe & CDP UI verification scripts
└── ui/                         # Embedded HTML/CSS/JS workstation frontend (BinaryData)
```

## Threading Model & Lock-Free Data Flow

Sector Workstation separates real-time audio processing from hardware MIDI callbacks, UI rendering, and disk/plugin management across four thread contexts:

```mermaid
flowchart LR
    CoreMIDI["CoreMIDI Input Thread(s)"] -->|"Per-slot LockFreeFifo (SPSC)"| RelayOrRT["Audio RT Thread / LegacyRelay"]
    WebView["WKWebView / Message Thread"] -->|"uiMidiFifo_ & uiControlFifo_ (SPSC)"| AudioRT["AudioEngine RT Callback"]
    KeyLab["KeyLabBridge 30 Hz Timer (Message Thread)"] -->|"Reads std::atomic telemetry"| SysExOut["CoreMIDI Output (LCD & RGB LEDs)"]
    AudioRT -->|"Updates std::atomic"| Telemetry["EngineTelemetry"]
    Telemetry -->|"30 Hz poll"| WebView
    AudioRT -->|"Audio + MIDI"| Looper["LooperEngine (RT processBlock)"]
    AudioRT -->|"MIDI + Audio"| Graph["AudioProcessorGraph (8 Strips -> Master)"]
```

### Thread Responsibilities

1. **Real-Time Audio Thread (`AudioEngine::audioDeviceIOCallbackWithContext`)**
   - Runs at `48000 Hz` / `128` samples (~2.67 ms per block) when available on the audio device.
   - Drains `keyLabMidiFifo_`, `uiMidiFifo_`, `keyLabControlFifo_`, and `uiControlFifo_` (`LockFreeFifo` backed by `juce::AbstractFifo`).
   - Runs `LooperEngine::processBlock(...)` for sample-accurate clock advancement, MIDI/audio loop capture, and playback.
   - Routes live + looper MIDI and Focusrite inputs through `juce::AudioProcessorGraph` (`StripAudioProcessor` nodes 0..7 -> `MasterSumProcessor`).
   - Publishes meter peaks, musical bar/beat position, transport flags, active note bitmasks, and pad states into `EngineTelemetry` (`std::atomic` fields).
   - **Strictly zero allocations, locks, or I/O.**

2. **CoreMIDI Input Thread(s) (`MidiControllerManager::handleIncomingMidiMessage`)**
   - One callback per open input port slot (`kMaxInputPorts = 8`).
   - Calls `MidiControllerProfile::decodeMidiMessage(...)` (no allocations/locks) and pushes `RtMidiEvent`, `ControlCommand`, `HostActionItem`, and `CapturedMidiEvent` into that slot's dedicated SPSC `LockFreeFifo`s.
   - Triggers `juce::AsyncUpdater` (`triggerAsyncUpdate()`) when host actions (such as rig bank stepping) or MIDI Learn captures occur so the Message Thread can handle them safely.

3. **Message Thread (JUCE Event Loop)**
   - Owns `MainWindow`, `MainComponent` (`WebUiBridge`), `AudioDeviceManager` lifecycle, `AudioProcessorGraph` topology mutations, AU/VST3 plugin scanning/instantiation, `PluginEditorWindow`s, `RigBankManager` / `AppSettings` JSON I/O, and `LooperEngine::exportActiveStems`.
   - `MainComponent::timerCallback()` runs at **30 Hz** (every ~33 ms) to push `sectorState` JSON events to WKWebView.
   - `MidiControllerManager::timerCallback()` runs at **30 Hz** to diff `EngineTelemetry` and send dirty-flagged SysEx LCD and RGB LED updates (paced at 2 LED messages per tick to avoid KeyLab USB MIDI buffer saturation).

4. **Legacy Relay Thread (`KeyLabBridge::LegacyFifoRelayThread`)**
   - When `KeyLabBridge` is constructed with `AudioEngine`'s legacy `keyLabMidiFifo_` and `keyLabControlFifo_`, this dedicated thread drains all per-port SPSC FIFOs from `MidiControllerManager` (plus `messageControlFifo_`) and forwards them as a single producer into `AudioEngine`'s FIFOs, preserving strict SPSC safety.

## Core Data Types (`include/Types.h`)

- **Channel & Looper Constants**:
  - `kNumInstrumentStrips = 6` (Strips 0..5)
  - `kNumAudioInputStrips = 2` (Strips 6 = Mic Input, 7 = Hi-Z Guitar/Bass Input)
  - `kNumStrips = 8`
  - `kNumInsertSlots = 2` (2 serial FX inserts per strip on all 8 strips)
  - `kNumMidiLooperPads = 8` (Pads 0..7)
  - `kNumAudioLooperPads = 8` (Pads 8..15)
  - `kNumLooperPads = 16`
- **Strip & Rig Configuration**: `KeyZoneConfig`, `StripConfig`, `RigStateConfig`.
- **RT Messaging**: `ControlCommand` (`ControlCommandType` enum), `RtMidiEvent`.
- **Lock-Free State**: `StripRuntimeTelemetry`, `EngineTelemetry` (includes `std::array<std::atomic<uint32_t>, 4> activeNotesMask` for 128-note live keyboard visualization, `padStates`, `padProgress`, `currentBar`, `currentBeat`, `beatPhase`).
- **Color Palette**: `kStripKeyLabColors` (5-bit `0x00..0x1F` bright armed RGB), `kStripKeyLabFadedColors` (~22% faded unarmed RGB), and `kStripHexColors` matching the UI tiles.
