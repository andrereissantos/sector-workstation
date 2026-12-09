#pragma once

#include "Types.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sector::midi {

// Arturia KeyLab 88 MkII LED IDs
inline constexpr uint8_t kLedSelectBase = 0x22;     // Select 1..8 = 0x22..0x29
inline constexpr uint8_t kLedSelectMaster = 0x2A;   // Select 9 / Master = 0x2A
inline constexpr uint8_t kLedPadBase = 0x70;        // Pads 1..16 = 0x70..0x7F
inline constexpr uint8_t kLedTransportStop = 0x6C;
inline constexpr uint8_t kLedTransportPlay = 0x6D;
inline constexpr uint8_t kLedTransportRecord = 0x6E;
inline constexpr uint8_t kLedTransportLoop = 0x6F;

// KeyLab MkII RGB value ceiling (0x00..0x1F)
inline constexpr uint8_t kMaxLedRgbValue = 0x1F;
inline constexpr size_t kLcdLineWidth = 16;

// Pad RGB colors (0x00..0x1F)
inline constexpr RgbColor kPadColorEmpty       {0x04, 0x04, 0x04}; // Dim White
inline constexpr RgbColor kPadColorRecordingHi {0x1F, 0x00, 0x00}; // Pulsing Red (bright phase)
inline constexpr RgbColor kPadColorRecordingLo {0x06, 0x00, 0x00}; // Pulsing Red (dim phase)
inline constexpr RgbColor kPadColorPlaying     {0x00, 0x1F, 0x04}; // Solid Green
inline constexpr RgbColor kPadColorAmber       {0x1F, 0x0E, 0x00}; // Amber (overdub / muted)

// Format Arturia KeyLab MkII 32-char (2x16) LCD SysEx message:
// F0 00 20 6B 7F 42 04 00 60 01 <line1> 00 02 <line2> 00 F7
// Each line is truncated to at most 16 printable ASCII characters (0x20..0x7E).
std::vector<uint8_t> formatKeyLabLcdSysEx(std::string_view line1, std::string_view line2);

// Format Arturia KeyLab MkII RGB LED SysEx message (14 bytes total):
// F0 00 20 6B 7F 42 02 00 16 <LED_ID> <R> <G> <B> F7
// R, G, B are clamped to 0x00..0x1F.
std::array<uint8_t, 14> formatKeyLabLedSysEx(uint8_t ledId, RgbColor color);

// Helper to compute Pad RGB color for a given PadState and pulse phase (true = bright half).
RgbColor getPadLedColor(PadState state, bool pulseHigh) noexcept;

// Helper to format note number (0..127) as short name like "A0", "C4", "F#5", "C8"
std::string noteNumberToName(int noteNumber);

// Helper to format a key split range like "C2-B4"
std::string formatKeySplitLabel(int minNote, int maxNote);

// Pure deterministic MIDI note filtering & transformation for a channel strip key-zone.
struct FilteredNoteResult {
    bool pass = false;
    int noteNumber = 0;   // Transposed and clamped to 0..127
    uint8_t velocity = 0; // Curve-shaped 1..127 (or 0 for note-off)
};

// Evaluates whether a raw MIDI note passes the strip's key-zone [minNote, maxNote],
// applies octaveTranspose (clamped to 0..127), and shapes Note-On velocity via curve.
FilteredNoteResult filterAndTransformNote(int rawNote,
                                          uint8_t rawVelocity,
                                          bool isNoteOn,
                                          const KeyZoneConfig& zone);

// Real-time safe (zero-allocation) sustain spillover state tracker for one instrument strip.
// When a strip is disarmed while notes are held or CC64 (sustain) is active:
// - New Note-On messages are blocked.
// - Note-Off messages for currently sounding notes on this strip still pass through.
// - CC64 release (< 64) still passes through so sustained notes decay naturally with no stuck notes.
class SustainSpilloverTracker {
public:
    void reset() noexcept;

    bool processNoteOn(int transformedNote, bool stripArmed) noexcept;
    bool processNoteOff(int transformedNote) noexcept;
    bool processSustainPedal(uint8_t cc64Value, bool stripArmed) noexcept;

    int getActiveNoteCount() const noexcept { return activeCount_; }
    bool isSustainHeld() const noexcept { return sustainDown_; }

private:
    std::array<bool, 128> soundingNotes_{};
    std::array<bool, 128> physicallyHeld_{};
    bool sustainDown_ = false;
    int activeCount_ = 0;
};

// Map raw 14-bit MCU pitch-bend value (0..16383) or 7-bit CC (0..127) to normalized gain [0.0, 1.0].
float normalizedFromPitchBend(int pitchWheel14Bit) noexcept;
float normalizedFromCc7Bit(int ccValue) noexcept;

// Decode relative sign-bit MIDI encoder CC value:
// 0x01..0x3F -> +1..+63; 0x41..0x7F -> -1..-63; 0x00 or 0x40 -> 0.
int decodeRelativeSignBit(int ccValue) noexcept;

// Generates the 32 Panic messages: CC 123 (All Notes Off) and CC 64 = 0 across MIDI channels 1..16.
std::array<RtMidiEvent, 32> buildPanicMidiEvents() noexcept;

} // namespace sector::midi
