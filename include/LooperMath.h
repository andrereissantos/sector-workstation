#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sector::looper {

inline constexpr int kMaxLoopBars = 16;
inline constexpr int kCrossfadeMs = 5;
inline constexpr int kCrossfadeSamplesAt48k = 240; // 5 ms at 48,000 Hz
inline constexpr int kMaxAudioPadSeconds = 64;     // Supports 16 bars at 60 BPM (4/4)

// Pure deterministic bar-to-sample length calculation:
// samples = round(bars * beatsPerBar * (60.0 / bpm) * sampleRate)
inline int64_t calculateLoopLengthSamples(int bars,
                                          int beatsPerBar,
                                          double bpm,
                                          double sampleRate) noexcept {
    if (bars <= 0 || beatsPerBar <= 0 || bpm <= 0.0 || sampleRate <= 0.0) {
        return 0;
    }
    const double secondsPerBeat = 60.0 / bpm;
    const double totalSeconds = static_cast<double>(bars) * static_cast<double>(beatsPerBar) * secondsPerBeat;
    return static_cast<int64_t>(std::llround(totalSeconds * sampleRate));
}

inline int64_t calculateSamplesPerBar(int beatsPerBar,
                                      double bpm,
                                      double sampleRate) noexcept {
    return calculateLoopLengthSamples(1, beatsPerBar, bpm, sampleRate);
}

inline int calculateCrossfadeSamples(double sampleRate) noexcept {
    if (sampleRate <= 0.0) {
        return kCrossfadeSamplesAt48k;
    }
    return std::max(1, static_cast<int>(std::llround((static_cast<double>(kCrossfadeMs) * 0.001) * sampleRate)));
}

// Compute 1-based bar, beat, and fractional beat position from sample position.
struct MusicalPosition {
    int bar = 1;
    int beat = 1;
    double beatPhase = 0.0; // 0.0..1.0 within beat
};

inline MusicalPosition computeMusicalPosition(int64_t samplePosition,
                                              int beatsPerBar,
                                              double bpm,
                                              double sampleRate) noexcept {
    MusicalPosition pos{};
    if (samplePosition <= 0 || beatsPerBar <= 0 || bpm <= 0.0 || sampleRate <= 0.0) {
        return pos;
    }
    const double samplesPerBeat = (60.0 / bpm) * sampleRate;
    const double totalBeats = static_cast<double>(samplePosition) / samplesPerBeat;
    const int64_t completedBeats = static_cast<int64_t>(std::floor(totalBeats));
    pos.bar = static_cast<int>(completedBeats / beatsPerBar) + 1;
    pos.beat = static_cast<int>(completedBeats % beatsPerBar) + 1;
    pos.beatPhase = totalBeats - static_cast<double>(completedBeats);
    return pos;
}

// Check if a block [blockStartSample, blockStartSample + numSamples) crosses a bar boundary.
// Returns offset within block (0..numSamples-1) or -1 if no boundary is crossed.
inline int findBarBoundaryOffset(int64_t blockStartSample,
                                 int numSamples,
                                 int64_t samplesPerBar) noexcept {
    if (samplesPerBar <= 0 || numSamples <= 0) {
        return -1;
    }
    const int64_t rem = blockStartSample % samplesPerBar;
    if (rem == 0) {
        return 0;
    }
    const int64_t samplesToNext = samplesPerBar - rem;
    if (samplesToNext < numSamples) {
        return static_cast<int>(samplesToNext);
    }
    return -1;
}

// Sanitize requested loop bar count to allowed quantized set {1, 2, 4, 8, 16}.
inline int clampLoopBars(int bars) noexcept {
    if (bars <= 1) return 1;
    if (bars <= 2) return 2;
    if (bars <= 4) return 4;
    if (bars <= 8) return 8;
    return 16;
}

} // namespace sector::looper
