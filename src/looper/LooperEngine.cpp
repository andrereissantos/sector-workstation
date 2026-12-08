#include "LooperEngine.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace sector::looper {

namespace {

constexpr float kMetronomeGain = 0.22f;
constexpr float kMetronomeDurationSeconds = 0.025f;
constexpr float kMetronomeDownbeatHz = 1000.0f;
constexpr float kMetronomeBeatHz = 700.0f;
constexpr int kExportMidiPpqn = 960;

} // namespace

LooperEngine::LooperEngine() = default;

void LooperEngine::prepare(double sampleRate, int maxBlockSize) {
    juce::ignoreUnused(maxBlockSize);

    sampleRate_ = (std::isfinite(sampleRate) && sampleRate > 0.0)
                      ? sampleRate
                      : kDefaultSampleRate;
    crossfadeSamples_ = calculateCrossfadeSamples(sampleRate_);
    maxAudioPadFrames_ = std::max(
        48000,
        static_cast<int>(std::ceil(sampleRate_ * static_cast<double>(kMaxAudioPadSeconds))));

    isPlaying_ = false;
    transportSamplePos_ = 0;

    clickSamplesRemaining_ = 0;
    clickPhase_ = 0.0f;
    clickPhaseInc_ = 0.0f;
    clickGain_ = 0.0f;
    lastBeatIndex_ = -1;

    for (auto& pad : midiPads_) {
        pad.state = PadState::Empty;
        pad.lengthBars = 4;
        pad.lengthSamples = 0;
        pad.playheadSample = 0;
        pad.ownerStrip = 0;
        pad.countInRemainingSamples = 0;
        pad.eventCount = 0;
    }

    const auto frameCount = static_cast<size_t>(maxAudioPadFrames_);
    for (auto& pad : audioPads_) {
        pad.state = PadState::Empty;
        pad.lengthBars = 4;
        pad.lengthSamples = 0;
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.hasContent = false;
        pad.left.assign(frameCount, 0.0f);
        pad.right.assign(frameCount, 0.0f);
    }
}

void LooperEngine::processBlock(const juce::AudioBuffer<float>& inputAudioToCapture,
                                const RtMidiEvent* incomingLiveMidi,
                                int numIncomingMidi,
                                int activeInstrumentStrip,
                                juce::AudioBuffer<float>& outPlaybackAudio,
                                std::array<RtMidiEvent, kMaxEmittedMidiPerBlock>& outPlaybackMidi,
                                int& outNumPlaybackMidi,
                                EngineTelemetry& telemetry) noexcept {
    juce::ignoreUnused(activeInstrumentStrip);
    outNumPlaybackMidi = 0;

    const int numSamples = outPlaybackAudio.getNumSamples();
    const int64_t samplesPerBar = calculateSamplesPerBar(beatsPerBar_, bpm_, sampleRate_);

    bool anyPadRunning = false;
    bool anyPadCountIn = false;
    bool anyPadRecording = false;

    for (const auto& pad : midiPads_) {
        if (pad.state == PadState::CountIn) {
            anyPadRunning = true;
            anyPadCountIn = true;
        } else if (pad.state == PadState::Recording) {
            anyPadRunning = true;
            anyPadRecording = true;
        } else if (pad.state == PadState::Overdubbing) {
            anyPadRunning = true;
            anyPadRecording = true;
        } else if (pad.state == PadState::Playing) {
            anyPadRunning = true;
        }
    }

    for (const auto& pad : audioPads_) {
        if (pad.state == PadState::CountIn) {
            anyPadRunning = true;
            anyPadCountIn = true;
        } else if (pad.state == PadState::Recording) {
            anyPadRunning = true;
            anyPadRecording = true;
        } else if (pad.state == PadState::Overdubbing) {
            anyPadRunning = true;
            anyPadRecording = true;
        } else if (pad.state == PadState::Playing) {
            anyPadRunning = true;
        }
    }

    const bool clockRunning = isPlaying_ || anyPadRunning;

    if (clockRunning && numSamples > 0) {
        const int numOutChannels = outPlaybackAudio.getNumChannels();
        float* outL = (numOutChannels >= 1) ? outPlaybackAudio.getWritePointer(0) : nullptr;
        float* outR = (numOutChannels >= 2) ? outPlaybackAudio.getWritePointer(1) : nullptr;

        const int numInChannels = inputAudioToCapture.getNumChannels();
        const int availableInSamples = inputAudioToCapture.getNumSamples();
        const float* inL = (numInChannels >= 1 && availableInSamples >= numSamples)
                               ? inputAudioToCapture.getReadPointer(0)
                               : nullptr;
        const float* inR = (numInChannels >= 2 && availableInSamples >= numSamples)
                               ? inputAudioToCapture.getReadPointer(1)
                               : inL;

        // 1. Advance master clock and render optional metronome click
        const double samplesPerBeat = (bpm_ > 0.0 && sampleRate_ > 0.0)
                                          ? ((60.0 / bpm_) * sampleRate_)
                                          : 0.0;
        const bool clickActive = metronomeEnabled_ || anyPadCountIn;

        for (int s = 0; s < numSamples; ++s) {
            bool isDownbeat = false;
            if (samplesPerBeat > 0.0) {
                const int64_t beatIndex = static_cast<int64_t>(
                    std::floor(static_cast<double>(transportSamplePos_) / samplesPerBeat));
                const int beatIndexInt = static_cast<int>(beatIndex);
                isDownbeat = (beatsPerBar_ > 0) && ((beatIndex % beatsPerBar_) == 0);

                if (beatIndexInt != lastBeatIndex_) {
                    lastBeatIndex_ = beatIndexInt;
                    if (clickActive) {
                        clickSamplesRemaining_ = std::max(
                            1,
                            static_cast<int>(std::llround(static_cast<double>(kMetronomeDurationSeconds) * sampleRate_)));
                        clickPhase_ = 0.0f;
                        const float freq = isDownbeat ? kMetronomeDownbeatHz : kMetronomeBeatHz;
                        clickPhaseInc_ = (2.0f * juce::MathConstants<float>::pi * freq)
                                         / static_cast<float>(sampleRate_);
                        clickGain_ = kMetronomeGain;
                    }
                }
            }

            if (clickSamplesRemaining_ > 0) {
                float clickL = 0.0f;
                float clickR = 0.0f;
                renderMetronomeSampleRt(clickL, clickR, isDownbeat);
                if (outL != nullptr) {
                    outL[s] += clickL;
                }
                if (outR != nullptr) {
                    outR[s] += clickR;
                }
            }

            ++transportSamplePos_;
        }

        // 2. Process MIDI Pads (0..7, KeyLab Pads 1..8)
        for (auto& pad : midiPads_) {
            if (pad.state == PadState::Empty || pad.state == PadState::Muted) {
                continue;
            }

            int blockStartOffset = 0;
            if (pad.state == PadState::CountIn) {
                if (pad.countInRemainingSamples > numSamples) {
                    pad.countInRemainingSamples -= numSamples;
                    continue;
                }

                blockStartOffset = std::max(0, pad.countInRemainingSamples);
                pad.countInRemainingSamples = 0;
                pad.state = PadState::Recording;
                pad.eventCount = 0;
                pad.playheadSample = 0;
                pad.lengthSamples = calculateLoopLengthSamples(pad.lengthBars, beatsPerBar_, bpm_, sampleRate_);
                if (pad.lengthSamples <= 0) {
                    pad.state = PadState::Empty;
                    continue;
                }
                if (blockStartOffset >= numSamples) {
                    continue;
                }
            }

            if (pad.lengthSamples <= 0) {
                pad.lengthSamples = calculateLoopLengthSamples(pad.lengthBars, beatsPerBar_, bpm_, sampleRate_);
                if (pad.lengthSamples <= 0) {
                    continue;
                }
            }

            const int activeSamples = numSamples - blockStartOffset;
            if (activeSamples <= 0) {
                continue;
            }

            // Emit stored events before capturing new ones to prevent same-block double-triggering
            if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
                int remaining = activeSamples;
                int curBlockOffset = blockStartOffset;
                int64_t curPlayhead = pad.playheadSample % pad.lengthSamples;

                while (remaining > 0) {
                    const int64_t toEnd = pad.lengthSamples - curPlayhead;
                    const int chunk = static_cast<int>(std::min<int64_t>(remaining, toEnd));
                    const int64_t segStart = curPlayhead;
                    const int64_t segEnd = curPlayhead + chunk;

                    for (int e = 0; e < pad.eventCount; ++e) {
                        const auto& ev = pad.events[static_cast<size_t>(e)];
                        if (ev.sampleInLoop >= segStart && ev.sampleInLoop < segEnd) {
                            if (outNumPlaybackMidi < kMaxEmittedMidiPerBlock) {
                                RtMidiEvent outEv{};
                                outEv.status = ev.status;
                                outEv.data1 = ev.data1;
                                outEv.data2 = ev.data2;
                                outEv.sourcePort = 0;
                                outEv.sampleOffset = curBlockOffset + static_cast<int>(ev.sampleInLoop - segStart);
                                outEv.targetStrip = pad.ownerStrip;
                                outPlaybackMidi[static_cast<size_t>(outNumPlaybackMidi++)] = outEv;
                            }
                        }
                    }

                    curPlayhead += chunk;
                    curBlockOffset += chunk;
                    remaining -= chunk;
                    if (curPlayhead >= pad.lengthSamples) {
                        curPlayhead = 0;
                        if (!loopEnabled_) {
                            break;
                        }
                    }
                }
            }

            // Capture live incoming MIDI (excluding sourcePort == 1, KeyLab DAW port)
            if ((pad.state == PadState::Recording || pad.state == PadState::Overdubbing)
                && incomingLiveMidi != nullptr && numIncomingMidi > 0) {
                for (int i = 0; i < numIncomingMidi; ++i) {
                    const RtMidiEvent& inEv = incomingLiveMidi[i];
                    if (inEv.sourcePort == 1) {
                        continue;
                    }

                    const int clampedOffset = std::clamp(inEv.sampleOffset, 0, numSamples - 1);
                    if (clampedOffset < blockStartOffset) {
                        continue;
                    }

                    const int64_t relSample = pad.playheadSample + static_cast<int64_t>(clampedOffset - blockStartOffset);
                    if (pad.state == PadState::Recording && relSample >= pad.lengthSamples) {
                        continue;
                    }

                    if (pad.eventCount < kMaxMidiEventsPerPad) {
                        const int64_t sampleInLoop = relSample % pad.lengthSamples;
                        pad.events[static_cast<size_t>(pad.eventCount++)] = RecordedMidiEvent{
                            sampleInLoop,
                            inEv.status,
                            inEv.data1,
                            inEv.data2
                        };
                    }
                }
            }

            // Advance MIDI pad playhead and handle loop boundary transitions
            pad.playheadSample += activeSamples;
            if (pad.playheadSample >= pad.lengthSamples) {
                if (pad.state == PadState::Recording) {
                    if (loopEnabled_) {
                        pad.state = PadState::Playing;
                        pad.playheadSample %= pad.lengthSamples;
                    } else {
                        pad.state = PadState::Muted;
                        pad.playheadSample = 0;
                    }
                } else if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
                    if (loopEnabled_) {
                        pad.playheadSample %= pad.lengthSamples;
                    } else {
                        pad.state = PadState::Muted;
                        pad.playheadSample = 0;
                    }
                }
            }
        }

        // 3. Process Audio Pads (0..7 representing Pads 9..16)
        for (auto& pad : audioPads_) {
            if (pad.state == PadState::Empty || pad.state == PadState::Muted) {
                continue;
            }

            const int64_t bufferCap = static_cast<int64_t>(std::min(pad.left.size(), pad.right.size()));
            if (bufferCap <= 0) {
                continue;
            }

            for (int s = 0; s < numSamples; ++s) {
                if (pad.state == PadState::CountIn) {
                    if (pad.countInRemainingSamples > 0) {
                        --pad.countInRemainingSamples;
                        if (pad.countInRemainingSamples == 0) {
                            const int64_t targetLen = calculateLoopLengthSamples(pad.lengthBars, beatsPerBar_, bpm_, sampleRate_);
                            pad.lengthSamples = std::min<int64_t>(
                                targetLen,
                                std::min<int64_t>(maxAudioPadFrames_, bufferCap));
                            pad.playheadSample = 0;
                            pad.hasContent = false;
                            pad.state = (pad.lengthSamples > 0) ? PadState::Recording : PadState::Empty;
                        }
                        continue;
                    }

                    const int64_t targetLen = calculateLoopLengthSamples(pad.lengthBars, beatsPerBar_, bpm_, sampleRate_);
                    pad.lengthSamples = std::min<int64_t>(
                        targetLen,
                        std::min<int64_t>(maxAudioPadFrames_, bufferCap));
                    pad.playheadSample = 0;
                    pad.hasContent = false;
                    if (pad.lengthSamples <= 0) {
                        pad.state = PadState::Empty;
                        break;
                    }
                    pad.state = PadState::Recording;
                }

                if (pad.lengthSamples <= 0) {
                    break;
                }

                const float dryL = (inL != nullptr) ? inL[s] : 0.0f;
                const float dryR = (inR != nullptr) ? inR[s] : 0.0f;
                const int64_t pos = pad.playheadSample;

                if (pos >= 0 && pos < pad.lengthSamples && pos < bufferCap) {
                    const auto idx = static_cast<size_t>(pos);
                    if (pad.state == PadState::Recording) {
                        pad.left[idx] = dryL;
                        pad.right[idx] = dryR;
                        pad.hasContent = true;
                    } else if (pad.state == PadState::Overdubbing) {
                        pad.left[idx] += dryL;
                        pad.right[idx] += dryR;
                        pad.hasContent = true;
                        if (outL != nullptr) {
                            outL[s] += pad.left[idx];
                        }
                        if (outR != nullptr) {
                            outR[s] += pad.right[idx];
                        }
                    } else if (pad.state == PadState::Playing && pad.hasContent) {
                        if (outL != nullptr) {
                            outL[s] += pad.left[idx];
                        }
                        if (outR != nullptr) {
                            outR[s] += pad.right[idx];
                        }
                    }
                }

                ++pad.playheadSample;
                if (pad.playheadSample >= pad.lengthSamples) {
                    if (pad.state == PadState::Recording) {
                        applyBoundaryCrossfadeRt(pad);
                        pad.state = loopEnabled_ ? PadState::Playing : PadState::Muted;
                        pad.playheadSample = 0;
                        if (pad.state == PadState::Muted) {
                            break;
                        }
                    } else if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
                        if (loopEnabled_) {
                            pad.playheadSample = 0;
                        } else {
                            pad.state = PadState::Muted;
                            pad.playheadSample = 0;
                            break;
                        }
                    }
                }
            }
        }
    }

    // Recompute recording flag after state transitions
    anyPadRecording = false;
    bool anyPadActiveAfter = false;
    for (const auto& pad : midiPads_) {
        if (pad.state == PadState::Recording || pad.state == PadState::Overdubbing) {
            anyPadRecording = true;
            anyPadActiveAfter = true;
        } else if (pad.state == PadState::CountIn || pad.state == PadState::Playing) {
            anyPadActiveAfter = true;
        }
    }
    for (const auto& pad : audioPads_) {
        if (pad.state == PadState::Recording || pad.state == PadState::Overdubbing) {
            anyPadRecording = true;
            anyPadActiveAfter = true;
        } else if (pad.state == PadState::CountIn || pad.state == PadState::Playing) {
            anyPadActiveAfter = true;
        }
    }

    // 4. Publish lock-free telemetry atomics
    const MusicalPosition musPos = computeMusicalPosition(transportSamplePos_, beatsPerBar_, bpm_, sampleRate_);
    telemetry.currentBar.store(musPos.bar, std::memory_order_relaxed);
    telemetry.currentBeat.store(musPos.beat, std::memory_order_relaxed);
    telemetry.beatPhase.store(musPos.beatPhase, std::memory_order_relaxed);
    telemetry.isPlaying.store(isPlaying_ || anyPadActiveAfter, std::memory_order_relaxed);
    telemetry.isRecording.store(anyPadRecording, std::memory_order_relaxed);

    for (int i = 0; i < kNumMidiLooperPads; ++i) {
        const auto& pad = midiPads_[static_cast<size_t>(i)];
        const auto p = static_cast<size_t>(i);
        telemetry.padStates[p].store(static_cast<uint8_t>(pad.state), std::memory_order_relaxed);
        telemetry.padBars[p].store(pad.lengthBars, std::memory_order_relaxed);
        telemetry.padOwnerStrip[p].store(pad.ownerStrip, std::memory_order_relaxed);

        float progress = 0.0f;
        if (pad.state == PadState::CountIn && samplesPerBar > 0) {
            progress = 1.0f - (static_cast<float>(pad.countInRemainingSamples) / static_cast<float>(samplesPerBar));
        } else if ((pad.state == PadState::Recording || pad.state == PadState::Playing || pad.state == PadState::Overdubbing)
                   && pad.lengthSamples > 0) {
            progress = static_cast<float>(pad.playheadSample) / static_cast<float>(pad.lengthSamples);
        }
        telemetry.padProgress[p].store(std::clamp(progress, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    for (int i = 0; i < kNumAudioLooperPads; ++i) {
        const auto& pad = audioPads_[static_cast<size_t>(i)];
        const auto p = static_cast<size_t>(kNumMidiLooperPads + i);
        telemetry.padStates[p].store(static_cast<uint8_t>(pad.state), std::memory_order_relaxed);
        telemetry.padBars[p].store(pad.lengthBars, std::memory_order_relaxed);
        telemetry.padOwnerStrip[p].store(-1, std::memory_order_relaxed);

        float progress = 0.0f;
        if (pad.state == PadState::CountIn && samplesPerBar > 0) {
            progress = 1.0f - (static_cast<float>(pad.countInRemainingSamples) / static_cast<float>(samplesPerBar));
        } else if ((pad.state == PadState::Recording || pad.state == PadState::Playing || pad.state == PadState::Overdubbing)
                   && pad.lengthSamples > 0) {
            progress = static_cast<float>(pad.playheadSample) / static_cast<float>(pad.lengthSamples);
        }
        telemetry.padProgress[p].store(std::clamp(progress, 0.0f, 1.0f), std::memory_order_relaxed);
    }
}

void LooperEngine::triggerPadRt(int padIndex, int activeInstrumentStrip, bool globalRecordArmed) noexcept {
    if (padIndex < 0 || padIndex >= kNumLooperPads) {
        return;
    }

    bool anyPadActive = false;
    for (const auto& pad : midiPads_) {
        if (pad.state == PadState::CountIn || pad.state == PadState::Recording
            || pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
            anyPadActive = true;
            break;
        }
    }
    if (!anyPadActive) {
        for (const auto& pad : audioPads_) {
            if (pad.state == PadState::CountIn || pad.state == PadState::Recording
                || pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
                anyPadActive = true;
                break;
            }
        }
    }

    const bool wasClockRunning = isPlaying_ || anyPadActive;
    const int64_t samplesPerBar = calculateSamplesPerBar(beatsPerBar_, bpm_, sampleRate_);
    const int safeStrip = std::clamp(activeInstrumentStrip, 0, kNumInstrumentStrips - 1);

    auto computeCountInSamples = [&]() noexcept -> int {
        if (samplesPerBar <= 0) {
            return 0;
        }
        if (!wasClockRunning) {
            transportSamplePos_ = 0;
            lastBeatIndex_ = -1;
            return static_cast<int>(samplesPerBar);
        }
        const int64_t posInBar = transportSamplePos_ % samplesPerBar;
        return static_cast<int>(samplesPerBar - posInBar);
    };

    if (padIndex < kNumMidiLooperPads) {
        auto& pad = midiPads_[static_cast<size_t>(padIndex)];
        switch (pad.state) {
            case PadState::Empty:
                pad.countInRemainingSamples = computeCountInSamples();
                pad.ownerStrip = safeStrip;
                pad.eventCount = 0;
                pad.playheadSample = 0;
                pad.state = PadState::CountIn;
                isPlaying_ = true;
                break;

            case PadState::CountIn:
                pad.state = PadState::Empty;
                pad.countInRemainingSamples = 0;
                pad.playheadSample = 0;
                pad.eventCount = 0;
                break;

            case PadState::Recording:
                if (pad.playheadSample > 0 && pad.playheadSample < pad.lengthSamples) {
                    pad.lengthSamples = pad.playheadSample;
                }
                pad.playheadSample = 0;
                pad.state = PadState::Playing;
                break;

            case PadState::Playing:
                pad.state = globalRecordArmed ? PadState::Overdubbing : PadState::Muted;
                break;

            case PadState::Overdubbing:
                pad.state = PadState::Playing;
                break;

            case PadState::Muted:
                if (pad.lengthSamples > 0 && wasClockRunning) {
                    pad.playheadSample = transportSamplePos_ % pad.lengthSamples;
                } else {
                    pad.playheadSample = 0;
                }
                pad.state = PadState::Playing;
                isPlaying_ = true;
                break;
        }
        return;
    }

    auto& pad = audioPads_[static_cast<size_t>(padIndex - kNumMidiLooperPads)];
    switch (pad.state) {
        case PadState::Empty:
            pad.countInRemainingSamples = computeCountInSamples();
            pad.hasContent = false;
            pad.playheadSample = 0;
            pad.state = PadState::CountIn;
            isPlaying_ = true;
            break;

        case PadState::CountIn:
            pad.state = PadState::Empty;
            pad.countInRemainingSamples = 0;
            pad.playheadSample = 0;
            pad.hasContent = false;
            break;

        case PadState::Recording:
            if (pad.playheadSample > 0 && pad.playheadSample < pad.lengthSamples) {
                pad.lengthSamples = pad.playheadSample;
            }
            applyBoundaryCrossfadeRt(pad);
            pad.playheadSample = 0;
            pad.state = PadState::Playing;
            break;

        case PadState::Playing:
            pad.state = globalRecordArmed ? PadState::Overdubbing : PadState::Muted;
            break;

        case PadState::Overdubbing:
            pad.state = PadState::Playing;
            break;

        case PadState::Muted:
            if (pad.lengthSamples > 0 && wasClockRunning) {
                pad.playheadSample = transportSamplePos_ % pad.lengthSamples;
            } else {
                pad.playheadSample = 0;
            }
            pad.state = PadState::Playing;
            isPlaying_ = true;
            break;
    }
}

void LooperEngine::clearPadRt(int padIndex) noexcept {
    if (padIndex < 0 || padIndex >= kNumLooperPads) {
        return;
    }

    if (padIndex < kNumMidiLooperPads) {
        auto& pad = midiPads_[static_cast<size_t>(padIndex)];
        pad.state = PadState::Empty;
        pad.lengthSamples = 0;
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.eventCount = 0;
    } else {
        auto& pad = audioPads_[static_cast<size_t>(padIndex - kNumMidiLooperPads)];
        pad.state = PadState::Empty;
        pad.lengthSamples = 0;
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.hasContent = false;
    }
}

void LooperEngine::setPadLengthBarsRt(int padIndex, int bars) noexcept {
    const int clampedBars = clampLoopBars(bars);

    if (padIndex == -1) {
        for (auto& pad : midiPads_) {
            if (pad.state == PadState::Empty) {
                pad.lengthBars = clampedBars;
            }
        }
        for (auto& pad : audioPads_) {
            if (pad.state == PadState::Empty) {
                pad.lengthBars = clampedBars;
            }
        }
        return;
    }

    if (padIndex >= 0 && padIndex < kNumMidiLooperPads) {
        auto& pad = midiPads_[static_cast<size_t>(padIndex)];
        if (pad.state == PadState::Empty) {
            pad.lengthBars = clampedBars;
        }
    } else if (padIndex >= kNumMidiLooperPads && padIndex < kNumLooperPads) {
        auto& pad = audioPads_[static_cast<size_t>(padIndex - kNumMidiLooperPads)];
        if (pad.state == PadState::Empty) {
            pad.lengthBars = clampedBars;
        }
    }
}

void LooperEngine::setPlayingRt(bool shouldPlay) noexcept {
    isPlaying_ = shouldPlay;
}

void LooperEngine::stopAllRt() noexcept {
    isPlaying_ = false;
    transportSamplePos_ = 0;
    clickSamplesRemaining_ = 0;
    clickPhase_ = 0.0f;
    lastBeatIndex_ = -1;

    for (auto& pad : midiPads_) {
        if (pad.state == PadState::CountIn || pad.state == PadState::Recording) {
            pad.state = PadState::Empty;
            pad.eventCount = 0;
            pad.lengthSamples = 0;
        } else if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
            pad.state = PadState::Muted;
        }
        pad.countInRemainingSamples = 0;
        pad.playheadSample = 0;
    }

    for (auto& pad : audioPads_) {
        if (pad.state == PadState::CountIn || pad.state == PadState::Recording) {
            pad.state = PadState::Empty;
            pad.hasContent = false;
            pad.lengthSamples = 0;
        } else if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
            pad.state = PadState::Muted;
        }
        pad.countInRemainingSamples = 0;
        pad.playheadSample = 0;
    }
}

void LooperEngine::panicRt() noexcept {
    stopAllRt();
}

void LooperEngine::setBpmRt(double bpm) noexcept {
    if (std::isfinite(bpm) && bpm > 0.0) {
        bpm_ = std::clamp(bpm, 20.0, 300.0);
    }
}

void LooperEngine::setMetronomeEnabledRt(bool enabled) noexcept {
    metronomeEnabled_ = enabled;
}

void LooperEngine::setLoopEnabledRt(bool enabled) noexcept {
    loopEnabled_ = enabled;
}

void LooperEngine::applyBoundaryCrossfadeRt(AudioPadSlot& pad) noexcept {
    const int64_t bufferCap = static_cast<int64_t>(std::min(pad.left.size(), pad.right.size()));
    const int64_t len = std::min(pad.lengthSamples, bufferCap);
    if (!pad.hasContent || len <= 1) {
        return;
    }

    const int fadeLen = static_cast<int>(std::min<int64_t>(crossfadeSamples_, len / 2));
    if (fadeLen <= 0) {
        return;
    }

    const float denom = static_cast<float>(fadeLen);
    for (int i = 0; i < fadeLen; ++i) {
        const float fadeIn = static_cast<float>(i) / denom;
        const float fadeOut = static_cast<float>(fadeLen - 1 - i) / denom;

        const auto headIdx = static_cast<size_t>(i);
        const auto tailIdx = static_cast<size_t>(len - fadeLen + i);

        pad.left[headIdx] *= fadeIn;
        pad.right[headIdx] *= fadeIn;
        pad.left[tailIdx] *= fadeOut;
        pad.right[tailIdx] *= fadeOut;
    }
}

void LooperEngine::renderMetronomeSampleRt(float& outL, float& outR, bool isDownbeat) noexcept {
    if (clickSamplesRemaining_ <= 0) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }

    if (clickPhaseInc_ <= 0.0f && sampleRate_ > 0.0) {
        const float freq = isDownbeat ? kMetronomeDownbeatHz : kMetronomeBeatHz;
        clickPhaseInc_ = (2.0f * juce::MathConstants<float>::pi * freq)
                         / static_cast<float>(sampleRate_);
    }

    const int totalSamples = std::max(
        1,
        static_cast<int>(std::llround(static_cast<double>(kMetronomeDurationSeconds) * sampleRate_)));
    const float env = static_cast<float>(clickSamplesRemaining_) / static_cast<float>(totalSamples);
    const float shapedEnv = env * env;
    const float gain = (clickGain_ > 0.0f) ? clickGain_ : kMetronomeGain;
    const float sample = std::sin(clickPhase_) * gain * shapedEnv;

    clickPhase_ += clickPhaseInc_;
    if (clickPhase_ >= 2.0f * juce::MathConstants<float>::pi) {
        clickPhase_ -= 2.0f * juce::MathConstants<float>::pi;
    }
    --clickSamplesRemaining_;

    outL = sample;
    outR = sample;
}

StemExportResult LooperEngine::exportActiveStems(const juce::File& baseRecordingsDir) const {
    StemExportResult result{};

    const juce::String timestamp = juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S");
    const juce::File outDir = baseRecordingsDir.getChildFile(timestamp);
    const juce::Result dirRes = outDir.createDirectory();
    if (dirRes.failed()) {
        result.success = false;
        result.errorMessage = dirRes.getErrorMessage().toStdString();
        return result;
    }
    result.outputDirectory = outDir.getFullPathName().toStdString();

    const double safeSampleRate = (sampleRate_ > 0.0) ? sampleRate_ : kDefaultSampleRate;
    const double safeBpm = (bpm_ > 0.0) ? bpm_ : 120.0;

    juce::WavAudioFormat wavFormat;

    for (int i = 0; i < kNumAudioLooperPads; ++i) {
        const auto& pad = audioPads_[static_cast<size_t>(i)];
        if (!pad.hasContent || pad.lengthSamples <= 0) {
            continue;
        }

        const int64_t bufferCap = static_cast<int64_t>(std::min(pad.left.size(), pad.right.size()));
        const int numFrames = static_cast<int>(std::min<int64_t>(pad.lengthSamples, bufferCap));
        if (numFrames <= 0) {
            continue;
        }

        juce::AudioBuffer<float> buffer(2, numFrames);
        std::copy_n(pad.left.data(), static_cast<size_t>(numFrames), buffer.getWritePointer(0));
        std::copy_n(pad.right.data(), static_cast<size_t>(numFrames), buffer.getWritePointer(1));

        const juce::String filename = juce::String::formatted("pad_%02d_audio.wav", 9 + i);
        const juce::File wavFile = outDir.getChildFile(filename);
        if (wavFile.existsAsFile()) {
            wavFile.deleteFile();
        }

        auto fos = wavFile.createOutputStream();
        if (fos == nullptr || !fos->openedOk()) {
            result.success = false;
            result.errorMessage = "Failed to open WAV output file: " + wavFile.getFullPathName().toStdString();
            return result;
        }

        std::unique_ptr<juce::OutputStream> stream = std::move(fos);
        const auto options = juce::AudioFormatWriterOptions()
                                 .withSampleRate(safeSampleRate)
                                 .withNumChannels(2)
                                 .withBitsPerSample(24);
        auto writer = wavFormat.createWriterFor(stream, options);
        if (writer == nullptr) {
            result.success = false;
            result.errorMessage = "Failed to create 24-bit WAV writer for: " + wavFile.getFullPathName().toStdString();
            return result;
        }

        if (!writer->writeFromAudioSampleBuffer(buffer, 0, numFrames)) {
            result.success = false;
            result.errorMessage = "Failed writing WAV audio data to: " + wavFile.getFullPathName().toStdString();
            return result;
        }

        ++result.wavFilesWritten;
    }

    const int microsecondsPerQuarter = static_cast<int>(std::llround(60000000.0 / safeBpm));
    const double ticksPerSample = (safeBpm / 60.0) * static_cast<double>(kExportMidiPpqn) / safeSampleRate;

    for (int i = 0; i < kNumMidiLooperPads; ++i) {
        const auto& pad = midiPads_[static_cast<size_t>(i)];
        if (pad.eventCount <= 0 || pad.lengthSamples <= 0) {
            continue;
        }

        juce::MidiFile midiFile;
        midiFile.setTicksPerQuarterNote(kExportMidiPpqn);

        juce::MidiMessageSequence track;
        auto tempoEvent = juce::MidiMessage::tempoMetaEvent(microsecondsPerQuarter);
        tempoEvent.setTimeStamp(0.0);
        track.addEvent(tempoEvent);

        const int count = std::min(pad.eventCount, kMaxMidiEventsPerPad);
        for (int e = 0; e < count; ++e) {
            const auto& ev = pad.events[static_cast<size_t>(e)];
            const double tick = std::max(0.0, static_cast<double>(ev.sampleInLoop) * ticksPerSample);
            const uint8_t raw[3] = { ev.status, ev.data1, ev.data2 };
            const uint8_t msgType = static_cast<uint8_t>(ev.status & 0xF0u);
            const int msgLen = (msgType == 0xC0u || msgType == 0xD0u) ? 2 : 3;
            track.addEvent(juce::MidiMessage(raw, msgLen, tick));
        }

        const double endTick = std::max(0.0, static_cast<double>(pad.lengthSamples) * ticksPerSample);
        auto eotEvent = juce::MidiMessage::endOfTrack();
        eotEvent.setTimeStamp(endTick);
        track.addEvent(eotEvent);

        track.updateMatchedPairs();
        track.sort();
        midiFile.addTrack(track);

        const juce::String filename = juce::String::formatted("pad_%02d_midi.mid", 1 + i);
        const juce::File midFile = outDir.getChildFile(filename);
        if (midFile.existsAsFile()) {
            midFile.deleteFile();
        }

        auto fos = midFile.createOutputStream();
        if (fos == nullptr || !fos->openedOk()) {
            result.success = false;
            result.errorMessage = "Failed to open MIDI output file: " + midFile.getFullPathName().toStdString();
            return result;
        }

        if (!midiFile.writeTo(*fos, 1)) {
            result.success = false;
            result.errorMessage = "Failed writing MIDI file: " + midFile.getFullPathName().toStdString();
            return result;
        }
        fos->flush();
        ++result.midiFilesWritten;
    }

    result.success = true;
    return result;
}

} // namespace sector::looper
