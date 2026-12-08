# Sector Workstation - Technical Specification

## 1. Overview
**Sector Workstation** (`SectorWorkstation`) is a C++20 and JUCE 8 real-time hybrid audio/MIDI live performance workstation for macOS (Apple Silicon), tailored to:
- **Audio Interface:** Focusrite `Scarlett 2i2 USB` (2-in / 2-out, full-duplex, 48,000 Hz, 128-sample buffer, ~2.67 ms nominal latency, dynamically adapting to connected interface channel counts).
- **MIDI Controller:** Arturia KeyLab 88 MkII via dual CoreMIDI ports:
  - `KeyLab mkII 88 MIDI` (keyboard notes, CCs, sustain pedal, 16 performance pads, user faders)
  - `KeyLab mkII 88 DAW` (MCU transport, Select buttons, DAW faders, outbound SysEx LCD & RGB LED control)

## 2. Discovered System Environment (Phase 1)
- **Compiler:** Apple Clang 21.0.0 (`arm64-apple-darwin`)
- **Build Tools:** CMake 4.5.1, Ninja 1.13.2
- **JUCE:** JUCE 8 (`8.0.11`) fetched via CMake `FetchContent` with `JUCE_WEB_BROWSER=1` (macOS WKWebView) and AU/VST3 plugin hosting enabled.
- **Audio Hardware:** `Scarlett 2i2 USB` (Focusrite, 2 input channels, 2 output channels, 48,000 Hz).
- **MIDI Hardware:** `KeyLab mkII 88 MIDI` and `KeyLab mkII 88 DAW` (both Source and Destination).
- **Installed AudioUnits:** 135 system `.component` bundles in `/Library/Audio/Plug-Ins/Components` (Arturia V Collection, Arturia FX Collection, IK Multimedia AmpliTube 5 / TONEX / T-RackS 5, Addictive Keys, Reason Rack Plugin).

## 3. Real-Time Threading Architecture
Strict separation between real-time audio rendering and non-real-time control/UI:
- **Audio Thread (`audioDeviceIOCallbackWithContext` / `AudioProcessorGraph::processBlock`):**
  - Zero heap allocations (`new`, `malloc`, `std::vector::push_back`, `juce::String`).
  - Zero mutexes, condition variables, syscalls, file I/O, or logging.
  - Consumes MIDI/control commands from lock-free SPSC ring buffers (`juce::AbstractFifo`).
  - Publishes telemetry (meters, transport bar/beat, active 88-key bitmask, pad states/progress) via `std::atomic` fields.
- **Control & SysEx Timer Thread (30 Hz):**
  - Reads atomic snapshots from `AudioEngine` and `LooperEngine`.
  - Uses dirty-flag throttling to send Arturia KeyLab MkII SysEx updates only when LCD text or LED colors change.
- **Message / UI Thread:**
  - Hosts embedded `juce::WebBrowserComponent` (WKWebView) via `src/ui/` serving `ui/` assets compiled into `BinaryData`.
  - Handles AudioUnit/VST3 plugin scanning, instantiation, `juce::AudioProcessorEditor` plugin window popups ("Tweak Sound"), graph rewiring, and `config/default_rig.json` persistence with Base64 `getStateInformation()` blobs.
- **Background Export Thread:**
  - Writes time-aligned 24-bit stereo WAV stems and Standard MIDI Files (`.mid`) for active loops into `./recordings/<timestamp>/`.

## 4. Channel Strip & Audio Graph Topology
`juce::AudioProcessorGraph` runs 8 stereo channel strips into a stereo Master Bus:
- **Strips 1-6 (Virtual Instruments):**
  - CoreMIDI input -> `InstrumentMidiFilterProcessor` (key-zone split `[minNote, maxNote]`, octave transpose, velocity curve, arming gate, and CC64 smart sustain spillover) -> AU/VST3 Instrument slot (with built-in real-time fallback poly-synth when unloaded) -> `StripGainPanProcessor` (gain, pan, mute, solo, peak meters) -> Master Bus.
  - **Smart Sustain Spillover:** Each strip tracks held notes and CC64 state in fixed-size bitsets. When a strip is disarmed while keys or sustain pedal (`CC64 >= 64`) are held, new Note-On events route only to the newly armed strip(s), while Note-Off and `CC64 < 64` release pass to the old strip so voices decay naturally without stuck notes.
- **Strip 7 (Mic Input - Focusrite Input Ch 1):**
  - Input Ch 1 -> Insert Slot 1 (AU/VST3) -> Insert Slot 2 (AU/VST3) -> `StripGainPanProcessor` (toggleable software input monitoring + record arm) -> Master Bus.
- **Strip 8 (Guitar/Bass Hi-Z Input - Focusrite Input Ch 2):**
  - Input Ch 2 -> Insert Slot 1 (AU/VST3) -> Insert Slot 2 (AU/VST3) -> `StripGainPanProcessor` (toggleable software input monitoring + record arm) -> Master Bus.
- **Master Bus & Metronome:**
  - Sums Strips 1-8 + 16-Pad Looper + optional Metronome Click Bus, applies Fader 9 Master Gain and soft-clip safety limiter, and drives the sample-accurate master musical clock.

## 5. Arturia KeyLab 88 MkII Hardware Bridge (`src/midi/`)
- Opens both `KeyLab mkII 88 MIDI` and `KeyLab mkII 88 DAW`.
- **Faders 1-8:** Strip 1-8 gains; **Fader 9:** Master Bus gain (supports DAW MCU Pitch Bend ch 1-9 and MIDI Arturia default CCs).
- **Select Buttons 1-6 (`0x22`-`0x27`):** Instrument arming (exclusive or multi-layer mode); colors match UI sound tiles.
- **Select Buttons 7-8 (`0x28`-`0x29`):** Mic and Guitar/Bass monitoring/record arming.
- **Select Button 9 / Master (`0x2A`):** Toggle Multi-Layer mode.
- **Pads 1-16 (`0x70`-`0x7F`):** Hybrid 16-pad looper triggers.
- **Transport LEDs:** Stop (`0x6C`), Play (`0x6D`), Record (`0x6E`), Loop (`0x6F`).
- **Panic Handler (double-tap Stop):** Broadcasts MIDI `CC 123` (All Notes Off) and `CC 64 = 0` across all 16 MIDI channels to every strip and external output.
- **LCD SysEx (32-char, 2x16):**
  `F0 00 20 6B 7F 42 04 00 60 01 <line1> 00 02 <line2> 00 F7`
- **RGB LED SysEx (`0x00`-`0x1F` RGB range):**
  `F0 00 20 6B 7F 42 02 00 16 <LED_ID> <R> <G> <B> F7`

## 6. Synchronized 16-Pad Hybrid Looper (`src/looper/`)
- Sample-accurate internal master clock (configurable BPM, 4/4 time signature, optional metronome click bus, 1-bar count-in) with bar-quantized loop boundaries (`1, 2, 4, 8, or 16 bars`).
- **Pads 1-8 (MIDI Loop Slots):** Quantized timestamped MIDI event ring buffers routed back to the strip that recorded them.
- **Pads 9-16 (Audio Loop Slots):** Pre-allocated 32-bit float stereo PCM buffers (up to 16 bars at 48 kHz) capturing armed Focusrite inputs or master resample, applying a 5 ms (240-sample at 48 kHz) crossfade at loop boundaries to prevent clicks.
- **Pad RGB Sync:** Dim White (empty), Pulsing Red (count-in / recording), Solid Green (playing), Amber (overdub / muted).

## 7. Kid-Friendly Workstation UI (`src/ui/` + `ui/`)
- Embedded in JUCE 8 `WebBrowserComponent` (WKWebView) with native C++ functions and 30 Hz telemetry updates.
- **Top Performance Header:** "SECTOR WORKSTATION" badge, tactile BPM tap/dial, visual beat-dot metronome + click toggle, 1-click Quick-Scene presets (*"Grand Piano"*, *"Piano + Strings"*, *"Funk Band"*, *"Guitar & Vocal Jam"*), Save Rig / Export Stems buttons, and prominent red **STOP / PANIC** button.
- **8 Oversized Color-Coded Sound Tiles:** Glowing cards matching KeyLab Select LED colors, icons, big volume faders, mute/solo toggles, arm/monitor toggles, and **"Tweak Sound"** button opening the native AU `juce::AudioProcessorEditor`.
- **Visual 4x4 Loop Pad Matrix:** Mirrors physical KeyLab pads 1-16 (MIDI 1-8, Audio 9-16) with animated radial progress rings, click-to-record/play/overdub/clear, and loop bar length selector (`1, 2, 4, 8, 16` bars).
- **Interactive 88-Key Visualizer:** Full-width piano keyboard (A0-C8) lighting played notes live, colored split-zone bars with draggable split points, and mouse/touch playability.
- **Rig Persistence & Stem Export:** `config/default_rig.json` (with Base64-encoded AudioUnit `getStateInformation()` blobs) and one-click export to `./recordings/<timestamp>/`.
