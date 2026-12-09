#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace sector {

inline constexpr int kNumInstrumentStrips = 6;
inline constexpr int kNumAudioInputStrips = 2;
inline constexpr int kNumStrips = kNumInstrumentStrips + kNumAudioInputStrips; // 8
inline constexpr int kNumInsertSlots = 2;
inline constexpr int kNumMidiLooperPads = 8;   // Pads 0..7 (KeyLab Pads 1..8)
inline constexpr int kNumAudioLooperPads = 8;  // Pads 8..15 (KeyLab Pads 9..16)
inline constexpr int kNumLooperPads = kNumMidiLooperPads + kNumAudioLooperPads; // 16
inline constexpr double kDefaultSampleRate = 48000.0;
inline constexpr int kDefaultBlockSize = 128;

enum class StripType : uint8_t {
    Instrument = 0,
    MicInput = 1,
    HiZInput = 2
};

enum class VelocityCurve : uint8_t {
    Linear = 0,
    Soft = 1,
    Hard = 2,
    Fixed = 3
};

enum class PadState : uint8_t {
    Empty = 0,
    CountIn = 1,
    Recording = 2,
    Playing = 3,
    Overdubbing = 4,
    Muted = 5
};

enum class PadKind : uint8_t {
    Midi = 0,
    Audio = 1
};

struct RgbColor {
    uint8_t r = 0; // 0x00..0x1F (KeyLab 5-bit intensity)
    uint8_t g = 0;
    uint8_t b = 0;

    constexpr bool operator==(const RgbColor&) const = default;
};

// Canonical physical KeyLab Select button RGB colors (0x00..0x1F) matching the 8 UI sound tiles
// Bright (ON / armed) palette:
inline constexpr std::array<RgbColor, kNumStrips> kStripKeyLabColors = {{
    {0x1F, 0x14, 0x00}, // Strip 1: Warm Gold (#F59E0B) - Grand Piano
    {0x00, 0x1A, 0x1F}, // Strip 2: Electric Cyan (#06B6D4) - Electric Piano
    {0x17, 0x02, 0x1F}, // Strip 3: Royal Violet (#A855F7) - Strings / Pad
    {0x1F, 0x09, 0x00}, // Strip 4: Tangerine Orange (#F97316) - Organ / Keys
    {0x00, 0x1F, 0x0C}, // Strip 5: Emerald Mint (#10B981) - Bass / Lead Synth
    {0x1F, 0x01, 0x12}, // Strip 6: Magenta Pink (#EC4899) - Modern Synth
    {0x02, 0x0C, 0x1F}, // Strip 7: Sky Blue (#3B82F6) - Vocal Mic (In 1)
    {0x1F, 0x00, 0x00}  // Strip 8: Crimson Red (#EF4444) - Guitar/Bass Hi-Z (In 2)
}};

// Hue-accurate faded (OFF / unarmed) palette (~22% intensity, preserving exact UI channel hue):
inline constexpr std::array<RgbColor, kNumStrips> kStripKeyLabFadedColors = {{
    {0x07, 0x04, 0x00}, // Strip 1: Faded Warm Gold
    {0x00, 0x05, 0x07}, // Strip 2: Faded Electric Cyan
    {0x05, 0x00, 0x07}, // Strip 3: Faded Royal Violet
    {0x07, 0x02, 0x00}, // Strip 4: Faded Tangerine Orange
    {0x00, 0x07, 0x02}, // Strip 5: Faded Emerald Mint
    {0x07, 0x00, 0x04}, // Strip 6: Faded Magenta Pink
    {0x00, 0x03, 0x08}, // Strip 7: Faded Sky Blue
    {0x07, 0x00, 0x00}  // Strip 8: Faded Crimson Red
}};

inline constexpr std::array<const char*, kNumStrips> kStripHexColors = {{
    "#F59E0B", "#06B6D4", "#A855F7", "#F97316",
    "#10B981", "#EC4899", "#3B82F6", "#EF4444"
}};

struct KeyZoneConfig {
    int minNote = 21;        // A0 (88-key bottom)
    int maxNote = 108;       // C8 (88-key top)
    int octaveTranspose = 0; // -4..+4
    VelocityCurve velocityCurve = VelocityCurve::Linear;
    uint8_t fixedVelocity = 100;
};

struct StripConfig {
    int index = 0; // 0..7
    std::string name;
    std::string icon = "piano";
    std::string colorHex = "#F59E0B";
    StripType type = StripType::Instrument;
    std::string instrumentPlugin;       // AudioUnit/VST3 name for strips 0..5
    std::string instrumentStateBase64;  // Base64-encoded AudioUnit getStateInformation()
    std::array<std::string, kNumInsertSlots> insertPlugins{};
    std::array<std::string, kNumInsertSlots> insertStatesBase64{};
    float gain = 0.8f;       // 0.0..1.0
    float pan = 0.0f;        // -1.0..+1.0
    bool muted = false;
    bool soloed = false;
    bool armed = false;      // Instrument arm (0..5) or record arm (6..7)
    bool inputMonitoring = false; // Software input monitoring (6..7)
    KeyZoneConfig keyZone{};
};

struct RigStateConfig {
    std::string rigName = "Grand Piano";
    double bpm = 120.0;
    int beatsPerBar = 4;
    bool metronomeEnabled = false;
    bool multiLayerMode = false;
    bool loopEnabled = true;
    float masterGain = 0.85f;
    int defaultLoopBars = 4;
    int activeStripIndex = 0;
    std::array<StripConfig, kNumStrips> strips{};
    std::array<int, kNumLooperPads> padLengthBars{
        4, 4, 4, 4, 4, 4, 4, 4,
        4, 4, 4, 4, 4, 4, 4, 4
    };
};

// Lock-free control event pushed from MIDI/UI threads to Audio thread via AbstractFifo
enum class ControlCommandType : uint8_t {
    SetStripGain = 0,
    SetStripPan,
    SetStripMute,
    SetStripSolo,
    SetStripArmed,
    SetStripMonitoring,
    SetStripKeyZone,
    SetMasterGain,
    SetMultiLayerMode,
    SetMetronomeEnabled,
    SetLoopEnabled,
    SetTransportPlay,
    SetTransportStop,
    SetTransportRecord,
    SetBpm,
    TriggerLooperPad,
    ClearLooperPad,
    SetPadLengthBars,
    SelectActiveStrip,
    TriggerPanic
};

struct ControlCommand {
    ControlCommandType type = ControlCommandType::SetStripGain;
    int targetIndex = 0; // strip 0..7 or pad 0..15
    float floatValue = 0.0f;
    int intValue = 0;
    int intValue2 = 0;
    int intValue3 = 0;
    bool boolValue = false;
};

// Compact real-time MIDI event (zero heap allocation, fits 3-byte channel messages)
struct RtMidiEvent {
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
    uint8_t sourcePort = 0; // 0 = KeyLab MIDI, 1 = KeyLab DAW, 2 = Virtual UI Keyboard
    int sampleOffset = 0;
    int targetStrip = -1;   // -1 = route via armed strips; 0..5 = direct strip (MIDI looper playback)
};

// Lock-free telemetry published by Audio/Looper threads, read at 30 Hz by KeyLabBridge & UI
struct StripRuntimeTelemetry {
    std::atomic<float> gain{0.8f};
    std::atomic<float> pan{0.0f};
    std::atomic<float> peakLeft{0.0f};
    std::atomic<float> peakRight{0.0f};
    std::atomic<bool> muted{false};
    std::atomic<bool> soloed{false};
    std::atomic<bool> armed{false};
    std::atomic<bool> inputMonitoring{false};
    std::atomic<int> minNote{21};
    std::atomic<int> maxNote{108};
    std::atomic<int> octaveTranspose{0};
    std::atomic<uint8_t> velocityCurve{0};
    std::atomic<int> activeVoiceCount{0};
};

struct EngineTelemetry {
    std::array<StripRuntimeTelemetry, kNumStrips> strips{};
    std::atomic<float> masterGain{0.85f};
    std::atomic<float> masterPeakLeft{0.0f};
    std::atomic<float> masterPeakRight{0.0f};
    std::atomic<bool> isPlaying{false};
    std::atomic<bool> isRecording{false};
    std::atomic<bool> loopEnabled{true};
    std::atomic<bool> metronomeEnabled{false};
    std::atomic<bool> multiLayerMode{false};
    std::atomic<int> activeStripIndex{0};
    std::atomic<double> bpm{120.0};
    std::atomic<int> beatsPerBar{4};
    std::atomic<int> currentBar{1};
    std::atomic<int> currentBeat{1};
    std::atomic<double> beatPhase{0.0}; // 0.0..1.0 within current beat
    std::atomic<double> sampleRate{kDefaultSampleRate};
    std::atomic<int> blockSize{kDefaultBlockSize};
    std::atomic<int> activeInputChannels{0};
    std::atomic<int> activeOutputChannels{0};
    // Real-time 128-note keyboard activity bitmask (for 88-key visualizer)
    std::atomic<uint64_t> activeNotesLow{0};  // notes 0..63
    std::atomic<uint64_t> activeNotesHigh{0}; // notes 64..127
    // 16-pad looper telemetry
    std::array<std::atomic<uint8_t>, kNumLooperPads> padStates{};
    std::array<std::atomic<float>, kNumLooperPads> padProgress{};
    std::array<std::atomic<int>, kNumLooperPads> padBars{};
    std::array<std::atomic<int>, kNumLooperPads> padOwnerStrip{};
};

} // namespace sector
