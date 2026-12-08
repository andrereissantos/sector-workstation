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

constexpr double kSeamCrossfadeSeconds = 0.020;    // 20 ms overlapping seam crossfade
constexpr double kAudioTailWrapSeconds = 0.180;    // 180 ms natural audio tail wrap over Bar 1
constexpr double kMidiPickupWindowSeconds = 0.080; // 80 ms early Bar-1 pickup during count-in
constexpr double kMidiTailOverlapSeconds = 0.250;  // 250 ms post-boundary MIDI release/sustain overlap

} // namespace

LooperEngine::LooperEngine() = default;

void LooperEngine::prepare(double sampleRate, int maxBlockSize) {
    juce::ignoreUnused(maxBlockSize);

    sampleRate_ = (std::isfinite(sampleRate) && sampleRate > 0.0)
                      ? sampleRate
                      : kDefaultSampleRate;
    crossfadeSamples_ = calculateCrossfadeSamples(sampleRate_);
    seamCrossfadeSamples_ = std::max(64, static_cast<int>(std::llround(kSeamCrossfadeSeconds * sampleRate_)));
    audioTailWrapSamples_ = std::max(256, static_cast<int>(std::llround(kAudioTailWrapSeconds * sampleRate_)));
    midiPickupWindowSamples_ = std::max(64, static_cast<int>(std::llround(kMidiPickupWindowSeconds * sampleRate_)));
    midiTailOverlapSamples_ = std::max(256, static_cast<int>(std::llround(kMidiTailOverlapSeconds * sampleRate_)));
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
        pad.pickupCount = 0;
        pad.recHeldNotes.fill(false);
        pad.recSustainDown = false;
        pad.tailCaptureRemainingSamples = 0;
        pad.tailWritePos = 0;
    }

    const auto frameCount = static_cast<size_t>(maxAudioPadFrames_);
    const auto preRollCount = static_cast<size_t>(seamCrossfadeSamples_);
    for (auto& pad : audioPads_) {
        pad.state = PadState::Empty;
        pad.lengthBars = 4;
        pad.lengthSamples = 0;
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.hasContent = false;
        pad.left.assign(frameCount, 0.0f);
        pad.right.assign(frameCount, 0.0f);
        pad.preRollLeft.assign(preRollCount, 0.0f);
        pad.preRollRight.assign(preRollCount, 0.0f);
        pad.preRollWritePos = 0;
        pad.preRollFilled = 0;
        pad.tailCaptureRemainingSamples = 0;
        pad.tailCaptureTotalSamples = 0;
        pad.tailWritePos = 0;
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

        // Helper to emit MIDI loop events in [segStart, segEnd)
        auto emitMidiSegment = [&](const MidiPadSlot& pad,
                                   int64_t segStart,
                                   int64_t segEnd,
                                   int blockOffsetBase) noexcept {
            for (int e = 0; e < pad.eventCount; ++e) {
                const auto& ev = pad.events[static_cast<size_t>(e)];
                if (ev.sampleInLoop >= segStart && ev.sampleInLoop < segEnd) {
                    if (outNumPlaybackMidi < kMaxEmittedMidiPerBlock) {
                        RtMidiEvent outEv{};
                        outEv.status = ev.status;
                        outEv.data1 = ev.data1;
                        outEv.data2 = ev.data2;
                        outEv.sourcePort = 0;
                        outEv.sampleOffset = std::clamp(
                            blockOffsetBase + static_cast<int>(ev.sampleInLoop - segStart),
                            0,
                            numSamples - 1);
                        outEv.targetStrip = pad.ownerStrip;
                        outPlaybackMidi[static_cast<size_t>(outNumPlaybackMidi++)] = outEv;
                    }
                }
            }
        };

        // 2. Process MIDI Pads (0..7, KeyLab Pads 1..8)
        for (auto& pad : midiPads_) {
            if (pad.state == PadState::Empty || pad.state == PadState::Muted) {
                continue;
            }

            int blockStartOffset = 0;
            if (pad.state == PadState::CountIn) {
                // Capture early human Bar-1 downbeat hits in the last ~80 ms of count-in
                if (pad.countInRemainingSamples <= midiPickupWindowSamples_
                    && incomingLiveMidi != nullptr && numIncomingMidi > 0) {
                    for (int i = 0; i < numIncomingMidi; ++i) {
                        const RtMidiEvent& inEv = incomingLiveMidi[i];
                        if (inEv.sourcePort == 1) continue;
                        const uint8_t msgType = inEv.status & 0xF0;
                        const bool isNoteOn = (msgType == 0x90 && inEv.data2 > 0);
                        const bool isSustainDown = (msgType == 0xB0 && inEv.data1 == 64 && inEv.data2 >= 64);
                        if ((isNoteOn || isSustainDown) && pad.pickupCount < kMaxPickupMidiEvents) {
                            pad.pickupEvents[static_cast<size_t>(pad.pickupCount++)] = RecordedMidiEvent{
                                0, inEv.status, inEv.data1, inEv.data2
                            };
                        }
                    }
                }

                if (pad.countInRemainingSamples > numSamples) {
                    pad.countInRemainingSamples -= numSamples;
                    continue;
                }

                blockStartOffset = std::max(0, pad.countInRemainingSamples);
                pad.countInRemainingSamples = 0;
                pad.state = PadState::Recording;
                pad.eventCount = 0;
                pad.playheadSample = 0;
                pad.recHeldNotes.fill(false);
                pad.recSustainDown = false;
                pad.tailCaptureRemainingSamples = 0;
                pad.tailWritePos = 0;
                pad.lengthSamples = calculateLoopLengthSamples(pad.lengthBars, beatsPerBar_, bpm_, sampleRate_);
                if (pad.lengthSamples <= 0) {
                    pad.state = PadState::Empty;
                    pad.pickupCount = 0;
                    continue;
                }

                // Commit any early Bar-1 pickup hits cleanly at sampleInLoop = 0
                for (int p = 0; p < pad.pickupCount && pad.eventCount < kMaxMidiEventsPerPad; ++p) {
                    const auto& pe = pad.pickupEvents[static_cast<size_t>(p)];
                    pad.events[static_cast<size_t>(pad.eventCount++)] = pe;
                    const uint8_t t = pe.status & 0xF0;
                    if (t == 0x90 && pe.data2 > 0 && pe.data1 < 128) {
                        pad.recHeldNotes[static_cast<size_t>(pe.data1)] = true;
                    } else if (t == 0xB0 && pe.data1 == 64 && pe.data2 >= 64) {
                        pad.recSustainDown = true;
                    }
                }
                pad.pickupCount = 0;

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
                    emitMidiSegment(pad, curPlayhead, curPlayhead + chunk, curBlockOffset);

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

                // Capture post-boundary MIDI tail releases (Note-Off & CC64 release) during first ~250 ms
                // after Recording wraps into Playing so chords overlap smoothly into Bar 1 without dry cutting.
                if (pad.tailCaptureRemainingSamples > 0) {
                    if (incomingLiveMidi != nullptr && numIncomingMidi > 0) {
                        for (int i = 0; i < numIncomingMidi; ++i) {
                            const RtMidiEvent& inEv = incomingLiveMidi[i];
                            if (inEv.sourcePort == 1) continue;
                            const uint8_t msgType = inEv.status & 0xF0;
                            const bool isNoteOff = (msgType == 0x80) || (msgType == 0x90 && inEv.data2 == 0);
                            const bool isSustainUp = (msgType == 0xB0 && inEv.data1 == 64 && inEv.data2 < 64);

                            if (isNoteOff && inEv.data1 < 128 && pad.recHeldNotes[static_cast<size_t>(inEv.data1)]) {
                                pad.recHeldNotes[static_cast<size_t>(inEv.data1)] = false;
                                if (pad.eventCount < kMaxMidiEventsPerPad) {
                                    const int64_t relPos = std::clamp<int64_t>(
                                        pad.tailWritePos + std::clamp(inEv.sampleOffset, 0, numSamples - 1),
                                        1,
                                        pad.lengthSamples - 1);
                                    pad.events[static_cast<size_t>(pad.eventCount++)] = RecordedMidiEvent{
                                        relPos, inEv.status, inEv.data1, 0
                                    };
                                }
                            } else if (isSustainUp && pad.recSustainDown) {
                                pad.recSustainDown = false;
                                if (pad.eventCount < kMaxMidiEventsPerPad) {
                                    const int64_t relPos = std::clamp<int64_t>(
                                        pad.tailWritePos + std::clamp(inEv.sampleOffset, 0, numSamples - 1),
                                        1,
                                        pad.lengthSamples - 1);
                                    pad.events[static_cast<size_t>(pad.eventCount++)] = RecordedMidiEvent{
                                        relPos, inEv.status, 64, 0
                                    };
                                }
                            }
                        }
                    }

                    pad.tailWritePos += activeSamples;
                    pad.tailCaptureRemainingSamples -= activeSamples;
                    if (pad.tailCaptureRemainingSamples <= 0) {
                        pad.tailCaptureRemainingSamples = 0;
                        finalizeMidiTailReleasesRt(pad);
                    }
                }
            }

            // Capture live incoming MIDI during Recording or Overdubbing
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
                        if (pad.state == PadState::Recording) {
                            const uint8_t msgType = inEv.status & 0xF0;
                            if (msgType == 0x90 && inEv.data2 > 0 && inEv.data1 < 128) {
                                pad.recHeldNotes[static_cast<size_t>(inEv.data1)] = true;
                            } else if ((msgType == 0x80 || (msgType == 0x90 && inEv.data2 == 0)) && inEv.data1 < 128) {
                                pad.recHeldNotes[static_cast<size_t>(inEv.data1)] = false;
                            } else if (msgType == 0xB0 && inEv.data1 == 64) {
                                pad.recSustainDown = (inEv.data2 >= 64);
                            }
                        }
                    }
                }
            }

            // Advance MIDI pad playhead and handle sample-accurate wrap transitions
            const int64_t prevPlayhead = pad.playheadSample;
            pad.playheadSample += activeSamples;
            if (pad.playheadSample >= pad.lengthSamples) {
                if (pad.state == PadState::Recording) {
                    if (loopEnabled_) {
                        const int64_t postWrapSamples = pad.playheadSample - pad.lengthSamples;
                        const int wrapBlockOffset = blockStartOffset + static_cast<int>(pad.lengthSamples - prevPlayhead);
                        pad.state = PadState::Playing;
                        pad.playheadSample = postWrapSamples % pad.lengthSamples;

                        // Open 250 ms post-loop MIDI release overlap window so held chords decay into Bar 1
                        pad.tailCaptureRemainingSamples = static_cast<int>(
                            std::min<int64_t>(midiTailOverlapSamples_, std::max<int64_t>(1, pad.lengthSamples / 4)));
                        pad.tailWritePos = pad.playheadSample;

                        // CRITICAL: Immediately emit any recorded [0, postWrapSamples) Bar-1 downbeat events
                        // on THIS exact block so the first loop restart never drops or delays Bar 1!
                        if (postWrapSamples > 0) {
                            emitMidiSegment(pad, 0, pad.playheadSample, wrapBlockOffset);
                        }
                    } else {
                        finalizeMidiTailReleasesRt(pad);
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
        const int preRollCap = seamCrossfadeSamples_;
        for (auto& pad : audioPads_) {
            if (pad.state == PadState::Empty || pad.state == PadState::Muted) {
                continue;
            }

            const int64_t bufferCap = static_cast<int64_t>(std::min(pad.left.size(), pad.right.size()));
            if (bufferCap <= 0) {
                continue;
            }

            for (int s = 0; s < numSamples; ++s) {
                const float dryL = (inL != nullptr) ? inL[s] : 0.0f;
                const float dryR = (inR != nullptr) ? inR[s] : 0.0f;

                if (pad.state == PadState::CountIn) {
                    // Continuously capture 20 ms pre-roll ring buffer right before Bar 1 sample 0
                    // so the loop seam can use a true overlapping equal-power crossfade with ZERO silence dip!
                    if (preRollCap > 0 && static_cast<int>(pad.preRollLeft.size()) >= preRollCap) {
                        const auto prIdx = static_cast<size_t>(pad.preRollWritePos);
                        pad.preRollLeft[prIdx] = dryL;
                        pad.preRollRight[prIdx] = dryR;
                        pad.preRollWritePos = (pad.preRollWritePos + 1) % preRollCap;
                        if (pad.preRollFilled < preRollCap) {
                            ++pad.preRollFilled;
                        }
                    }

                    if (pad.countInRemainingSamples > 0) {
                        --pad.countInRemainingSamples;
                        if (pad.countInRemainingSamples == 0) {
                            const int64_t targetLen = calculateLoopLengthSamples(pad.lengthBars, beatsPerBar_, bpm_, sampleRate_);
                            pad.lengthSamples = std::min<int64_t>(
                                targetLen,
                                std::min<int64_t>(maxAudioPadFrames_, bufferCap));
                            pad.playheadSample = 0;
                            pad.hasContent = false;
                            pad.tailCaptureRemainingSamples = 0;
                            pad.tailCaptureTotalSamples = 0;
                            pad.tailWritePos = 0;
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
                        // Blend natural post-loop decay tail (180 ms smooth cosine fade-out) into
                        // the start of Bar 1 on the very first playback pass right after Recording finishes.
                        // This eliminates dry cutting when chords/notes/reverb ring across the bar line!
                        if (pad.tailCaptureRemainingSamples > 0 && pad.tailCaptureTotalSamples > 0) {
                            const int elapsed = pad.tailCaptureTotalSamples - pad.tailCaptureRemainingSamples;
                            const float progress = static_cast<float>(elapsed) / static_cast<float>(pad.tailCaptureTotalSamples);
                            const float tailWeight = 0.5f * (1.0f + std::cos(juce::MathConstants<float>::pi * progress));
                            const auto twIdx = static_cast<size_t>(pad.tailWritePos % pad.lengthSamples);
                            pad.left[twIdx] += dryL * tailWeight;
                            pad.right[twIdx] += dryR * tailWeight;
                            ++pad.tailWritePos;
                            --pad.tailCaptureRemainingSamples;
                        }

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

                        if (pad.state == PadState::Playing) {
                            // Capture up to 180 ms of natural live decay/reverb tail wrapped over Bar 1
                            const int tailLen = static_cast<int>(
                                std::min<int64_t>(audioTailWrapSamples_, std::max<int64_t>(1, pad.lengthSamples / 4)));
                            pad.tailCaptureTotalSamples = tailLen;
                            pad.tailCaptureRemainingSamples = tailLen;
                            pad.tailWritePos = 0;
                        } else {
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
                pad.pickupCount = 0;
                pad.recHeldNotes.fill(false);
                pad.recSustainDown = false;
                pad.tailCaptureRemainingSamples = 0;
                pad.tailWritePos = 0;
                pad.playheadSample = 0;
                pad.state = PadState::CountIn;
                isPlaying_ = true;
                break;

            case PadState::CountIn:
                pad.state = PadState::Empty;
                pad.countInRemainingSamples = 0;
                pad.playheadSample = 0;
                pad.eventCount = 0;
                pad.pickupCount = 0;
                break;

            case PadState::Recording:
                if (pad.playheadSample > 0 && pad.playheadSample < pad.lengthSamples) {
                    pad.lengthSamples = pad.playheadSample;
                }
                pad.tailCaptureRemainingSamples = static_cast<int>(
                    std::min<int64_t>(midiTailOverlapSamples_, std::max<int64_t>(1, pad.lengthSamples / 4)));
                pad.tailWritePos = 0;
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
            pad.preRollWritePos = 0;
            pad.preRollFilled = 0;
            pad.tailCaptureRemainingSamples = 0;
            pad.tailCaptureTotalSamples = 0;
            pad.tailWritePos = 0;
            pad.state = PadState::CountIn;
            isPlaying_ = true;
            break;

        case PadState::CountIn:
            pad.state = PadState::Empty;
            pad.countInRemainingSamples = 0;
            pad.playheadSample = 0;
            pad.hasContent = false;
            pad.preRollFilled = 0;
            break;

        case PadState::Recording:
            if (pad.playheadSample > 0 && pad.playheadSample < pad.lengthSamples) {
                pad.lengthSamples = pad.playheadSample;
            }
            applyBoundaryCrossfadeRt(pad);
            pad.tailCaptureTotalSamples = static_cast<int>(
                std::min<int64_t>(audioTailWrapSamples_, std::max<int64_t>(1, pad.lengthSamples / 4)));
            pad.tailCaptureRemainingSamples = pad.tailCaptureTotalSamples;
            pad.tailWritePos = 0;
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
        pad.pickupCount = 0;
        pad.recHeldNotes.fill(false);
        pad.recSustainDown = false;
        pad.tailCaptureRemainingSamples = 0;
    } else {
        auto& pad = audioPads_[static_cast<size_t>(padIndex - kNumMidiLooperPads)];
        pad.state = PadState::Empty;
        pad.lengthSamples = 0;
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.hasContent = false;
        pad.preRollFilled = 0;
        pad.tailCaptureRemainingSamples = 0;
    }
}

void LooperEngine::setPadLengthBarsRt(int padIndex, int bars) noexcept {
    const int clamped = clampLoopBars(bars);

    if (padIndex == -1) {
        for (auto& pad : midiPads_) {
            if (pad.state == PadState::Empty) {
                pad.lengthBars = clamped;
            }
        }
        for (auto& pad : audioPads_) {
            if (pad.state == PadState::Empty) {
                pad.lengthBars = clamped;
            }
        }
        return;
    }

    if (padIndex < 0 || padIndex >= kNumLooperPads) {
        return;
    }

    if (padIndex < kNumMidiLooperPads) {
        midiPads_[static_cast<size_t>(padIndex)].lengthBars = clamped;
    } else {
        audioPads_[static_cast<size_t>(padIndex - kNumMidiLooperPads)].lengthBars = clamped;
    }
}

void LooperEngine::setPlayingRt(bool shouldPlay) noexcept {
    isPlaying_ = shouldPlay;
    if (!shouldPlay) {
        stopAllRt();
    }
}

void LooperEngine::stopAllRt() noexcept {
    isPlaying_ = false;
    transportSamplePos_ = 0;
    lastBeatIndex_ = -1;
    clickSamplesRemaining_ = 0;

    for (auto& pad : midiPads_) {
        if (pad.state == PadState::CountIn || pad.state == PadState::Recording) {
            pad.state = PadState::Empty;
            pad.eventCount = 0;
            pad.lengthSamples = 0;
        } else if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
            pad.state = PadState::Muted;
        }
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.pickupCount = 0;
        pad.tailCaptureRemainingSamples = 0;
    }

    for (auto& pad : audioPads_) {
        if (pad.state == PadState::CountIn || pad.state == PadState::Recording) {
            pad.state = PadState::Empty;
            pad.hasContent = false;
            pad.lengthSamples = 0;
        } else if (pad.state == PadState::Playing || pad.state == PadState::Overdubbing) {
            pad.state = PadState::Muted;
        }
        pad.playheadSample = 0;
        pad.countInRemainingSamples = 0;
        pad.preRollFilled = 0;
        pad.tailCaptureRemainingSamples = 0;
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

void LooperEngine::finalizeMidiTailReleasesRt(MidiPadSlot& pad) noexcept {
    if (pad.lengthSamples <= 1) {
        pad.recHeldNotes.fill(false);
        pad.recSustainDown = false;
        return;
    }

    const int64_t safeReleasePos = std::clamp<int64_t>(
        pad.tailWritePos,
        1,
        pad.lengthSamples - 1);

    for (size_t note = 0; note < 128; ++note) {
        if (pad.recHeldNotes[note]) {
            pad.recHeldNotes[note] = false;
            if (pad.eventCount < kMaxMidiEventsPerPad) {
                pad.events[static_cast<size_t>(pad.eventCount++)] = RecordedMidiEvent{
                    safeReleasePos,
                    0x80,
                    static_cast<uint8_t>(note),
                    0
                };
            }
        }
    }

    if (pad.recSustainDown) {
        pad.recSustainDown = false;
        if (pad.eventCount < kMaxMidiEventsPerPad) {
            pad.events[static_cast<size_t>(pad.eventCount++)] = RecordedMidiEvent{
                safeReleasePos,
                0xB0,
                64,
                0
            };
        }
    }
}

// True overlapping equal-power seam crossfade (20 ms) using the captured pre-roll audio
// right before Bar 1 sample 0. Unlike a fade-to-zero dip, this preserves continuous energy
// (cos^2 + sin^2 = 1.0) right across the loop restart seam with zero click and zero dry cut.
void LooperEngine::applyBoundaryCrossfadeRt(AudioPadSlot& pad) noexcept {
    const int64_t bufferCap = static_cast<int64_t>(std::min(pad.left.size(), pad.right.size()));
    const int64_t len = std::min(pad.lengthSamples, bufferCap);
    if (!pad.hasContent || len <= 1) {
        return;
    }

    const int preRollCap = static_cast<int>(std::min(pad.preRollLeft.size(), pad.preRollRight.size()));
    const int availablePreRoll = std::min(pad.preRollFilled, preRollCap);
    const int fadeLen = static_cast<int>(std::min<int64_t>(
        std::max(crossfadeSamples_, seamCrossfadeSamples_),
        len / 4));
    if (fadeLen <= 1) {
        return;
    }

    const float halfPi = juce::MathConstants<float>::halfPi;
    const float denom = static_cast<float>(fadeLen - 1);

    if (availablePreRoll >= fadeLen) {
        // Blend the last fadeLen samples of the loop seamlessly into the pre-roll audio
        // that immediately preceded sample 0 (so sample[len - 1] flows continuously into sample[0]).
        const int startPreRollIdx = (pad.preRollWritePos - fadeLen + preRollCap) % preRollCap;
        for (int i = 0; i < fadeLen; ++i) {
            const float t = static_cast<float>(i) / denom;
            const float fadeOut = std::cos(t * halfPi); // 1.0 -> 0.0 (equal-power)
            const float fadeIn = std::sin(t * halfPi);  // 0.0 -> 1.0 (equal-power)

            const auto tailIdx = static_cast<size_t>(len - fadeLen + i);
            const auto preIdx = static_cast<size_t>((startPreRollIdx + i) % preRollCap);

            pad.left[tailIdx] = pad.left[tailIdx] * fadeOut + pad.preRollLeft[preIdx] * fadeIn;
            pad.right[tailIdx] = pad.right[tailIdx] * fadeOut + pad.preRollRight[preIdx] * fadeIn;
        }
    } else {
        // Fallback if no pre-roll was captured: overlap-blend tail into head smoothly (no dip to zero)
        for (int i = 0; i < fadeLen; ++i) {
            const float t = static_cast<float>(i) / denom;
            const float fadeOut = std::cos(t * halfPi);
            const float fadeIn = std::sin(t * halfPi);

            const auto headIdx = static_cast<size_t>(i);
            const auto tailIdx = static_cast<size_t>(len - fadeLen + i);

            const float tailL = pad.left[tailIdx];
            const float tailR = pad.right[tailIdx];
            pad.left[headIdx] = pad.left[headIdx] * fadeIn + tailL * fadeOut;
            pad.right[headIdx] = pad.right[headIdx] * fadeIn + tailR * fadeOut;
            pad.left[tailIdx] = tailL * fadeOut;
            pad.right[tailIdx] = tailR * fadeOut;
        }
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
    const auto dirRes = outDir.createDirectory();
    if (dirRes.failed()) {
        result.errorMessage = "Failed to create export directory: " + dirRes.getErrorMessage().toStdString();
        return result;
    }

    result.outputDirectory = outDir.getFullPathName().toStdString();

    juce::WavAudioFormat wavFormat;

    for (int i = 0; i < kNumAudioLooperPads; ++i) {
        const auto& pad = audioPads_[static_cast<size_t>(i)];
        if (!pad.hasContent || pad.lengthSamples <= 0) {
            continue;
        }

        const int64_t cap = static_cast<int64_t>(std::min(pad.left.size(), pad.right.size()));
        const int framesToWrite = static_cast<int>(std::min(pad.lengthSamples, cap));
        if (framesToWrite <= 0) {
            continue;
        }

        const int padNumber = kNumMidiLooperPads + i + 1; // 09..16
        const juce::String fileName = "pad_" + juce::String(padNumber).paddedLeft('0', 2) + "_audio.wav";
        const juce::File wavFile = outDir.getChildFile(fileName);
        wavFile.deleteFile();

        auto stream = std::unique_ptr<juce::OutputStream>(wavFile.createOutputStream());
        if (stream == nullptr) {
            result.errorMessage = "Failed to open WAV output stream: " + wavFile.getFullPathName().toStdString();
            return result;
        }

        auto options = juce::AudioFormatWriterOptions()
                           .withSampleRate(sampleRate_)
                           .withNumChannels(2)
                           .withBitsPerSample(24);
        auto writer = wavFormat.createWriterFor(stream, options);
        if (writer == nullptr) {
            result.errorMessage = "Failed to create 24-bit WAV writer for: " + wavFile.getFullPathName().toStdString();
            return result;
        }

        const float* channels[2] = {pad.left.data(), pad.right.data()};
        if (!writer->writeFromFloatArrays(channels, 2, framesToWrite)) {
            result.errorMessage = "Failed writing WAV samples for: " + wavFile.getFullPathName().toStdString();
            return result;
        }

        ++result.wavFilesWritten;
    }

    const double safeBpm = (bpm_ > 0.0) ? bpm_ : 120.0;
    const double safeSampleRate = (sampleRate_ > 0.0) ? sampleRate_ : kDefaultSampleRate;
    const double microsecondsPerQuarter = 60000000.0 / safeBpm;
    const double ticksPerSample = (static_cast<double>(kExportMidiPpqn) * safeBpm) / (60.0 * safeSampleRate);

    for (int i = 0; i < kNumMidiLooperPads; ++i) {
        const auto& pad = midiPads_[static_cast<size_t>(i)];
        if (pad.eventCount <= 0 || pad.lengthSamples <= 0) {
            continue;
        }

        juce::MidiMessageSequence track;
        track.addEvent(juce::MidiMessage::tempoMetaEvent(static_cast<int>(std::llround(microsecondsPerQuarter))), 0.0);

        for (int e = 0; e < pad.eventCount; ++e) {
            const auto& ev = pad.events[static_cast<size_t>(e)];
            const double tickPos = std::max(0.0, static_cast<double>(ev.sampleInLoop) * ticksPerSample);
            const uint8_t msgType = ev.status & 0xF0;

            juce::MidiMessage midiMsg;
            if (msgType == 0xC0 || msgType == 0xD0) {
                midiMsg = juce::MidiMessage(ev.status, ev.data1);
            } else {
                midiMsg = juce::MidiMessage(ev.status, ev.data1, ev.data2);
            }
            track.addEvent(midiMsg, tickPos);
        }

        track.sort();
        track.updateMatchedPairs();

        juce::MidiFile midiFile;
        midiFile.setTicksPerQuarterNote(kExportMidiPpqn);
        midiFile.addTrack(track);

        const int padNumber = i + 1; // 01..08
        const juce::String fileName = "pad_" + juce::String(padNumber).paddedLeft('0', 2) + "_midi.mid";
        const juce::File midFile = outDir.getChildFile(fileName);
        midFile.deleteFile();

        auto stream = midFile.createOutputStream();
        if (stream == nullptr || !midiFile.writeTo(*stream)) {
            result.errorMessage = "Failed writing MIDI stem: " + midFile.getFullPathName().toStdString();
            return result;
        }

        ++result.midiFilesWritten;
    }

    result.success = true;
    return result;
}

} // namespace sector::looper
