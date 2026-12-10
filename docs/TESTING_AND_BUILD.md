# Build System & Testing

Key files:
- [CMakeLists.txt](../CMakeLists.txt)
- [tests/core_logic_test.cpp](../tests/core_logic_test.cpp)
- [tests/integration_test.cpp](../tests/integration_test.cpp)
- [tests/e2e/](../tests/e2e/)

## CMake Targets (`CMakeLists.txt`)

- **Toolchain & Dependencies**:
  - C++20 (`CMAKE_CXX_STANDARD 20`), macOS 13.0 deployment target.
  - Fetches JUCE `8.0.11` via `FetchContent`.
  - Enables `JUCE_WEB_BROWSER=1`, `JUCE_PLUGINHOST_AU=1`, `JUCE_PLUGINHOST_VST3=1`, `JUCE_STRICT_REFCOUNTEDPOINTER=1`, `JUCE_USE_CURL=0`.
- **Targets**:
  1. `SectorWorkstationUiAssets`: compiles `ui/index.html`, `ui/styles.css`, `ui/app.js` into `UiAssetsBinaryData.h` (`SectorUiAssets` namespace).
  2. `SectorWorkstation`: macOS `.app` bundle (`Sector Workstation.app`) linking all `src/` modules, `SectorWorkstationUiAssets`, and JUCE modules.
  3. `SectorSmokeTest`: lightweight standalone C++20 binary (`tests/core_logic_test.cpp` + `src/midi/MidiLogic.cpp`), zero JUCE GUI/audio driver dependencies.
  4. `SectorIntegrationTest`: headless JUCE console test runner (`tests/integration_test.cpp` + MIDI & Config sources) testing profiles, `MidiLearnMap`, `MidiControllerManager`, `KeyLabBridge`, `AppSettings`, and `RigBankManager` without hardware.

## Build & Run Commands

```bash
# Configure (Ninja recommended)
cmake -B build -G Ninja

# Build app and both test suites
cmake --build build --target SectorSmokeTest SectorIntegrationTest SectorWorkstation -j $(sysctl -n hw.ncpu)

# Run deterministic smoke test
./build/SectorSmokeTest

# Run headless JUCE integration tests
./build/SectorIntegrationTest

# Launch desktop app
open "build/SectorWorkstation_artefacts/Release/Sector Workstation.app"
```

## Test Coverage Summary

- **`SectorSmokeTest` (`tests/core_logic_test.cpp`)**:
  - KeyLab LCD 2x16 SysEx formatting
  - KeyLab RGB LED SysEx formatting
  - MIDI key-zone split filtering and octave transpose
  - Looper bar-to-sample length calculation
  - Relative sign-bit encoder decoding
- **`SectorIntegrationTest` (`tests/integration_test.cpp`)**:
  - `KeyLab88Mk2Profile`: port matching, 4x4 pad row-flip mapping, factory & MCU faders, fader-touch suppression, HUI transport, `0x2A` Multi SysEx, Hold+Tap chord layering, 450 ms double-tap Stop panic, rig bank navigation (`0x62`/`0x63`/`0x3C`/jog click), LCD & 2-msg/tick LED pacing
  - `KeyLabMiniLabProfile` & `GenericMidiProfile`: pads, encoders, pass-through
  - `MidiLearnMap`: CC/Note/PitchBend capture, conflict replacement, dispatch modes, JSON round-trip
  - `MidiControllerManager` & `KeyLabBridge`: profile resolution, `DeviceInventory`, per-port SPSC isolation, `triggerPanic` isolation, `HostAction`s
  - `AppSettings` & `RigBankManager`: custom folders, MIDI Learn JSON persistence, multi-rig creation, bank stepping, instrument FX insert persistence, default-rig delete protection
