# Sector Workstation - Verified MIDI & Hardware Mappings Reference

This document records the exact MIDI byte sequences, SysEx protocols, port names, and hardware quirks empirically verified on physical equipment connected to this workstation. Agents and developers should treat items marked **Live-Verified** as ground truth and only re-probe hardware when adding a new controller or investigating a new firmware mode.

---

## 1. Audio Interface (Live-Verified)

- **Device Name (CoreAudio):** `Scarlett 2i2 USB` (Manufacturer: Focusrite)
- **Channels:** 2 Input (Ch 1 = Vocal Mic, Ch 2 = Guitar/Bass Hi-Z), 2 Output (Stereo Main)
- **Engine Settings:** Full-duplex unified mode, `48,000 Hz`, `128` samples (~2.67 ms nominal latency)

---

## 2. Arturia KeyLab 88 MkII (Live-Verified in `DAW` Mode)

### CoreMIDI Endpoints (Exact macOS Names)
- **Sources (Inputs):**
  - `KeyLab mkII 88 MIDI` (notes, sustain pedal, mod/pitch, 16 performance pads, user CCs)
  - `KeyLab mkII 88 DAW` (MCU faders, Select 1-8, transport, arrows, center jog wheel, encoders)
- **Destinations (Outputs):**
  - `KeyLab mkII 88 MIDI`
  - `KeyLab mkII 88 DAW`
- **Hardware Mode:** Central mode selector set to **DAW** (Standard MCU DAW preset).

### Incoming Controls on `KeyLab mkII 88 DAW` (Live-Verified)
| Physical Control | Raw MIDI Bytes | Notes |
| --- | --- | --- |
| **Select 1-8** (under faders) | `0x90 0x18..0x1F 0x7F` (release `0x00`) | Ch 1 notes 24-31. Also accept `0x22..0x29` as Arturia direct fallback. |
| **Faders 1-8** | `0xE0..0xE7 <lsb> <msb>` | 14-bit Pitch Wheel on MIDI Channels 1-8 (`0..16383` -> `0.0..1.0`). |
| **Fader 9 (Master)** | `0xE8 <lsb> <msb>` | 14-bit Pitch Wheel on MIDI Channel 9. |
| **Fader Touch Sensors 1-9** | `0x90 0x68..0x70 0x7F` | Capacitive touch notifications (notes 104-112). Ignore for actions and suppress from debug logs. |
| **Navigation Left / Back Arrow** | `0x90 0x62 0x7F` | Note 98 (`0x62`). Mapped to Previous Rig / Bank. |
| **Navigation Right / Forward Arrow** | `0x90 0x63 0x7F` | Note 99 (`0x63`). Mapped to Next Rig / Bank. |
| **Center Jog Wheel (CW / Next)** | `0xB0 0x3C 0x01` | CC 60 (`0x3C`), relative sign-bit `+1` (`0x01..0x3F`). |
| **Center Jog Wheel (CCW / Prev)** | `0xB0 0x3C 0x41` | CC 60 (`0x3C`), relative sign-bit `-1` (`0x41..0x7F`). |
| **Transport Loop** | `0x90 0x56 0x7F` | Note 86 (`0x56`). |
| **Transport Rewind** | `0x90 0x5B 0x7F` | Note 91 (`0x5B`). |
| **Transport Forward** | `0x90 0x5C 0x7F` | Note 92 (`0x5C`). |
| **Transport Stop** | `0x90 0x5D 0x7F` | Note 93 (`0x5D`). Double-tap within 450 ms triggers Panic (`CC 123` + `CC 64 = 0` on Ch 1-16). |
| **Transport Play** | `0x90 0x5E 0x7F` | Note 94 (`0x5E`). |
| **Transport Record** | `0x90 0x5F 0x7F` | Note 95 (`0x5F`). |
| **Encoders 1-8 (Relative)** | `0xB0 0x10..0x17 <val>` | Live-verified Encoder 1 CCW = `0xB0 0x10 0x41` (relative sign-bit). |
| **DAW Command `Read`** | `0x90 0x4A 0x7F` | Note 74 (`0x4A`). Mapped as Multi-Layer toggle fallback (LED via `0x90 0x4A 0x7F/0x00`). |
| **MCU Rec / Solo / Mute Rows** | `0x00..0x07` / `0x08..0x0F` / `0x10..0x17` | Standard MCU channel bank notes (protocol reference). |
| **MCU Metronome / Click** | `0x90 0x59 0x7F` | Note 89 (`0x59`) (protocol reference). |
| **Center Jog Wheel Click** | `0x90 0x54 0x7F` or `0x64` / `0x65` | Validate on device if used for confirm/load. |

### Incoming Controls on `KeyLab mkII 88 MIDI` (Live-Verified)
| Physical Control | Raw MIDI Bytes | Notes |
| --- | --- | --- |
| **88-Key Keyboard Bed** | `0x90`/`0x80` notes `21..108` (`A0..C8`) | Standard velocity-sensitive keyboard + `CC 64` Sustain, `CC 1` Mod, Pitch Bend. |
| **16 Performance Pads (Ch 10)** | `0x99 <36..51> <vel>` | **MPC bottom-left to top-right ordering!** See exact 4x4 layout below. |
| **Factory Fader CCs (Fallback)** | `CC 73, 75, 79, 72, 80, 81, 82, 83` (1-8), `CC 85` (Master) | Active in User/MIDI fallback modes. |

#### Exact 4x4 Pad Note-to-UI Mapping (Live-Verified)
KeyLab faceplate labels (`1..16`), Pad RGB LED IDs (`0x70..0x7F`), and the Sector Workstation 4x4 UI run **top-left to bottom-right**, whereas incoming pad MIDI notes (`36..51` on Ch 10) run **bottom-left to top-right**:

```text
Top Row    (UI Pads  1..4,  LED 0x70..0x73): MIDI Notes 48, 49, 50, 51 (0x30..0x33)
Row 2      (UI Pads  5..8,  LED 0x74..0x77): MIDI Notes 44, 45, 46, 47 (0x2C..0x2F)
Row 3      (UI Pads  9..12, LED 0x78..0x7B): MIDI Notes 40, 41, 42, 43 (0x28..0x2B)
Bottom Row (UI Pads 13..16, LED 0x7C..0x7F): MIDI Notes 36, 37, 38, 39 (0x24..0x27)
```

Conversion formula (`note` in `36..51`):
```cpp
const int rawIdx = note - 36;
const int padIndex = (3 - (rawIdx / 4)) * 4 + (rawIdx % 4); // 0..15 top-left to bottom-right
```

### Outbound SysEx Protocol (Arturia KeyLab 88 MkII)
- **Header:** `F0 00 20 6B 7F 42`
- **2x16 OLED LCD Display:**
  `F0 00 20 6B 7F 42 04 00 60 01 <line1_ascii_max16> 00 02 <line2_ascii_max16> 00 F7`
- **RGB LED Control (5-bit RGB range `0x00..0x1F`):**
  `F0 00 20 6B 7F 42 02 00 16 <LED_ID> <R> <G> <B> F7`
- **Monochrome LED Control (`0x00..0x7F`):**
  `F0 00 20 6B 7F 42 02 00 10 <LED_ID> <BRIGHTNESS> F7`
- **LED IDs:**
  - `0x22..0x29`: Select 1-8 (RGB)
  - `0x2A`: Select 9 / Multi (send both monochrome `0x10` and RGB `0x16` for revision compatibility)
  - `0x70..0x7F`: Pads 1-16 (RGB, top-left to bottom-right)
  - `0x6C`: Stop, `0x6D`: Play, `0x6E`: Record, `0x6F`: Loop

### Critical KeyLab 88 MkII Hardware Quirks (Live-Verified)
1. **SysEx Port Routing on macOS:** Send paced Arturia SysEx (`02 00 16` RGB LEDs and `04 00 60` LCD) to **both** `KeyLab mkII 88 MIDI` and `KeyLab mkII 88 DAW`. Sending exclusively to `KeyLab mkII 88 DAW` caused Select 1-8 RGB packets to be ignored in DAW mode.
2. **SysEx Burst Pacing (Mandatory):** Never send all 29 LED SysEx messages in one timer tick. Pace to **max 2-3 LED SysEx messages per 30 Hz tick** (~28-42 bytes/tick) or KeyLab's STM32 USB-MIDI RX buffer overflows and silently drops LED updates.
3. **Never Send MCU `noteOn(1, 0x18..0x1F)` for Select 1-8 LEDs:** Standard MCU Select LED feedback triggers KeyLab's exclusive monochrome-white hardware latch and turns off simultaneously armed strips in Multi-Layer mode.
4. **Key-Up Firmware Overwrite:** Releasing a physical Select button (`0x18..0x1F`) causes KeyLab firmware to locally overwrite Select button LEDs. Re-assert all 9 Select RGB LEDs ~100-130 ms after Select key-down/key-up (and on Single/Multi mode switches).
5. **Post-Boot Resync After Plugin Init:** Arturia AudioUnits (such as `Analog Lab V`) touch KeyLab MIDI ports during plugin instantiation. Run a one-time full LCD + LED cache invalidation ~1.5 s after startup so Sector Workstation reclaims all hardware LEDs.
6. **Hue-Accurate Faded vs. Bright LED Palettes:** In KeyLab's 5-bit (`0x00..0x1F`) LED space, avoid applying a flat non-zero minimum floor across R/G/B when dimming (it washes reds/oranges/blues toward white). Use proportional hue-matched bright/faded pairs defined in `include/Types.h` (`kStripKeyLabColors` and `kStripKeyLabFadedColors`).

---

## 3. Arturia KeyLab Mini / MiniLab (`KeyLabMiniLabProfile` - Protocol Reference, Validate on Device)

> Profile ID: `"keylab_minilab"` (`hasLcdDisplay = false`). Hardware-specific LED SysEx offsets remain to be verified once a physical KeyLab Mini / MiniLab MkII / MiniLab 3 is connected.

### Port Matching Rules
- **MIDI Input / Output (`matchesMidiPort`):** Case-insensitive match for `"MiniLab"`, `"KeyLab Mini"`, or `"KeyLab Essential"`, excluding ports containing `"DAW"`, `"MCU"`, or `"HUI"`.
- **DAW / MCU Input / Output (`matchesDawPort`):** Case-insensitive match for `"MiniLab"`, `"KeyLab Mini"`, or `"KeyLab Essential"` AND containing `"DAW"`, `"MCU"`, or `"HUI"`.
- **Expected Endpoint Substrings:** `MiniLab mkII`, `MiniLab3 MIDI`, `MiniLab3 MCU`, `Arturia MiniLab`, `KeyLab Mini`, `KeyLab Essential`.

### Incoming Controls (`KeyLabMiniLabProfile`)
| Control | Raw MIDI Bytes | Mapping |
| --- | --- | --- |
| **Pads Bank A (Ch 10)** | `0x99 <36..43> <vel>` | Direct 1:1 mapping to `TriggerLooperPad` `0..7` (MIDI looper pads). |
| **Pads Bank B (Ch 10)** | `0x99 <44..51> <vel>` | Direct 1:1 mapping to `TriggerLooperPad` `8..15` (Audio looper pads). |
| **Strip Encoders (Absolute)** | `CC 20..27` or MiniLab MkII defaults `{74, 71, 76, 77, 93, 73, 75, 114}` | `SetStripGain` for strips `0..7` (`0.0..1.0`). |
| **Master Encoder** | `CC 28` or `CC 85` | `SetMasterGain` (`0.0..1.0`). |
| **Relative Encoders (Sign-Bit)** | `CC 102..109` (`0x01..0x3F` CW, `0x41..0x7F` CCW) | Incremental `SetStripGain` for strips `0..7` (`delta / 64.0`). |
| **Main Jog / Rig Select** | `CC 0x3C` (CC 60, sign-bit) | `HostActionType::RigSelectDelta` (`+delta` / `-delta`). |
| **Rig Prev / Next / Confirm** | `CC 116` (`>= 64`), `CC 117` (`>= 64`), `CC 113`/`115` (`>= 64`) | `RigPrev`, `RigNext`, `RigConfirm`. |
| **Program Change** | `0xC0..0xCF <program>` | Increasing program -> `RigNext`; decreasing program -> `RigPrev`. |
| **DAW / MCU Port Controls** | Pitch Wheel `0xE0..0xE8`, Notes `0x00..0x1F`, `0x56..0x65` | MCU faders, Select/Mute/Solo/Rec, Transport, double-tap Stop Panic, arrows/jog. |
| **Playable Keys, Pitch, Mod, Sustain** | `0x80`/`0x90`, `0xE0`, `CC 1`, `CC 64`, `0xA0`, `0xD0` | Passed through as `RtMidiEvent` (`sourcePort = 0`). |

- **Pending Physical Hardware Validation:** MiniLab 3 / Essential pad RGB SysEx `<LED_ID>` offsets and MiniLab 3 OLED SysEx framing (`F0 00 20 6B 7F 42 ...`) are not emitted yet until verified on a physical unit.

---

## 4. Generic MIDI Profile & MIDI Learn Schema (`GenericMidiProfile` & `MidiLearnMap`)

- **Profile ID:** `"generic"` (`hasLcdDisplay = false`).
- **Port Matching:** Accepts any non-empty MIDI input port name that is not a dedicated DAW/MCU/HUI port.
- **Dispatch Priority:** `GenericMidiProfile::decodeMidiMessage` checks `MidiLearnMap::dispatchRt` first (lock-free seqlock-protected POD snapshot of up to 128 bindings, zero heap allocations). Any unmapped standard channel message (`0x80`, `0x90`, `0xA0`, `0xB0`, `0xD0`, `0xE0`) passes through as an `RtMidiEvent`.

### JSON Binding Schema (`config/settings.json` -> `midiLearnMappings[]`)
Each mapping object uses the following schema:
- `id` (string): Unique binding identifier (auto-generated if omitted, e.g. `"learn_cc_ch1_74"`).
- `action` (string): Canonical snake_case target action name:
  - Strip controls (`targetIndex` `0..7`): `"strip_gain"`, `"strip_pan"`, `"strip_arm"`, `"strip_mute"`, `"strip_solo"`, `"strip_select"`, `"strip_monitor"`
  - Global / Master (`targetIndex` `0`): `"master_gain"`, `"multi_layer"`, `"panic"`
  - Transport (`targetIndex` `0`): `"transport_play"`, `"transport_stop"`, `"transport_record"`, `"transport_loop"`, `"transport_metronome"`
  - Looper Pads (`targetIndex` `0..15`): `"looper_pad_trigger"`, `"looper_pad_clear"`
  - Rig / Bank Navigation (`targetIndex` `0`): `"rig_prev"`, `"rig_next"`, `"rig_confirm"`
- `targetIndex` (int): Target strip (`0..7`), pad (`0..15`), or `0` for global actions.
- `channel` (int): `0` for omni (any channel), or `1..16` for a specific MIDI channel.
- `msgType` (string): `"cc"`, `"note"`, or `"pitchbend"`.
- `data1` (int): CC number (`0..127`), Note number (`0..127`), or `0` for `"pitchbend"`.
- `mode` (string):
  - `"continuous"`: Maps 7-bit CC (`0..127`) or 14-bit PitchBend (`0..16383`) to normalized `[0.0, 1.0]` (`[-1.0, +1.0]` for `"strip_pan"`), or `>= 0.5` for boolean actions.
  - `"momentary"`: Emits `true` on press (`NoteOn vel > 0` or `CC >= 64`) and `false` on release for stateful targets; fires on press only for one-shot targets.
  - `"toggle"`: Ignores release messages; flips current telemetry state on press.
- `label` (string): Human-readable descriptor (e.g. `"Ch 1 CC 74"`).

### Per-Port SPSC Threading Architecture (`MidiControllerManager`)
- Each open MIDI input port owns an isolated set of SPSC `LockFreeFifo` queues (`midiFifo`, `controlFifo`, `hostActionFifo`, `debugLogFifo`, `learnCaptureFifo`) written solely by that port's CoreMIDI callback.
- Message-thread `triggerPanic()` pushes exclusively to a dedicated `messageControlFifo_` (never sharing a CoreMIDI producer's SPSC queue) and transmits MIDI All-Notes-Off (`CC 123 = 0`, `CC 64 = 0`, Ch `1..16`) from the Message Thread.
