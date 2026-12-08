#pragma once

#include "LooperMath.h"
#include "Types.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace sector::looper {

struct RecordedMidiEvent {
    int64_t sampleInLoop = 0;
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
};

struct StemExportResult {
    bool success = false;
    std::string outputDirectory;
    int wavFilesWritten = 0;
    int midiFilesWritten = 0;
    std::string errorMessage;
};

// Synchronized 16-Pad Hybrid Looper:
// - Pads 0..7 (KeyLab 1..8): Quantized MIDI loop slots routed to the strip that recorded them.
// - Pads 8..15 (KeyLab 9..16): Pre-allocated 32-bit float stereo PCM buffers (up to 16 bars at 48 kHz)
//   with 5 ms (240-sample) crossfade at loop boundaries.
// - Sample-accurate internal master clock + optional metronome click bus + 1-bar count-in.
class LooperEngine {
public:
    static constexpr int kMaxMidiEventsPerPad = 4096;
    static constexpr int kMaxEmittedMidiPerBlock = 256;

    LooperEngine();
    ~LooperEngine() = default;

    // Called on non-RT thread before audio starts. Pre-allocates all 8 audio pad stereo buffers.
    void prepare(double sampleRate, int maxBlockSize);

    // Real-time audio thread processing (strictly ZERO heap allocations, locks, or I/O).
    // - inputAudioToCapture: stereo buffer of armed Focusrite inputs or master resample
    // - incomingLiveMidi / numIncomingMidi: live keyboard MIDI events for MIDI pad capture
    // - activeInstrumentStrip: strip index 0..5 to assign to newly recorded MIDI pads
    // - outPlaybackAudio: stereo buffer to ADD active audio loops + optional metronome click into
    // - outPlaybackMidi / outNumPlaybackMidi: emitted MIDI loop events routed to their owner strip
    void processBlock(const juce::AudioBuffer<float>& inputAudioToCapture,
                      const RtMidiEvent* incomingLiveMidi,
                      int numIncomingMidi,
                      int activeInstrumentStrip,
                      juce::AudioBuffer<float>& outPlaybackAudio,
                      std::array<RtMidiEvent, kMaxEmittedMidiPerBlock>& outPlaybackMidi,
                      int& outNumPlaybackMidi,
                      EngineTelemetry& telemetry) noexcept;

    // Real-time thread control methods (invoked from AudioEngine when draining ControlCommand FIFO)
    void triggerPadRt(int padIndex, int activeInstrumentStrip, bool globalRecordArmed) noexcept;
    void clearPadRt(int padIndex) noexcept;
    void setPadLengthBarsRt(int padIndex, int bars) noexcept;
    void setPlayingRt(bool shouldPlay) noexcept;
    void stopAllRt() noexcept;
    void panicRt() noexcept;
    void setBpmRt(double bpm) noexcept;
    void setMetronomeEnabledRt(bool enabled) noexcept;
    void setLoopEnabledRt(bool enabled) noexcept;

    // Non-RT thread export: writes time-aligned 24-bit WAV stems (audio pads) and .mid files (MIDI pads)
    // into <baseRecordingsDir>/<YYYYMMDD_HHMMSS>/.
    StemExportResult exportActiveStems(const juce::File& baseRecordingsDir) const;

private:
    static constexpr int kMaxPickupMidiEvents = 32;

    struct MidiPadSlot {
        PadState state = PadState::Empty;
        int lengthBars = 4;
        int64_t lengthSamples = 0;
        int64_t playheadSample = 0;
        int ownerStrip = 0;
        int countInRemainingSamples = 0;
        int eventCount = 0;
        std::array<RecordedMidiEvent, kMaxMidiEventsPerPad> events{};

        // Continuity buffers (zero runtime allocations):
        // - pickupEvents captures early Bar-1 hits in the last ~80 ms of count-in
        // - tailCaptureRemainingSamples captures Note-Off / CC64 releases for ~250 ms past wrap
        int pickupCount = 0;
        std::array<RecordedMidiEvent, kMaxPickupMidiEvents> pickupEvents{};
        std::array<bool, 128> recHeldNotes{};
        bool recSustainDown = false;
        int tailCaptureRemainingSamples = 0;
        int64_t tailWritePos = 0;
    };

    struct AudioPadSlot {
        PadState state = PadState::Empty;
        int lengthBars = 4;
        int64_t lengthSamples = 0;
        int64_t playheadSample = 0;
        int countInRemainingSamples = 0;
        bool hasContent = false;
        // Pre-allocated stereo float buffers (resized once in prepare(), never in processBlock)
        std::vector<float> left;
        std::vector<float> right;

        // Pre-roll ring buffer (20 ms before sample 0) for true equal-power overlapping seam crossfade
        std::vector<float> preRollLeft;
        std::vector<float> preRollRight;
        int preRollWritePos = 0;
        int preRollFilled = 0;

        // Post-loop tail wrap-around (180 ms smooth cosine decay blended over Bar 1)
        int tailCaptureRemainingSamples = 0;
        int tailCaptureTotalSamples = 0;
        int64_t tailWritePos = 0;
    };

    void applyBoundaryCrossfadeRt(AudioPadSlot& pad) noexcept;
    void finalizeMidiTailReleasesRt(MidiPadSlot& pad) noexcept;
    void renderMetronomeSampleRt(float& outL, float& outR, bool isDownbeat) noexcept;

    double sampleRate_ = kDefaultSampleRate;
    int crossfadeSamples_ = kCrossfadeSamplesAt48k;
    int seamCrossfadeSamples_ = 960;    // 20 ms true overlapping crossfade at 48 kHz
    int audioTailWrapSamples_ = 8640;   // 180 ms smooth tail wrap-around at 48 kHz
    int midiPickupWindowSamples_ = 3840; // 80 ms early Bar-1 pickup window at 48 kHz
    int midiTailOverlapSamples_ = 12000; // 250 ms post-boundary release/sustain overlap at 48 kHz
    int maxAudioPadFrames_ = kMaxAudioPadSeconds * 48000;

    double bpm_ = 120.0;
    int beatsPerBar_ = 4;
    bool isPlaying_ = false;
    bool metronomeEnabled_ = false;
    bool loopEnabled_ = true;
    int64_t transportSamplePos_ = 0;

    // Metronome click synthesis state (zero allocation)
    int clickSamplesRemaining_ = 0;
    float clickPhase_ = 0.0f;
    float clickPhaseInc_ = 0.0f;
    float clickGain_ = 0.0f;
    int lastBeatIndex_ = -1;

    std::array<MidiPadSlot, kNumMidiLooperPads> midiPads_{};
    std::array<AudioPadSlot, kNumAudioLooperPads> audioPads_{};
};

} // namespace sector::looper
