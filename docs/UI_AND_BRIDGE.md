# UI Frontend & WebView Bridge

Key files:
- [include/WebUiBridge.h](../include/WebUiBridge.h) / [src/ui/WebUiBridge.cpp](../src/ui/WebUiBridge.cpp)
- [ui/index.html](../ui/index.html)
- [ui/styles.css](../ui/styles.css)
- [ui/app.js](../ui/app.js)

## Native WKWebView Bridge (`WebUiBridge`)

`sector::ui::MainComponent` hosts JUCE 8's `juce::WebBrowserComponent` configured with:
- Embedded `SectorUiAssets` (`BinaryData` compiled from `ui/index.html`, `ui/styles.css`, `ui/app.js`) served via `withResourceProvider`.
- A single native entrypoint `withNativeFunction("sectorAction", ...)` receiving `[action, payload]` from JavaScript.
- State-change callback (`engine_.setStateChangedCallback`) so hardware rig switches or MIDI Learn captures immediately push updated `sectorState` and `sectorSetup` events to the browser.
- A **30 Hz** `juce::Timer` pushing live telemetry (`sectorState`) whenever the browser is visible.

### Events Emitted C++ -> JS (`emitEventIfBrowserIsVisible`)

| Event Name | Trigger | Contents |
| :--- | :--- | :--- |
| `sectorState` | 30 Hz timer + mutations | Transport flags, BPM, `currentBar`/`currentBeat`/`beatPhase`, `masterGain`, `masterPeakL`/`R`, 8 strips (gain, pan, peaks, mute/solo/arm/monitor, active voices, plugin names, insert names, key-zone), 16 looper pads (`state`, `progress`, `bars`), `activeNotesMask` (4x 32-bit bitmask), `rigBanks`, `activeRigId`, hardware status |
| `sectorPlugins` | `requestInit`, `requestPlugins`, folder/rescan actions | Discovered AU/VST3 plugins (`name`, `format`, `filePath`) |
| `sectorSetup` | `requestInit`, `requestSetup`, hardware/folder/learn/rig actions | Audio device inventory, MIDI device & port inventory, active/available controller profiles, custom AU/VST3 folders, MIDI Learn bindings & active learn target, rig bank list |

### `sectorAction` Command Reference (JS -> C++)

- **Lifecycle & Discovery**: `requestInit`, `requestPlugins`, `requestSetup`, `rescanPlugins`
- **Multi-Rig / Song Banks**: `switchRig`, `stepRig`, `saveRigAs`, `deleteRig`, `saveRig`
- **Setup & MIDI Learn**: `addPluginFolder`, `removePluginFolder`, `setMidiProfile`, `refreshMidiDevices`, `startMidiLearn`, `cancelMidiLearn`, `removeMidiLearn`, `clearMidiLearn`
- **Mixer & Strip Control**: `assignStripPlugin` (supports `insertSlot: -1` for instrument or `0`/`1` for FX inserts, plus unload), `renameStrip`, `setStripGain`, `setStripPan`, `setStripMute`, `setStripSolo`, `setStripArmed`, `setStripMonitoring`, `setStripKeyZone`, `openPluginEditor`
- **Master, Transport & Scenes**: `setMasterGain`, `setBpm`, `setMetronome`, `setMultiLayer`, `setLoopEnabled`, `transportPlay`, `transportStop`, `transportRecord`, `panic`, `applyQuickScene`, `exportStems`
- **Looper & Virtual Keyboard**: `triggerPad`, `clearPad`, `setPadBars`, `virtualKey`

## Frontend Architecture (`ui/`)

The UI uses a dark carbon-fiber + Apple Liquid Glass aesthetic (`--glass-bg`, specular highlights, frosted blur layers) with zero external runtime dependencies:

1. **Top Performance Bar**:
   - `SECTOR WORKSTATION` badge, `PERFORM` / `SETUP` segmented view toggle.
   - **Pedalboard Rig/Bank Bar**: `◀` previous rig, rig dropdown selector, `▶` next rig, `+ NEW` (inline modal, no `window.prompt`), `SAVE`, `STEMS`, and red `STOP / PANIC`.
   - **Transport & Clock**: Tap tempo / BPM dial, 4-dot visual beat metronome, `CLICK`, `PLAY`, `STOP`, `REC`, `LOOP`, `LAYER`, and 4 Quick-Scene pills.
2. **PERFORM View**:
   - **8 Color-Coded Channel Tiles**: Strips 1-6 (Instruments) and Strips 7-8 (Mic In 1, Guitar/Bass Hi-Z In 2) with vertical faders, peak meters, Mute/Solo/Arm/Monitor buttons, and **"Tweak Sound"** button.
   - **Tweak & Remap Modal**: 3-tab FX chain selector (`Instrument` | `FX 1` | `FX 2` on instrument strips; `FX 1` | `FX 2` on input strips), plugin search/filter list, native AU/VST3 GUI launch button, and key-zone/transpose/velocity curve editor.
   - **4x4 Visual Loop Matrix**: Mirrors KeyLab Pads 1-16 with radial progress rings, pad bar-length selector (`1, 2, 4, 8, 16`), click-to-trigger, and clear.
   - **88-Key Interactive Keyboard**: Real-time note illumination driven by `activeNotesMask`, draggable colored split-zone bars, and mouse/touch playable keys (`virtualKey`).
3. **SETUP View** (4 Liquid Glass cards):
   - **Hardware Matrix**: Detected CoreAudio interfaces + active channel counts, detected CoreMIDI inputs/outputs, and MIDI Controller Profile selector (`Auto` / `KeyLab 88 MkII` / `MiniLab` / `Generic`) + `Refresh Devices`.
   - **AU / VST3 Plugin Folders**: Editable custom AU & VST3 path lists with add/remove controls and `Rescan Plugins`.
   - **Rig Banks Manager**: Full song bank table with active indicator, load/switch, create new rig, and delete (non-default) rigs.
   - **Generic MIDI Learn**: Action/target/mode picker, `Learn` capture button with live listening state, and bindings table with individual delete / clear all.
