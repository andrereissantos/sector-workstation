# MIDI Architecture & Pluggable Controller Profiles

Key files:
- [include/MidiLogic.h](../include/MidiLogic.h) / [src/midi/MidiLogic.cpp](../src/midi/MidiLogic.cpp)
- [include/MidiControllerProfile.h](../include/MidiControllerProfile.h) / [src/midi/MidiControllerProfile.cpp](../src/midi/MidiControllerProfile.cpp)
- [include/MidiLearnMap.h](../include/MidiLearnMap.h) / [src/midi/MidiLearnMap.cpp](../src/midi/MidiLearnMap.cpp)
- [include/MidiControllerManager.h](../include/MidiControllerManager.h) / [src/midi/MidiControllerManager.cpp](../src/midi/MidiControllerManager.cpp)
- [include/KeyLabBridge.h](../include/KeyLabBridge.h) / [src/midi/KeyLabBridge.cpp](../src/midi/KeyLabBridge.cpp)
- Hardware byte reference: [docs/MIDI_HARDWARE_MAPPINGS.md](MIDI_HARDWARE_MAPPINGS.md)

## Subsystem Overview

The MIDI layer was refactored from a single-device KeyLab bridge into a pluggable, profile-driven architecture (`MidiControllerManager`) while preserving the `KeyLabBridge` facade used by `AudioEngine`.

```text
CoreMIDI Ports (up to 8 slots)
   └─► MidiControllerManager::handleIncomingMidiMessage (CoreMIDI Thread)
          └─► Active MidiControllerProfile::decodeMidiMessage (Zero-alloc)
                 ├─► Generic / Learn Override? ──► MidiLearnMap::matchAndDispatchRt
                 ├─► Playable Notes / CC       ──► slot.midiFifo (SPSC)
                 ├─► Faders / Arm / Pads / Trans──► slot.controlFifo (SPSC)
                 ├─► Bank Nav / Panic          ──► slot.hostActionFifo (SPSC) + AsyncUpdater
                 └─► Learn Armed?              ──► slot.learnCaptureFifo (SPSC) + AsyncUpdater
```

## 1. Pure MIDI Logic & Sustain Spillover (`MidiLogic`)

- **SysEx Formatters**:
  - `formatKeyLabLcdSysEx(line1, line2)`: Formats `F0 00 20 6B 7F 42 04 00 60 01 <line1> 00 02 <line2> 00 F7` (each line clamped to 16 printable ASCII bytes `0x20..0x7E`).
  - `formatKeyLabLedSysEx(ledId, color)`: Formats 14-byte `F0 00 20 6B 7F 42 02 00 16 <LED_ID> <R> <G> <B> F7` with RGB clamped to `0x00..0x1F`.
- **Key-Zone Split & Velocity Shaping**:
  - `filterAndTransformNote(rawNote, rawVelocity, isNoteOn, zone)` checks `rawNote` against `[zone.minNote, zone.maxNote]`, applies `zone.octaveTranspose * 12` (clamped `0..127`), and shapes velocity via `VelocityCurve` (`Linear`, `Soft`, `Hard`, `Fixed`).
- **Sustain Spillover (`SustainSpilloverTracker`)**:
  - Fixed-size arrays (`std::array<bool, 128> soundingNotes_`, `physicallyHeld_`), zero heap allocation.
  - When switching away from an armed strip while notes or `CC64` sustain are held, new Note-On events are blocked while Note-Offs for sounding notes and `CC64 < 64` releases pass through cleanly.
- **Panic Builder (`buildPanicMidiEvents`)**:
  - Emits 32 `RtMidiEvent`s: `CC 123` (All Notes Off) and `CC 64 = 0` (Sustain Off) across all 16 MIDI channels.

## 2. Pluggable Controller Profiles (`MidiControllerProfile`)

All controller-specific byte decoding and hardware LED/LCD feedback lives behind `MidiControllerProfile`:

| Profile ID | Class | Target Hardware | LCD Support | Key Capabilities |
| :--- | :--- | :--- | :--- | :--- |
| `keylab_88_mk2` | `KeyLab88Mk2Profile` | Arturia KeyLab 88 MkII (`MIDI` + `DAW` ports) | Yes (2x16 SysEx) | MCU pitch faders + fader-touch suppression, HUI transport, `0x22..0x2A` Select buttons, Hold+Tap chord layering, `0x70..0x7F` pad LEDs, 450 ms double-tap Stop panic, bank nav (`0x62`/`0x63`/`0x3C`/jog click), 2-msg/tick LED pacing |
| `keylab_minilab` | `KeyLabMiniLabProfile` | Arturia MiniLab / MiniLab 3 / MkII | No | Ch 10 pads `36..51` -> looper pads `0..15`, absolute & relative encoders (`decodeRelativeSignBit`), bank/program nav |
| `generic` | `GenericMidiProfile` | Any standard MIDI keyboard/controller | No | Pass-through playable MIDI + intercepts incoming CC/Note/PitchBend through `MidiLearnMap` |

- Profile selection supports `"auto"` (matches connected port names against `KeyLab88Mk2` -> `KeyLabMiniLab` -> `Generic`) or an explicit override via `AppSettings::midiProfilePreference`.
- See [docs/MIDI_HARDWARE_MAPPINGS.md](MIDI_HARDWARE_MAPPINGS.md) for the exact Arturia SysEx, MCU, and HUI byte sequences.

## 3. MIDI Learn (`MidiLearnMap`)

- Supports up to `kMaxMappings = 128` bindings (`MidiLearnBinding`), stored in `config/settings.json`.
- **Thread-Safe Snapshot Design**:
  - Message Thread owns `startLearn`, `cancelLearn`, `addOrReplaceMapping`, `removeMapping`, and `clearAll`, protected by a mutex, and publishes a lock-free double-buffered/atomic snapshot for RT CoreMIDI reads (`matchAndDispatchRt`).
  - Supports `CC`, `Note`, and `PitchBend` messages with `Momentary`, `Toggle`, or `Continuous` dispatch modes across all `MidiLearnAction`s (`strip_gain`, `master_gain`, `strip_arm`, `strip_mute`, `strip_solo`, `strip_select`, `strip_monitor`, `strip_pan`, `multi_layer`, `transport_*`, `looper_pad_*`, `rig_prev`, `rig_next`, `rig_confirm`, `panic`).
  - Conflict resolution replaces any existing binding that shares either the same MIDI input or the same target action + index.

## 4. `MidiControllerManager` & `KeyLabBridge`

- **Per-Slot SPSC Isolation**: `MidiControllerManager` maintains `std::array<InputPortSlot, 8>`, each with its own `midiFifo`, `controlFifo`, `hostActionFifo`, `debugLogFifo`, and `learnCaptureFifo`.
- **30 Hz Timer**:
  - Polls for hot-plugged MIDI ports (`checkAndReconnectPorts`).
  - Reads `EngineTelemetry`, calls `activeProfile_->buildFeedbackMessages(...)`, and writes SysEx LCD/LED updates to open MIDI/DAW output ports.
- **Deterministic Test Hooks**: `configureTestSlot`, `processTestMidiMessage`, and `drainPendingHostActionsForTest` allow `SectorIntegrationTest` to exercise the full CoreMIDI -> profile -> SPSC -> RT drain pipeline without physical hardware.
- **`KeyLabBridge` Facade**: Exposes `start()`, `stop()`, `triggerPanic()`, status getters, and `manager()` while running `LegacyFifoRelayThread` to bridge per-slot FIFOs into `AudioEngine`'s single-producer FIFOs.
