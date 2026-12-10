# Sector Workstation

**Sector Workstation** is a real-time C++20 and JUCE 8 hybrid audio/MIDI live performance workstation for macOS (Apple Silicon), designed for zero-friction stage and studio jamming with an **Arturia KeyLab 88 MkII** and a **Focusrite USB audio interface** (such as the Scarlett 2i2 USB).

It combines a lock-free 8-strip AudioUnit/VST3 audio graph, a synchronized 16-pad hybrid MIDI/Audio looper with seamless boundary overlap, bidirectional Arturia KeyLab 88 MkII OLED/RGB LED integration, and an embedded offline macOS WKWebView interface styled in woven carbon fiber and Apple Liquid Glass.

---

## Quick Visual Guide

![Sector Workstation Perform View](assets/screenshot-perform.jpg)

1. **Top Bar (Hardware Status, OLED Mirror & Global Actions):**
   - **Status & OLED Mirror (Left):** Confirms active CoreAudio (`AUDIO: SCARLETT 2I2 USB`) and CoreMIDI (`KEYLAB: KEYLAB MKII 88 MIDI`) connections alongside a live mirror of the KeyLab's 2x16 display (active strip, key split, BPM, bar.beat, and Single `S` / Multi `M` mode).
   - **Transport & Utilities (Right):** Play, Stop, Record, `LOOP` toggle, `LAYER` (Single vs. Multi-Layer mode), `SAVE` (persists rig & plugin blobs), `STEMS` (exports 24-bit WAV + `.mid`), `PERFORM` / `SETUP` view toggle, and the red `STOP / PANIC` button (`CC 123` + `CC 64 = 0`).
2. **Performance Bar (Scenes, Song Banks & Clock):**
   - **SCENES:** 1-click Quick-Scene presets (**Grand Piano**, **Piano + Strings**, **Funk Band**, **Guitar & Vocal Jam**).
   - **Rig / Song Bank Switcher:** Pedalboard-style `<` / dropdown / `>` / `+ NEW` controls to switch saved song rigs live (also controllable from the KeyLab arrows and jog wheel).
   - **Tempo & Metronome:** `TAP` tempo, `-` / `+` BPM dial, 4-dot visual beat indicator, and `CLICK` toggle.
3. **8-Strip Hybrid Mixer Grid (Center-Left):**
   - **Strips 1-6 (Virtual Instruments):** Color-coded cards (`Grand Piano`, `Electric Piano`, `Lush Strings`, `B-3 Organ`, `Wurli`, `Pigments Synth`) with stereo peak meters, volume faders (mapped to KeyLab Faders 1-6), `ARM`, `MON`, `M` (Mute), `S` (Solo), and **Tweak Sound** (opens the 3-tab `Instrument` / `FX 1` / `FX 2` picker and native plugin GUI).
   - **Strips 7-8 (Live Hardware Inputs):** `Vocal Mic` (Focusrite In 1) and `Guitar / Bass` (Focusrite In 2) with `+FX` serial insert indicators, `MON` software input monitoring, `ARM`, `M`, `S`, and **Tweak Sound** (`FX 1` / `FX 2` inserts).
4. **16-Pad Hybrid Looper & Master Bus (Right):**
   - **LOOP PADS:** Select bar length (`1`, `2`, `4`, `8`, `16 BARS`). Pads `1-8 MIDI` record quantized MIDI loops tied to the active instrument strip; pads `9-16 AUD` record stereo audio loops from armed Focusrite inputs or master resample.
   - **F9 MASTER BUS:** Master output fader (mapped to KeyLab Fader 9) with stereo peak meters.
5. **88-Key Performance Deck (Bottom):**
   - Full `A0-C8` interactive keyboard that illuminates played notes in real time, supports mouse/touch auditioning, and displays draggable colored split-zone bars (`Grand Piano (A0-C8)`) above the keys.
6. **SETUP View (`SETUP` button in Top Bar):**
   - Switch to **SETUP** to inspect detected Audio/MIDI hardware, choose controller profiles (`Auto`, `KeyLab 88 MkII`, `MiniLab`, `Generic`), add custom AU/VST3 scan folders, manage Rig Banks, and configure Generic MIDI Learn mappings.

---

## Key Features

- **Real-Time Low-Latency Full-Duplex Audio Engine:** Targets Focusrite/Scarlett USB interfaces at `48,000 Hz` and `128` samples (~2.67 ms nominal latency), dynamically adapting to connected input/output channel counts.
- **8-Strip Hybrid Mixer (`juce::AudioProcessorGraph`):**
  - **Strips 1-6 (Virtual Instruments):** Host any installed AudioUnit (`.component`) or VST3 (`.vst3`) instrument, with per-strip key-zone splits, octave transpose, velocity curves, and **smart CC64 sustain spillover** (held or sustained notes decay naturally on the previous strip when switching patches). Includes a built-in zero-allocation polyphonic fallback synthesizer so every strip plays immediately even on a brand-new Mac with zero third-party plugins installed.
  - **Strip 7 (Vocal Mic - Focusrite Input Ch 1):** Mono-to-stereo input with 2 serial AU/VST3 insert slots, toggleable software input monitoring, and gain/pan/mute/solo.
  - **Strip 8 (Guitar/Bass Hi-Z - Focusrite Input Ch 2):** Mono-to-stereo input with 2 serial AU/VST3 insert slots (amp sims, compressors, FX), toggleable software input monitoring, and gain/pan/mute/solo.
- **Arturia KeyLab 88 MkII Hardware Bridge:** Dual-port CoreMIDI integration (`KeyLab mkII 88 MIDI` + `KeyLab mkII 88 DAW`) with paced 30 Hz dirty-flag SysEx updates for the 2x16 OLED display, color-matched Select 1-8 RGB LEDs, Pad 1-16 RGB LEDs, Transport LEDs, double-tap Stop Panic (`CC 123` + `CC 64 = 0`), and automatic USB hot-plug reconnect.
- **Synchronized 16-Pad Hybrid Looper:**
  - **Pads 1-8 (MIDI Loops):** Bar-quantized (`1, 2, 4, 8, 16` bars) with 1-bar count-in, 80 ms pre-downbeat pickup quantization, and a 250 ms post-boundary release/sustain overlap window.
  - **Pads 9-16 (Stereo Audio Loops):** Pre-allocated 32-bit float stereo PCM buffers with a 20 ms equal-power pre-roll crossfade and a 180 ms cosine tail wrap-around to eliminate dry cuts and clicks at loop restart.
  - **One-Click Stem Export:** Writes time-aligned 24-bit stereo `.wav` stems and `.mid` files into `./recordings/<YYYYMMDD_HHMMSS>/`.
- **Automatic Plugin & Rig Persistence:** Saves your rig layout, active strip, key splits, faders, and full Base64-encoded AudioUnit/VST3 `getStateInformation()` preset blobs to `config/default_rig.json` whenever you assign a plugin, close a plugin GUI window, click **SAVE**, or quit the app.

---

## Prerequisites (Brand-New Mac Setup)

### 1. Hardware
- **Mac:** macOS 13.0 (Ventura) or later (optimized for Apple Silicon `arm64`).
- **Audio Interface:** Focusrite Scarlett USB (e.g., `Scarlett 2i2 USB` 2-in / 2-out, class-compliant on macOS with no extra driver required). Any CoreAudio interface also works as a fallback.
- **MIDI Controller:** Arturia KeyLab 88 MkII connected via USB (class-compliant on macOS).
  - Set the KeyLab's central mode selector to **DAW** (not `User` or `Analog Lab`), using Standard MCU DAW mapping (factory default).

### 2. Developer Tools
Open **Terminal** on the new Mac and install the required build tools:

```bash
# 1. Install Xcode Command Line Tools (Apple Clang + macOS SDKs)
xcode-select --install

# 2. Install Homebrew (skip if already installed)
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

# 3. Install CMake and Ninja
brew install cmake ninja
```

> **Note on JUCE 8:** You do **not** need to install JUCE manually. `CMakeLists.txt` automatically fetches and compiles JUCE `8.0.11` via CMake `FetchContent` during the first configure step (requires internet access on the first build).

---

## Building & Running from Source

```bash
# Clone the private repository
git clone https://github.com/andrereissantos/sector-workstation.git
cd sector-workstation

# Configure with Ninja (fetches JUCE 8.0.11 on first run)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release

# Build the macOS app bundle and the deterministic core-logic smoke test
cmake --build build --target SectorSmokeTest SectorWorkstation -j $(sysctl -n hw.ncpu)

# Run the lightweight core-logic smoke test (4 assertions)
./build/SectorSmokeTest
```

### Launching the App
Launch from Finder or Terminal:

```bash
open "./build/SectorWorkstation_artefacts/Release/Sector Workstation.app"
```

Or launch directly from Terminal if you want to inspect live audio/MIDI startup enumeration logs:

```bash
"./build/SectorWorkstation_artefacts/Release/Sector Workstation.app/Contents/MacOS/Sector Workstation"
```

### First-Launch macOS Permissions
On a brand-new Mac, macOS will prompt for **Microphone Access** so Sector Workstation can read live audio from your Focusrite Scarlett Input 1 (Mic) and Input 2 (Guitar/Bass Hi-Z). Click **Allow** (or enable it later in **System Settings > Privacy & Security > Microphone**).

---

## AU & VST3 Plugin Discovery, Remapping & Persistence

### Automatic Plugin Discovery
At startup, Sector Workstation scans all standard macOS plugin locations automatically (without blocking launch with slow license popups):
- **AudioUnits (AU):** `/Library/Audio/Plug-Ins/Components/*.component` and `~/Library/Audio/Plug-Ins/Components/*.component`
- **VST3:** `/Library/Audio/Plug-Ins/VST3/*.vst3` and `~/Library/Audio/Plug-Ins/VST3/*.vst3`

### Installing Plugins on a New Mac
Install whichever licensed instruments and effects you own (for example, Arturia Software Center for `Analog Lab V`, IK Multimedia Product Manager for `AmpliTube 5` / `TONEX`, XLN Audio for `Addictive Keys`, etc.). You do **not** need every plugin listed in the default rig; any strip without a loaded external plugin automatically plays using the built-in zero-latency fallback synth (Strips 1-6) or dry passthrough (Strips 7-8).

### Remapping Plugins with "Tweak Sound"
1. Click **Tweak Sound** on any of the 8 channel tiles to open the **Tweak & Remap** modal.
2. Use the search bar and format filters (**All** / **AU** / **VST3**) to find your licensed plugin.
3. Click **Assign** to load it into the strip, or **Load & Open GUI** to load it and open the native AU/VST3 editor window immediately.
4. For **Strips 7 and 8 (Mic & Guitar/Bass)**, switch between **Insert Slot 1** and **Insert Slot 2** tabs at the top of the modal to map two serial FX plugins per input.
5. To remove an unlicensed/demo plugin from a strip, click **Clear / Built-in** to revert to the built-in synth or dry bypass.
6. Optionally edit the **Tile Label** and click **Rename** to customize the tile name (this also updates the KeyLab OLED display).

### Automatic Preset Persistence
- Every plugin assignment, clear, rename, plugin GUI window close, and app exit automatically saves your full rig and Base64-encoded plugin preset states (`getStateInformation()`) into `config/default_rig.json`.
- On the next launch, Sector Workstation automatically instantiates and restores every strip/insert that has a saved plugin state, while leaving untouched strips uninstantiated so demo license nags do not pop up on boot.
- If you want a fresh factory rig on a new Mac, delete `config/default_rig.json` before launching and Sector Workstation will generate a clean default rig.

---

## Live Performance Guide (Hardware + UI)

### Arturia KeyLab 88 MkII Controls (in `DAW` Mode)
| Control | Function |
| --- | --- |
| **Faders 1-8** | Channel Strips 1-8 Volume |
| **Fader 9 (Master)** | Master Bus Volume |
| **Select 1-6** | Arm Instrument Strips 1-6 (exclusive in Single mode; toggle layer in Multi mode). Inactive buttons glow in their faded UI channel hue; active buttons glow bright. |
| **Select 7-8** | Toggle software input monitoring + record arm for Vocal Mic (In 1) and Guitar/Bass Hi-Z (In 2). |
| **Hold Select A + Tap Select B** | Chorded layering: automatically enables Multi-Layer mode and arms both instruments simultaneously. |
| **DAW `Read` / `LAYER` Button** | Toggle Single vs. Multi-Layer mode. |
| **Pads 1-8 (Top 2 Rows)** | Hybrid Looper MIDI Slots 1-8 (records live notes routed to the active instrument strip). |
| **Pads 9-16 (Bottom 2 Rows)** | Hybrid Looper Audio Slots 9-16 (records armed Focusrite inputs, or resamples the master instrument mix if no audio input is armed). |
| **Play / Stop / Record / Loop** | Master transport & loop clock control. |
| **Double-Tap Stop** (or red **STOP / PANIC**) | Emergency Panic: stops playback and broadcasts MIDI `CC 123` (All Notes Off) and `CC 64 = 0` (Sustain Off) across all 16 MIDI channels. |
| **2x16 OLED Display** | Shows `"SECTOR / WORKSTATION"` on boot, then active strip name, key split range, BPM, bar.beat counter, and Single (`S`) / Multi (`M`) mode. |

### Using the 16-Pad Hybrid Looper
1. Choose your desired loop length (`1`, `2`, `4`, `8`, or `16` bars) and BPM (via **TAP**, `-`/`+`, or vertical drag on the BPM readout).
2. Tap any empty pad (physical KeyLab pad or on-screen pad):
   - **Pulsing Red:** 1-bar count-in (metronome click automatically sounds during count-in), then records for the selected bar length.
   - **Solid Green:** Automatically transitions to seamless looping playback at the bar boundary.
   - **Amber:** Tap while playing to mute/unmute (or engage Record + tap pad to overdub).
   - **Clear (`x`):** Click the small `x` badge on a populated pad to clear it.
3. Click **STEMS** in the top bar to export all active audio pads as 24-bit stereo WAVs and MIDI pads as `.mid` files into `./recordings/<timestamp>/`.

### Quick-Scene Presets & 88-Key Deck
- **Quick-Scenes:** One-click stage setups in the second header row (**Grand Piano**, **Piano + Strings**, **Funk Band**, **Guitar & Vocal Jam**).
- **88-Key Performance Deck:** Lights up played keys in real time, supports mouse/touch playing, and displays color-coded split-zone bars above the keyboard with draggable left/right handles to set exact key-zone splits per instrument.

---

## Project Structure

```text
sector-workstation/
├── CMakeLists.txt              # C++20 + JUCE 8.0.11 FetchContent + BinaryData UI assets
├── SPEC.md                     # Detailed technical architecture specification
├── docs/
│   └── MIDI_HARDWARE_MAPPINGS.md # Live-verified Arturia KeyLab 88 MkII & hardware MIDI/SysEx reference
├── assets/icon.png             # Custom macOS 1024x1024 app icon (compiled to Icon.icns)
├── config/default_rig.json     # Persisted rig settings & Base64 AU/VST3 plugin states
├── include/                    # Clean C++20 interfaces & lock-free real-time contracts
│   ├── Types.h                 # Core structs, strip RGB palettes, atomic telemetry
│   ├── LockFreeFifo.h          # SPSC ring buffer backed by juce::AbstractFifo
│   ├── MidiLogic.h             # Pure KeyLab SysEx formatting, key-split, sustain spillover
│   ├── LooperMath.h            # Deterministic bar-to-sample & musical clock math
│   ├── KeyLabBridge.h          # Dual-port CoreMIDI bridge & 30 Hz SysEx LED/LCD timer
│   ├── LooperEngine.h          # 16-pad hybrid MIDI/Audio looper & stem exporter
│   ├── RigConfig.h             # JSON rig serialization & Quick-Scene presets
│   ├── AudioEngine.h           # Full-duplex AudioDeviceManager & AudioProcessorGraph
│   └── WebUiBridge.h           # Embedded macOS WKWebView host & JS<->C++ event bridge
├── src/
│   ├── app/Main.cpp            # JUCEApplication entrypoint & console hardware logger
│   ├── audio/AudioEngine.cpp   # RT callback, 8-strip graph, fallback synth, AU/VST3 host
│   ├── midi/                   # MidiLogic.cpp & KeyLabBridge.cpp
│   ├── looper/LooperEngine.cpp # 16-pad looper DSP, crossfades, WAV/MIDI export
│   ├── config/RigConfig.cpp    # JSON rig load/save & Base64 state helpers
│   └── ui/WebUiBridge.cpp      # ResourceProvider & 30 Hz state emitter
├── ui/                         # Offline Carbon-Fiber & Apple Liquid Glass UI
│   ├── index.html
│   ├── styles.css
│   └── app.js
└── tests/core_logic_test.cpp   # Lightweight deterministic C++20 smoke test (4 assertions)
```

---

## Architecture & Developer Documentation

- [AGENTS.md](AGENTS.md) - Quick orientation, build/test commands, and real-time engineering rules.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) - Directory layout, threading model, and lock-free data flow.
- [docs/AUDIO_ENGINE.md](docs/AUDIO_ENGINE.md) - `AudioDeviceManager`, `AudioProcessorGraph` 8-strip topology, and AU/VST3 hosting.
- [docs/MIDI_AND_CONTROLLERS.md](docs/MIDI_AND_CONTROLLERS.md) - Pluggable controller profiles (`KeyLab88Mk2`, `KeyLabMiniLab`, `Generic`) and `MidiLearnMap`.
- [docs/MIDI_HARDWARE_MAPPINGS.md](docs/MIDI_HARDWARE_MAPPINGS.md) - Raw Arturia KeyLab 88 MkII MIDI, DAW/MCU/HUI, and SysEx byte tables.
- [docs/LOOPER_AND_CLOCK.md](docs/LOOPER_AND_CLOCK.md) - Sample-accurate clock, 16-pad hybrid looper, and WAV/MIDI stem export.
- [docs/CONFIG_AND_RIGS.md](docs/CONFIG_AND_RIGS.md) - Rig presets, `RigBankManager` song banks, and `AppSettings`.
- [docs/UI_AND_BRIDGE.md](docs/UI_AND_BRIDGE.md) - WKWebView bridge, `sectorAction` commands, and `PERFORM`/`SETUP` UI views.
- [docs/TESTING_AND_BUILD.md](docs/TESTING_AND_BUILD.md) - CMake targets and test suites.

---

## Contributing & License

Contributions are welcome! See [CONTRIBUTING.md](CONTRIBUTING.md) for build instructions and real-time audio guidelines.

**Sector Workstation** is licensed under the **GNU General Public License v3.0 (GPLv3)** - see [LICENSE](LICENSE) for details. JUCE `8.0.11` is linked under the GPLv3 open-source license.

---

## About the Author

**Andre Santos** ([GitHub](https://github.com/andrereissantos)) is a software engineer, cloud/enterprise architect, and musician focused on building responsive, hardware-integrated audio tools and AI-driven engineering workflows. Sector Workstation combines C++20/JUCE 8 real-time audio engineering with practical live-performance ergonomics for stage and studio setups.
