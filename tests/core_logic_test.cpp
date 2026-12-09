// Lightweight deterministic smoke tests for SECTOR core MIDI and looper math.

#include "LooperMath.h"
#include "MidiLogic.h"
#include "Types.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

void reportCheck(const char* name, bool ok, int& failures) {
    std::cout << (ok ? "[PASS] " : "[FAIL] ") << name << '\n';
    if (!ok) {
        ++failures;
    }
}

} // namespace

int main() {
    using namespace sector;
    using namespace sector::looper;
    using namespace sector::midi;

    int failures = 0;

    // 1. KeyLab LCD SysEx formatting
    const std::vector<uint8_t> expectedLcd = {
        0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x04, 0x00, 0x60, 0x01,
        'S', 'E', 'C', 'T', 'O', 'R',
        0x00, 0x02,
        'W', 'O', 'R', 'K', 'S', 'T', 'A', 'T', 'I', 'O', 'N',
        0x00, 0xF7
    };
    const auto actualLcd = formatKeyLabLcdSysEx("SECTOR", "WORKSTATION");
    reportCheck("KeyLab LCD SysEx formatting", actualLcd == expectedLcd, failures);

    // 2. KeyLab RGB LED SysEx formatting (confirming 0x1F clamping)
    const std::array<uint8_t, 14> expectedLed = {
        0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00,
        0x16, 0x22, 0x1F, 0x10, 0x05, 0xF7
    };
    const auto actualLed = formatKeyLabLedSysEx(kLedSelectBase, RgbColor{0xFF, 0x10, 0x05});
    reportCheck("KeyLab RGB LED SysEx formatting", actualLed == expectedLed, failures);

    // 3. MIDI key-zone split filtering and transpose
    KeyZoneConfig zone{};
    zone.minNote = 60;
    zone.maxNote = 84;
    zone.octaveTranspose = -1;
    const auto rejected = filterAndTransformNote(59, 100, true, zone);
    const auto accepted = filterAndTransformNote(64, 100, true, zone);
    reportCheck("MIDI key-zone split filtering and transpose",
                !rejected.pass && accepted.pass && accepted.noteNumber == 52,
                failures);

    // 4. Looper bar-to-sample length calculation
    const int64_t loopSamples = calculateLoopLengthSamples(4, 4, 120.0, 48000.0);
    reportCheck("Looper bar-to-sample length calculation",
                loopSamples == 384000,
                failures);

    // 5. Relative sign-bit encoder decoding
    reportCheck("Relative sign-bit encoder decoding",
                decodeRelativeSignBit(0x01) == 1 &&
                    decodeRelativeSignBit(0x05) == 5 &&
                    decodeRelativeSignBit(0x41) == -1 &&
                    decodeRelativeSignBit(0x44) == -4 &&
                    decodeRelativeSignBit(0x00) == 0 &&
                    decodeRelativeSignBit(0x40) == 0,
                failures);

    return failures == 0 ? 0 : 1;
}
