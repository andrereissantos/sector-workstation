# Configuration, Multi-Rig Song Banks & Settings

Key files:
- [include/RigConfig.h](../include/RigConfig.h) / [src/config/RigConfig.cpp](../src/config/RigConfig.cpp)
- [include/RigBankManager.h](../include/RigBankManager.h) / [src/config/RigBankManager.cpp](../src/config/RigBankManager.cpp)
- [include/AppSettings.h](../include/AppSettings.h) / [src/config/AppSettings.cpp](../src/config/AppSettings.cpp)
- Config directory: `config/settings.json`, `config/default_rig.json`, `config/rigs/*.json`

## 1. Rig Configuration (`RigConfig`)

`RigStateConfig` captures the complete live performance state:
- Global parameters: `rigName`, `bpm`, `beatsPerBar`, `metronomeEnabled`, `multiLayerMode`, `loopEnabled`, `masterGain`, `defaultLoopBars`, `activeStripIndex`.
- `strips[0..7]` (`StripConfig`):
  - Identity & UI: `index`, `name`, `icon`, `colorHex`, `type` (`Instrument`, `MicInput`, `HiZInput`).
  - Plugin assignment & binary state: `instrumentPlugin`, `instrumentStateBase64`, `insertPlugins[0..1]`, `insertStatesBase64[0..1]`.
  - Mixer & routing: `gain`, `pan`, `muted`, `soloed`, `armed`, `inputMonitoring`.
  - Key-zone (`KeyZoneConfig`): `minNote`, `maxNote`, `octaveTranspose`, `velocityCurve`, `fixedVelocity`.
- `padLengthBars[0..15]`: bar length (`1, 2, 4, 8, 16`) per looper pad.

### Default Rig & Quick-Scenes
- `createDefaultRig()` builds an 8-strip rig pre-mapped to Arturia/Focusrite defaults (Strips 1-6: Piano V3, Stage-73 V2, Augmented STRINGS, B-3 V2, Mini V4, Pigments; Strip 7: Mic In 1 with Pre 1973 + Rev PLATE-140; Strip 8: Hi-Z In 2 with AmpliTube 5 + Comp FET-76).
- `applyQuickScene(sceneId, baseRig)` applies 1-click presets (`"grand_piano"`, `"piano_strings"`, `"funk_band"`, `"guitar_vocal_jam"`).
- `encodeStateBase64` / `decodeStateBase64` serialize `juce::AudioPluginInstance::getStateInformation()` blobs inside rig JSON so custom presets and patches persist across restarts.

## 2. Multi-Rig Song Banks (`RigBankManager`)

`RigBankManager` turns rigs into pedalboard-style song banks:
- Scans `config/default_rig.json` (always `id = "default_rig"`, `isDefault = true`) plus every `*.json` under `config/rigs/`.
- `listRigs(setlistOrder)`: returns ordered `RigBankEntry` items (`id`, `rigName`, `bpm`, `bankNumber`, `filePath`, `isDefault`), honoring `AppSettings::setlistOrder` first and sorting remaining entries alphabetically.
- `createRig(displayName, templateConfig)`: sanitizes the name via `sanitizeRigId`, generates a unique filename in `config/rigs/`, updates `rigName`, and writes JSON.
- `getAdjacentRigId(currentRigId, delta, setlistOrder)`: wraps cleanly (`+1` / `-1`) across the bank list for hardware arrow/jog-wheel switching.
- `deleteRig(rigId)`: removes a bank file under `config/rigs/` while protecting `default_rig` from deletion.

## 3. Application Settings (`AppSettings`)

Stored at `config/settings.json` via `loadAppSettingsFromFile` / `saveAppSettingsToFile`:
- `customAuFolders` (`std::vector<std::string>`): extra `.component` directories scanned in addition to `/Library/Audio/Plug-Ins/Components` and `~/Library/Audio/Plug-Ins/Components`.
- `customVst3Folders` (`std::vector<std::string>`): extra `.vst3` directories scanned in addition to default macOS VST3 paths.
- `midiProfilePreference`: `"auto"` (default) or explicit profile ID (`"keylab_88_mk2"`, `"keylab_minilab"`, `"generic"`).
- `activeRigId`: ID of the currently loaded rig bank (restored automatically on launch).
- `setlistOrder`: optional ordered list of rig IDs.
- `midiLearnBindings`: persisted `MidiLearnBinding` entries (`id`, `action`, `targetIndex`, `channel`, `msgType`, `data1`, `mode`, `label`).

Deduplication helpers `addCustomPluginFolder` and `removeCustomPluginFolder` normalize trailing slashes and reject empty paths.
