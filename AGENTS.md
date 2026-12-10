# Sector Workstation - AI Agent & Builder Guide

This repository contains **Sector Workstation** (`SectorWorkstation`), a C++20 and JUCE 8.0.11 real-time hybrid audio/MIDI live workstation for macOS tailored to an Arturia KeyLab 88 MkII (with pluggable support for MiniLab and generic MIDI controllers) and a Focusrite Scarlett USB audio interface.

## Documentation Map

Start with [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the full system overview, then drill down into the subsystem relevant to your task:

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) - Directory map, threading model, lock-free queues, telemetry, and subsystem boundaries.
- [docs/AUDIO_ENGINE.md](docs/AUDIO_ENGINE.md) - Full-duplex `AudioDeviceManager`, `AudioProcessorGraph` 8-strip topology, FX insert chains, AU/VST3 hosting, and `Main.cpp` lifecycle.
- [docs/MIDI_AND_CONTROLLERS.md](docs/MIDI_AND_CONTROLLERS.md) - `MidiControllerManager`, pluggable `MidiControllerProfile`s, `MidiLearnMap`, `MidiLogic` key-zone filtering and sustain spillover, and `KeyLabBridge`.
- [docs/MIDI_HARDWARE_MAPPINGS.md](docs/MIDI_HARDWARE_MAPPINGS.md) - Raw Arturia KeyLab 88 MkII MIDI, DAW/MCU/HUI, and SysEx LCD/RGB LED byte tables.
- [docs/LOOPER_AND_CLOCK.md](docs/LOOPER_AND_CLOCK.md) - Sample-accurate master clock, `LooperMath`, 16-pad hybrid MIDI/Audio looper, seam crossfades, and WAV/MIDI stem export.
- [docs/CONFIG_AND_RIGS.md](docs/CONFIG_AND_RIGS.md) - `RigConfig`, `RigBankManager` multi-rig song banks, and `AppSettings` persistence.
- [docs/UI_AND_BRIDGE.md](docs/UI_AND_BRIDGE.md) - JUCE 8 `WebBrowserComponent` (`MainComponent`), all `sectorAction` commands, 30 Hz telemetry events, and `ui/` frontend layout.
- [docs/TESTING_AND_BUILD.md](docs/TESTING_AND_BUILD.md) - CMake targets (`SectorWorkstation`, `SectorSmokeTest`, `SectorIntegrationTest`), build commands, and test suites.

## Non-Negotiable Engineering Rules

1. **Real-Time Audio Thread Safety**: Never allocate heap memory (`new`, `malloc`, `std::vector::push_back`, `juce::String` construction), acquire mutexes, perform file/console I/O, or call OS syscalls inside `AudioEngine::audioDeviceIOCallbackWithContext`, `StripAudioProcessor::processBlock`, `MasterSumProcessor::processBlock`, `LooperEngine::processBlock`, or `MidiControllerProfile::decodeMidiMessage`.
2. **SPSC Queue Discipline**: Every `LockFreeFifo<T, N>` must have strictly one producer thread and one consumer thread. Never push to another thread's SPSC queue.
3. **Zero Em Dashes**: Do not use em dashes in code, comments, UI copy, or documentation. Use hyphens (`-`), colons, commas, or parentheses.
4. **UI Assets**: `ui/index.html`, `ui/styles.css`, and `ui/app.js` are compiled into `SectorWorkstationUiAssets` (`BinaryData`) via CMake. Rebuild `SectorWorkstation` after editing any file in `ui/`.
5. **macOS Deployment & C++ Standard**: C++20 (`CMAKE_CXX_STANDARD 20`), macOS 13.0+ (`CMAKE_OSX_DEPLOYMENT_TARGET "13.0"`), JUCE `8.0.11` fetched via `FetchContent`.

## Fast Build & Test Commands

```bash
cmake -B build -G Ninja
cmake --build build --target SectorSmokeTest SectorIntegrationTest SectorWorkstation -j $(sysctl -n hw.ncpu)
./build/SectorSmokeTest
./build/SectorIntegrationTest
```
