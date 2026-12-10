# Looper Engine, Master Clock & Stem Export

Key files:
- [include/LooperMath.h](../include/LooperMath.h)
- [include/LooperEngine.h](../include/LooperEngine.h)
- [src/looper/LooperEngine.cpp](../src/looper/LooperEngine.cpp)

## Pure Timing Math (`LooperMath.h`)

All loop boundary calculations are deterministic and header-only (`noexcept`):
- `calculateLoopLengthSamples(bars, beatsPerBar, bpm, sampleRate)`: `llround(bars * beatsPerBar * (60.0 / bpm) * sampleRate)`.
- `calculateSamplesPerBar(beatsPerBar, bpm, sampleRate)`: 1-bar sample count.
- `calculateCrossfadeSamples(sampleRate)`: 5 ms default boundary fade (`240` samples at 48 kHz).
- `computeMusicalPosition(samplePosition, beatsPerBar, bpm, sampleRate)`: returns 1-based `bar`, `beat`, and fractional `beatPhase` (`0.0..1.0`).
- `findBarBoundaryOffset(blockStartSample, numSamples, samplesPerBar)`: detects exact sample offset within the current audio block where a bar boundary occurs (`-1` if none).
- `clampLoopBars(bars)`: quantizes requested bar lengths to `{1, 2, 4, 8, 16}`.

## 16-Pad Hybrid Architecture (`LooperEngine`)

`LooperEngine::prepare(sampleRate, maxBlockSize)` pre-allocates all pad buffers on a non-RT thread (`kMaxAudioPadSeconds = 64` seconds stereo float per audio pad, supporting up to 16 bars at 60 BPM). Zero allocations occur during `processBlock`.

### Pad Slot Types
1. **Pads 0..7 (`MidiPadSlot`, KeyLab Pads 1..8)**:
   - Stores up to `kMaxMidiEventsPerPad = 4096` `RecordedMidiEvent`s (`sampleInLoop`, `status`, `data1`, `data2`).
   - Remembers `ownerStrip` (`0..5`, the active instrument strip when recording started) and emits playback events tagged with `targetStrip = ownerStrip` so loops keep playing their original instrument even after switching strips.
   - **Continuity Buffers**:
     - `pickupEvents` (up to 32 events): captures early Bar-1 hits played in the last ~80 ms (`midiPickupWindowSamples_ = 3840` at 48 kHz) of the 1-bar count-in and places them at sample 0.
     - `tailCaptureRemainingSamples` (~250 ms / `12000` samples at 48 kHz): captures Note-Off and `CC64` sustain releases slightly past the loop wrap so sustained notes do not cut off dryly or hang (`finalizeMidiTailReleasesRt`).

2. **Pads 8..15 (`AudioPadSlot`, KeyLab Pads 9..16)**:
   - Pre-allocated stereo `float` buffers (`left`, `right`).
   - Captures armed Focusrite inputs (or master resample when no input strip is armed).
   - **Seam & Tail Continuity**:
     - `preRollLeft` / `preRollRight`: 20 ms (`seamCrossfadeSamples_ = 960` at 48 kHz) pre-roll ring buffer captured before sample 0 for equal-power overlapping seam crossfade (`applyBoundaryCrossfadeRt`).
     - Post-loop tail wrap-around: 180 ms (`audioTailWrapSamples_ = 8640` at 48 kHz) smooth cosine decay blended over the start of Bar 1 so tails ring naturally across the loop point without hard dry cuts.

## Pad State Machine (`PadState`)

```text
Empty ──(triggerPad)──► CountIn (1-bar quantized) ──► Recording ──(bar boundary)──► Playing
                                                                                      │
Muted ◄──(triggerPad)─────────────────────────────────────────────────────────────────┘
  │
  └──(triggerPad)──► Playing (or Clear via long-press / clearPad)
```

- Telemetry updates `EngineTelemetry::padStates[0..15]`, `padProgress[0..15]` (`0.0..1.0`), `padLengthBars[0..15]`, `currentBar`, `currentBeat`, and `beatPhase` every audio block.
- Optional **Metronome Click Bus** (`renderMetronomeSampleRt`) synthesizes accented downbeat and beat clicks directly into `outPlaybackAudio` with zero allocations.

## Stem Export (`LooperEngine::exportActiveStems`)

Called on the Message Thread (`AudioEngine::exportRecordedStems()`):
- Creates `./recordings/<YYYYMMDD_HHMMSS>/`.
- Writes time-aligned **24-bit WAV** files (`juce::WavAudioFormat`) for every non-empty audio pad (`pad_9..pad_16`).
- Writes standard **`.mid`** files (`juce::MidiFile`) with tempo metadata for every non-empty MIDI pad (`pad_1..pad_8`).
- Returns `StemExportResult` (`success`, `outputDirectory`, `wavFilesWritten`, `midiFilesWritten`, `errorMessage`).
