#include "MidiLogic.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace sector::midi {

namespace {

uint8_t sanitizeLcdChar(char ch) noexcept {
    const auto byte = static_cast<unsigned char>(ch);
    if (byte >= 0x20 && byte <= 0x7E) {
        return static_cast<uint8_t>(byte);
    }
    return 0x20;
}

void appendSanitizedLine(std::vector<uint8_t>& out, std::string_view line) {
    const size_t count = std::min(line.size(), kLcdLineWidth);
    for (size_t i = 0; i < count; ++i) {
        out.push_back(sanitizeLcdChar(line[i]));
    }
}

} // namespace

std::vector<uint8_t> formatKeyLabLcdSysEx(std::string_view line1, std::string_view line2) {
    std::vector<uint8_t> sysex;
    sysex.reserve(13 + kLcdLineWidth * 2);

    // Arturia KeyLab MkII LCD SysEx header
    sysex.push_back(0xF0);
    sysex.push_back(0x00);
    sysex.push_back(0x20);
    sysex.push_back(0x6B);
    sysex.push_back(0x7F);
    sysex.push_back(0x42);
    sysex.push_back(0x04);
    sysex.push_back(0x00);
    sysex.push_back(0x60);

    // Line 1
    sysex.push_back(0x01);
    appendSanitizedLine(sysex, line1);
    sysex.push_back(0x00);

    // Line 2
    sysex.push_back(0x02);
    appendSanitizedLine(sysex, line2);
    sysex.push_back(0x00);

    sysex.push_back(0xF7);
    return sysex;
}

std::array<uint8_t, 14> formatKeyLabLedSysEx(uint8_t ledId, RgbColor color) {
    const uint8_t r = std::min(color.r, kMaxLedRgbValue);
    const uint8_t g = std::min(color.g, kMaxLedRgbValue);
    const uint8_t b = std::min(color.b, kMaxLedRgbValue);

    return {
        0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x16,
        ledId, r, g, b,
        0xF7
    };
}

RgbColor getPadLedColor(PadState state, bool pulseHigh) noexcept {
    switch (state) {
        case PadState::Empty:
            return kPadColorEmpty;
        case PadState::CountIn:
        case PadState::Recording:
            return pulseHigh ? kPadColorRecordingHi : kPadColorRecordingLo;
        case PadState::Playing:
            return kPadColorPlaying;
        case PadState::Overdubbing:
        case PadState::Muted:
            return kPadColorAmber;
    }
    return kPadColorEmpty;
}

std::string noteNumberToName(int noteNumber) {
    static constexpr std::array<const char*, 12> kNoteNames = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };

    const int clamped = std::clamp(noteNumber, 0, 127);
    const int pitchClass = clamped % 12;
    const int octave = (clamped / 12) - 1;
    return std::string(kNoteNames[static_cast<size_t>(pitchClass)]) + std::to_string(octave);
}

std::string formatKeySplitLabel(int minNote, int maxNote) {
    return noteNumberToName(minNote) + "-" + noteNumberToName(maxNote);
}

FilteredNoteResult filterAndTransformNote(int rawNote,
                                          uint8_t rawVelocity,
                                          bool isNoteOn,
                                          const KeyZoneConfig& zone) {
    FilteredNoteResult result;
    if (rawNote < zone.minNote || rawNote > zone.maxNote) {
        return result;
    }

    result.pass = true;
    result.noteNumber = std::clamp(rawNote + zone.octaveTranspose * 12, 0, 127);

    if (!isNoteOn || rawVelocity == 0) {
        result.velocity = 0;
        return result;
    }

    double shaped = static_cast<double>(rawVelocity);
    switch (zone.velocityCurve) {
        case VelocityCurve::Linear:
            break;
        case VelocityCurve::Soft:
            shaped = std::pow(static_cast<double>(rawVelocity) / 127.0, 0.65) * 127.0;
            break;
        case VelocityCurve::Hard:
            shaped = std::pow(static_cast<double>(rawVelocity) / 127.0, 1.55) * 127.0;
            break;
        case VelocityCurve::Fixed:
            shaped = static_cast<double>(zone.fixedVelocity);
            break;
    }

    const long rounded = std::lround(shaped);
    result.velocity = static_cast<uint8_t>(std::clamp(rounded, 1L, 127L));
    return result;
}

void SustainSpilloverTracker::reset() noexcept {
    soundingNotes_.fill(false);
    physicallyHeld_.fill(false);
    sustainDown_ = false;
    activeCount_ = 0;
}

bool SustainSpilloverTracker::processNoteOn(int transformedNote, bool stripArmed) noexcept {
    if (!stripArmed || transformedNote < 0 || transformedNote >= 128) {
        return false;
    }

    const auto idx = static_cast<size_t>(transformedNote);
    physicallyHeld_[idx] = true;
    if (!soundingNotes_[idx]) {
        soundingNotes_[idx] = true;
        ++activeCount_;
    }
    return true;
}

bool SustainSpilloverTracker::processNoteOff(int transformedNote) noexcept {
    if (transformedNote < 0 || transformedNote >= 128) {
        return false;
    }

    const auto idx = static_cast<size_t>(transformedNote);
    physicallyHeld_[idx] = false;
    if (!soundingNotes_[idx]) {
        return false;
    }

    if (!sustainDown_) {
        soundingNotes_[idx] = false;
        if (activeCount_ > 0) {
            --activeCount_;
        }
    }
    return true;
}

bool SustainSpilloverTracker::processSustainPedal(uint8_t cc64Value, bool stripArmed) noexcept {
    if (cc64Value >= 64) {
        if (!stripArmed) {
            return false;
        }
        sustainDown_ = true;
        return true;
    }

    if (!sustainDown_) {
        return false;
    }

    sustainDown_ = false;
    for (size_t i = 0; i < soundingNotes_.size(); ++i) {
        if (soundingNotes_[i] && !physicallyHeld_[i]) {
            soundingNotes_[i] = false;
            if (activeCount_ > 0) {
                --activeCount_;
            }
        }
    }
    return true;
}

float normalizedFromPitchBend(int pitchWheel14Bit) noexcept {
    const int clamped = std::clamp(pitchWheel14Bit, 0, 16383);
    return static_cast<float>(clamped) / 16383.0f;
}

float normalizedFromCc7Bit(int ccValue) noexcept {
    const int clamped = std::clamp(ccValue, 0, 127);
    return static_cast<float>(clamped) / 127.0f;
}

int decodeRelativeSignBit(int ccValue) noexcept {
    if (ccValue >= 0x01 && ccValue <= 0x3F) {
        return ccValue;
    }
    if (ccValue >= 0x41 && ccValue <= 0x7F) {
        return -(ccValue - 64);
    }
    return 0;
}

std::array<RtMidiEvent, 32> buildPanicMidiEvents() noexcept {
    std::array<RtMidiEvent, 32> events{};
    for (int ch = 0; ch < 16; ++ch) {
        const auto status = static_cast<uint8_t>(0xB0 | ch);
        events[static_cast<size_t>(ch * 2)] = RtMidiEvent{status, 123, 0, 0, 0, -1};
        events[static_cast<size_t>(ch * 2 + 1)] = RtMidiEvent{status, 64, 0, 0, 0, -1};
    }
    return events;
}

} // namespace sector::midi
