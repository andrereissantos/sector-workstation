// Headless integration tests for Sector Workstation M1 MIDI abstraction,
// controller profiles, MIDI Learn engine, and SPSC-isolated MidiControllerManager.

#include "AppSettings.h"
#include "KeyLabBridge.h"
#include "MidiControllerManager.h"
#include "MidiControllerProfile.h"
#include "MidiLearnMap.h"
#include "MidiLogic.h"
#include "RigBankManager.h"
#include "RigConfig.h"
#include "Types.h"

#include <juce_events/juce_events.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using namespace sector;
using namespace sector::midi;

void reportCheck(const char* name, bool ok, int& failures) {
    std::cout << (ok ? "[PASS] " : "[FAIL] ") << name << '\n';
    if (!ok) {
        ++failures;
    }
}

bool approxEqual(float a, float b, float eps = 0.01f) {
    return std::fabs(a - b) <= eps;
}

void runKeyLab88Mk2ProfileTests(int& failures) {
    KeyLab88Mk2Profile profile;
    EngineTelemetry telemetry;

    reportCheck("KeyLab88Mk2 identity & port matching",
                profile.id() == "keylab_88_mk2" &&
                    profile.hasLcdDisplay() &&
                    profile.matchesMidiPort("KeyLab mkII 88 MIDI") &&
                    profile.matchesDawPort("KeyLab mkII 88 DAW") &&
                    !profile.matchesMidiPort("KeyLab mkII 88 DAW") &&
                    !profile.matchesMidiPort("MiniLab3 MIDI") &&
                    !profile.matchesDawPort("Scarlett 2i2 USB"),
                failures);

    // 1. All 16 MPC pad remaps on Ch 10 (36..51 bottom-left -> top-right)
    bool allPadsOk = true;
    for (int note = 36; note <= 51; ++note) {
        const int rawIdx = note - 36;
        const int expectedPad = (3 - (rawIdx / 4)) * 4 + (rawIdx % 4);
        const std::array<uint8_t, 3> msg = {0x99, static_cast<uint8_t>(note), 0x7F};
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
        const auto res = profile.decodeMidiMessage(msg.data(), 3, false, state);
        if (!res.handled || !res.hasRtCommand ||
            res.rtCommand.type != ControlCommandType::TriggerLooperPad ||
            res.rtCommand.targetIndex != expectedPad) {
            allPadsOk = false;
            break;
        }
    }
    reportCheck("KeyLab88Mk2 4x4 pad row-flip mapping (notes 36..51)", allPadsOk, failures);

    // 2. Factory fader CCs {73, 75, 79, 72, 80, 81, 82, 83} + Master CC 85
    {
        constexpr std::array<uint8_t, 8> kFaderCcs = {73, 75, 79, 72, 80, 81, 82, 83};
        bool fadersOk = true;
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
        for (size_t i = 0; i < kFaderCcs.size(); ++i) {
            const std::array<uint8_t, 3> msg = {0xB0, kFaderCcs[i], 0x7F};
            const auto res = profile.decodeMidiMessage(msg.data(), 3, false, state);
            if (!res.hasRtCommand ||
                res.rtCommand.type != ControlCommandType::SetStripGain ||
                res.rtCommand.targetIndex != static_cast<int>(i) ||
                !approxEqual(res.rtCommand.floatValue, 1.0f)) {
                fadersOk = false;
                break;
            }
        }
        const std::array<uint8_t, 3> masterMsg = {0xB0, 85, 64};
        const auto masterRes = profile.decodeMidiMessage(masterMsg.data(), 3, false, state);
        fadersOk = fadersOk && masterRes.hasRtCommand &&
                   masterRes.rtCommand.type == ControlCommandType::SetMasterGain &&
                   approxEqual(masterRes.rtCommand.floatValue, 64.0f / 127.0f);
        reportCheck("KeyLab88Mk2 factory faders & master CC 85", fadersOk, failures);
    }

    // 3. Playable MIDI pass-through (note, sustain, pitch bend)
    {
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
        const std::array<uint8_t, 3> noteMsg = {0x90, 0x3C, 0x64};
        const std::array<uint8_t, 3> susMsg = {0xB0, 0x40, 0x7F};
        const std::array<uint8_t, 3> pbMsg = {0xE0, 0x00, 0x40};
        const auto r1 = profile.decodeMidiMessage(noteMsg.data(), 3, false, state);
        const auto r2 = profile.decodeMidiMessage(susMsg.data(), 3, false, state);
        const auto r3 = profile.decodeMidiMessage(pbMsg.data(), 3, false, state);
        reportCheck("KeyLab88Mk2 playable MIDI pass-through",
                    r1.hasRtMidi && r1.rtMidi.status == 0x90 && r1.rtMidi.data1 == 0x3C &&
                        r2.hasRtMidi && r2.rtMidi.status == 0xB0 && r2.rtMidi.data1 == 0x40 &&
                        r3.hasRtMidi && r3.rtMidi.status == 0xE0,
                    failures);
    }

    // 4. DAW MCU Pitch-Wheel faders (Ch 1..8 -> strip 0..7, Ch 9 -> Master) + fader touch suppression
    {
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
        const std::array<uint8_t, 3> strip3Pb = {0xE2, 0x00, 0x40}; // Ch 3 center
        const std::array<uint8_t, 3> masterPb = {0xE8, 0x7F, 0x7F}; // Ch 9 max
        const std::array<uint8_t, 3> touchMsg = {0x90, 0x68, 0x7F}; // Fader touch 1

        const auto rStrip = profile.decodeMidiMessage(strip3Pb.data(), 3, true, state);
        const auto rMaster = profile.decodeMidiMessage(masterPb.data(), 3, true, state);
        const auto rTouch = profile.decodeMidiMessage(touchMsg.data(), 3, true, state);

        reportCheck("KeyLab88Mk2 DAW MCU pitch faders & fader-touch suppression",
                    rStrip.hasRtCommand && rStrip.rtCommand.type == ControlCommandType::SetStripGain &&
                        rStrip.rtCommand.targetIndex == 2 && !rStrip.queueDawDebugLog &&
                        rMaster.hasRtCommand && rMaster.rtCommand.type == ControlCommandType::SetMasterGain &&
                        approxEqual(rMaster.rtCommand.floatValue, 1.0f) &&
                        !rTouch.queueDawDebugLog && !rTouch.hasRtCommand,
                    failures);
    }

    // 5. HUI zone + switch & Multi SysEx 0x2A
    {
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
        const std::array<uint8_t, 3> huiZone = {0xB0, 0x0F, 0x0E};
        const std::array<uint8_t, 3> huiPlay = {0xB0, 0x2F, 0x44};
        profile.decodeMidiMessage(huiZone.data(), 3, true, state);
        const auto rPlay = profile.decodeMidiMessage(huiPlay.data(), 3, true, state);

        const std::array<uint8_t, 12> multiSysex = {
            0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x16, 0x2A, 0x7F, 0xF7
        };
        const auto rMulti = profile.decodeMidiMessage(multiSysex.data(), 12, false, state);

        reportCheck("KeyLab88Mk2 HUI transport & 0x2A Multi SysEx",
                    rPlay.hasRtCommand && rPlay.rtCommand.type == ControlCommandType::SetTransportPlay &&
                        rPlay.rtCommand.boolValue &&
                        rMulti.hasRtCommand && rMulti.rtCommand.type == ControlCommandType::SetMultiLayerMode &&
                        rMulti.rtCommand.boolValue,
                    failures);
    }

    // 6. Select Hold+Tap chord layering & Strips 6-7 monitoring+arm
    {
        profile.reset();
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
        const std::array<uint8_t, 3> sel0Down = {0x90, 0x18, 0x7F};
        const std::array<uint8_t, 3> sel2Down = {0x90, 0x1A, 0x7F};
        const std::array<uint8_t, 3> sel0Up = {0x90, 0x18, 0x00};
        const std::array<uint8_t, 3> sel2Up = {0x80, 0x1A, 0x00};
        const std::array<uint8_t, 3> sel6Down = {0x90, 0x1E, 0x7F};

        profile.decodeMidiMessage(sel0Down.data(), 3, true, state);
        const auto rChord = profile.decodeMidiMessage(sel2Down.data(), 3, true, state);
        std::vector<ControlCommand> chordCmds;
        rChord.forEachRtCommand([&](const ControlCommand& c) { chordCmds.push_back(c); });

        profile.decodeMidiMessage(sel0Up.data(), 3, true, state);
        profile.decodeMidiMessage(sel2Up.data(), 3, true, state);

        const auto rStrip6 = profile.decodeMidiMessage(sel6Down.data(), 3, true, state);
        std::vector<ControlCommand> strip6Cmds;
        rStrip6.forEachRtCommand([&](const ControlCommand& c) { strip6Cmds.push_back(c); });

        reportCheck("KeyLab88Mk2 Hold+Tap chord layering & strip 6-7 Select",
                    chordCmds.size() == 3 &&
                        chordCmds[0].type == ControlCommandType::SetMultiLayerMode &&
                        chordCmds[0].boolValue &&
                        chordCmds[1].type == ControlCommandType::SetStripArmed &&
                        chordCmds[1].targetIndex == 2 &&
                        chordCmds[2].type == ControlCommandType::SelectActiveStrip &&
                        chordCmds[2].targetIndex == 2 &&
                        strip6Cmds.size() == 3 &&
                        strip6Cmds[0].type == ControlCommandType::SetStripMonitoring &&
                        strip6Cmds[1].type == ControlCommandType::SetStripArmed &&
                        strip6Cmds[2].type == ControlCommandType::SelectActiveStrip,
                    failures);
    }

    // 7. Double-tap Stop 450 ms panic + Transport buttons
    {
        profile.reset();
        const std::array<uint8_t, 3> stopMsg = {0x90, 0x5D, 0x7F};
        const auto s1 = profile.decodeMidiMessage(
            stopMsg.data(), 3, true, ControllerDecodeState::fromTelemetry(telemetry, 1000));
        const auto s2 = profile.decodeMidiMessage(
            stopMsg.data(), 3, true, ControllerDecodeState::fromTelemetry(telemetry, 1250));
        const auto s3 = profile.decodeMidiMessage(
            stopMsg.data(), 3, true, ControllerDecodeState::fromTelemetry(telemetry, 2000));

        const std::array<uint8_t, 3> playMsg = {0x90, 0x5E, 0x7F};
        const std::array<uint8_t, 3> recMsg = {0x90, 0x5F, 0x7F};
        const std::array<uint8_t, 3> loopMsg = {0x90, 0x56, 0x7F};
        const std::array<uint8_t, 3> metroMsg = {0x90, 0x59, 0x7F};
        const auto st = ControllerDecodeState::fromTelemetry(telemetry, 3000);
        const auto rPlay = profile.decodeMidiMessage(playMsg.data(), 3, true, st);
        const auto rRec = profile.decodeMidiMessage(recMsg.data(), 3, true, st);
        const auto rLoop = profile.decodeMidiMessage(loopMsg.data(), 3, true, st);
        const auto rMetro = profile.decodeMidiMessage(metroMsg.data(), 3, true, st);

        reportCheck("KeyLab88Mk2 double-tap Stop 450 ms panic & transport",
                    s1.rtCommand.type == ControlCommandType::SetTransportStop &&
                        s1.hostAction == HostActionType::None &&
                        s2.rtCommand.type == ControlCommandType::TriggerPanic &&
                        s2.hostAction == HostActionType::Panic &&
                        s3.rtCommand.type == ControlCommandType::SetTransportStop &&
                        rPlay.rtCommand.type == ControlCommandType::SetTransportPlay &&
                        rRec.rtCommand.type == ControlCommandType::SetTransportRecord &&
                        rLoop.rtCommand.type == ControlCommandType::SetLoopEnabled &&
                        rMetro.rtCommand.type == ControlCommandType::SetMetronomeEnabled,
                    failures);
    }

    // 8. Captured R2 hardware bank/rig controls (0x62, 0x63, 0x3C CW/CCW, jog click 0x54/0x64/0x65)
    {
        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 4000);
        const std::array<uint8_t, 3> arrowLeft = {0x90, 0x62, 0x7F};
        const std::array<uint8_t, 3> arrowLeftOff = {0x90, 0x62, 0x00};
        const std::array<uint8_t, 3> arrowRight = {0x90, 0x63, 0x7F};
        const std::array<uint8_t, 3> jogCw1 = {0xB0, 0x3C, 0x01};
        const std::array<uint8_t, 3> jogCw5 = {0xB0, 0x3C, 0x05};
        const std::array<uint8_t, 3> jogCcw1 = {0xB0, 0x3C, 0x41};
        const std::array<uint8_t, 3> jogCcw4 = {0xB0, 0x3C, 0x44};
        const std::array<uint8_t, 3> jogZero = {0xB0, 0x3C, 0x00};
        const std::array<uint8_t, 3> click54 = {0x90, 0x54, 0x7F};
        const std::array<uint8_t, 3> click64 = {0x90, 0x64, 0x7F};
        const std::array<uint8_t, 3> click65 = {0x90, 0x65, 0x7F};

        const auto rLeft = profile.decodeMidiMessage(arrowLeft.data(), 3, true, state);
        const auto rLeftOff = profile.decodeMidiMessage(arrowLeftOff.data(), 3, true, state);
        const auto rRight = profile.decodeMidiMessage(arrowRight.data(), 3, true, state);
        const auto rCw1 = profile.decodeMidiMessage(jogCw1.data(), 3, true, state);
        const auto rCw5 = profile.decodeMidiMessage(jogCw5.data(), 3, true, state);
        const auto rCcw1 = profile.decodeMidiMessage(jogCcw1.data(), 3, true, state);
        const auto rCcw4 = profile.decodeMidiMessage(jogCcw4.data(), 3, true, state);
        const auto rZero = profile.decodeMidiMessage(jogZero.data(), 3, true, state);
        const auto rClick54 = profile.decodeMidiMessage(click54.data(), 3, true, state);
        const auto rClick64 = profile.decodeMidiMessage(click64.data(), 3, true, state);
        const auto rClick65 = profile.decodeMidiMessage(click65.data(), 3, true, state);

        reportCheck("KeyLab88Mk2 captured rig nav (0x62/0x63/0x3C/jog click)",
                    rLeft.hostAction == HostActionType::RigPrev &&
                        rLeftOff.hostAction == HostActionType::None &&
                        rRight.hostAction == HostActionType::RigNext &&
                        rCw1.hostAction == HostActionType::RigSelectDelta && rCw1.hostDelta == 1 &&
                        rCw5.hostAction == HostActionType::RigSelectDelta && rCw5.hostDelta == 5 &&
                        rCcw1.hostAction == HostActionType::RigSelectDelta && rCcw1.hostDelta == -1 &&
                        rCcw4.hostAction == HostActionType::RigSelectDelta && rCcw4.hostDelta == -4 &&
                        rZero.hostAction == HostActionType::None &&
                        rClick54.hostAction == HostActionType::RigConfirm &&
                        rClick64.hostAction == HostActionType::RigConfirm &&
                        rClick65.hostAction == HostActionType::RigConfirm,
                    failures);
    }

    // 9. Outbound LCD + paced 2-msg/tick RGB LED SysEx feedback + hardware quirks
    {
        profile.reset();
        ControllerFeedbackState fb{};
        fb.elapsedSinceStartMs = 100;
        fb.timerTickCount = 0;
        fb.activeStripIndex = 0;
        fb.activeStripName = "Grand Piano";
        fb.stripArmed[0] = true;

        const auto bootMsgs = profile.buildFeedbackMessages(fb);
        bool sawBootLcd = false;
        int rgbLedCountBoot = 0;
        bool sawMcuSelectNoteOn = false;
        for (const auto& m : bootMsgs) {
            if (m.bytes.size() > 9 && m.bytes[6] == 0x04 && m.bytes[8] == 0x60) {
                sawBootLcd = (m.target == OutboundFeedbackMessage::TargetPort::Both);
            }
            if (m.bytes.size() == 14 && m.bytes[6] == 0x02 && m.bytes[8] == 0x16) {
                ++rgbLedCountBoot;
            }
            if (m.bytes.size() == 3 && (m.bytes[0] & 0xF0) == 0x90 &&
                m.bytes[1] >= 0x18 && m.bytes[1] <= 0x1F) {
                sawMcuSelectNoteOn = true;
            }
        }

        fb.elapsedSinceStartMs = 2000;
        fb.timerTickCount = 1;
        const auto postBootMsgs = profile.buildFeedbackMessages(fb);
        bool sawLiveLcd = false;
        int rgbLedCountPost = 0;
        for (const auto& m : postBootMsgs) {
            if (m.bytes.size() > 9 && m.bytes[6] == 0x04 && m.bytes[8] == 0x60) {
                sawLiveLcd = true;
            }
            if (m.bytes.size() == 14 && m.bytes[6] == 0x02 && m.bytes[8] == 0x16) {
                ++rgbLedCountPost;
            }
            if (m.bytes.size() == 3 && (m.bytes[0] & 0xF0) == 0x90 &&
                m.bytes[1] >= 0x18 && m.bytes[1] <= 0x1F) {
                sawMcuSelectNoteOn = true;
            }
        }

        reportCheck("KeyLab88Mk2 LCD SysEx, 2-msg/tick LED pacing & zero MCU 0x18..0x1F LEDs",
                    sawBootLcd &&
                        profile.getLastLcdLine1().find("1:Grand Pi") != std::string::npos &&
                        profile.getLastLcdLine1().size() <= kLcdLineWidth &&
                        sawLiveLcd && rgbLedCountBoot <= 2 && rgbLedCountPost <= 2 &&
                        !sawMcuSelectNoteOn,
                    failures);
    }
}

void runKeyLabMiniLabProfileTests(int& failures) {
    KeyLabMiniLabProfile profile;
    EngineTelemetry telemetry;

    reportCheck("KeyLabMiniLab identity & port matching",
                profile.id() == "keylab_minilab" &&
                    !profile.hasLcdDisplay() &&
                    profile.matchesMidiPort("MiniLab mkII") &&
                    profile.matchesMidiPort("MiniLab3 MIDI") &&
                    profile.matchesMidiPort("Arturia MiniLab") &&
                    profile.matchesMidiPort("KeyLab Mini") &&
                    profile.matchesDawPort("MiniLab3 MCU") &&
                    !profile.matchesMidiPort("MiniLab3 MCU") &&
                    !profile.matchesMidiPort("KeyLab mkII 88 MIDI") &&
                    !profile.matchesDawPort("KeyLab mkII 88 DAW"),
                failures);

    // Pads Ch 10 36..43 (Bank A -> 0..7) and 44..51 (Bank B -> 8..15)
    bool padsOk = true;
    const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000);
    for (int note = 36; note <= 51; ++note) {
        const std::array<uint8_t, 3> msg = {0x99, static_cast<uint8_t>(note), 0x7F};
        const auto res = profile.decodeMidiMessage(msg.data(), 3, false, state);
        if (!res.hasRtCommand ||
            res.rtCommand.type != ControlCommandType::TriggerLooperPad ||
            res.rtCommand.targetIndex != (note - 36)) {
            padsOk = false;
            break;
        }
    }
    reportCheck("KeyLabMiniLab pads Ch 10 36..51 -> 0..15", padsOk, failures);

    // Absolute + Relative encoders
    {
        const std::array<uint8_t, 3> absEnc = {0xB0, 20, 127};
        const std::array<uint8_t, 3> defEnc = {0xB0, 74, 64};
        const std::array<uint8_t, 3> masterEnc = {0xB0, 28, 127};
        const std::array<uint8_t, 3> relUp = {0xB0, 102, 0x04};
        const std::array<uint8_t, 3> relDown = {0xB0, 102, 0x42};

        const auto rAbs = profile.decodeMidiMessage(absEnc.data(), 3, false, state);
        const auto rDef = profile.decodeMidiMessage(defEnc.data(), 3, false, state);
        const auto rMaster = profile.decodeMidiMessage(masterEnc.data(), 3, false, state);
        const auto rUp = profile.decodeMidiMessage(relUp.data(), 3, false, state);
        const auto rDown = profile.decodeMidiMessage(relDown.data(), 3, false, state);

        reportCheck("KeyLabMiniLab absolute & relative encoders",
                    rAbs.rtCommand.type == ControlCommandType::SetStripGain &&
                        rAbs.rtCommand.targetIndex == 0 && approxEqual(rAbs.rtCommand.floatValue, 1.0f) &&
                        rDef.rtCommand.type == ControlCommandType::SetStripGain &&
                        rMaster.rtCommand.type == ControlCommandType::SetMasterGain &&
                        rUp.rtCommand.type == ControlCommandType::SetStripGain &&
                        rUp.rtCommand.floatValue > rDef.rtCommand.floatValue &&
                        rDown.rtCommand.floatValue < rUp.rtCommand.floatValue,
                    failures);
    }

    // Playable keys, sustain, mod, pitch bend + bank/program nav
    {
        const std::array<uint8_t, 3> keyMsg = {0x90, 0x3C, 0x64};
        const std::array<uint8_t, 3> modMsg = {0xB0, 0x01, 0x40};
        const std::array<uint8_t, 3> susMsg = {0xB0, 0x40, 0x7F};
        const std::array<uint8_t, 3> pbMsg = {0xE0, 0x00, 0x40};
        const std::array<uint8_t, 2> pgm2 = {0xC0, 2};
        const std::array<uint8_t, 2> pgm3 = {0xC0, 3};
        const std::array<uint8_t, 2> pgm1 = {0xC0, 1};
        const std::array<uint8_t, 3> ccPrev = {0xB0, 116, 0x7F};
        const std::array<uint8_t, 3> ccNext = {0xB0, 117, 0x7F};
        const std::array<uint8_t, 3> ccConf = {0xB0, 113, 0x7F};
        const std::array<uint8_t, 3> ccJog = {0xB0, 0x3C, 0x41};

        const auto rKey = profile.decodeMidiMessage(keyMsg.data(), 3, false, state);
        const auto rMod = profile.decodeMidiMessage(modMsg.data(), 3, false, state);
        const auto rSus = profile.decodeMidiMessage(susMsg.data(), 3, false, state);
        const auto rPb = profile.decodeMidiMessage(pbMsg.data(), 3, false, state);
        const auto rP2 = profile.decodeMidiMessage(pgm2.data(), 2, false, state);
        const auto rP3 = profile.decodeMidiMessage(pgm3.data(), 2, false, state);
        const auto rP1 = profile.decodeMidiMessage(pgm1.data(), 2, false, state);
        const auto rPrev = profile.decodeMidiMessage(ccPrev.data(), 3, false, state);
        const auto rNext = profile.decodeMidiMessage(ccNext.data(), 3, false, state);
        const auto rConf = profile.decodeMidiMessage(ccConf.data(), 3, false, state);
        const auto rJog = profile.decodeMidiMessage(ccJog.data(), 3, false, state);

        const auto fb = profile.buildFeedbackMessages(ControllerFeedbackState{});

        reportCheck("KeyLabMiniLab playable MIDI, bank/program nav & zero LCD SysEx",
                    rKey.hasRtMidi && rMod.hasRtMidi && rSus.hasRtMidi && rPb.hasRtMidi &&
                        rP2.hostAction == HostActionType::None &&
                        rP3.hostAction == HostActionType::RigNext &&
                        rP1.hostAction == HostActionType::RigPrev &&
                        rPrev.hostAction == HostActionType::RigPrev &&
                        rNext.hostAction == HostActionType::RigNext &&
                        rConf.hostAction == HostActionType::RigConfirm &&
                        rJog.hostAction == HostActionType::RigSelectDelta && rJog.hostDelta == -1 &&
                        fb.empty(),
                    failures);
    }
}

void runGenericMidiAndLearnTests(int& failures) {
    MidiLearnMap learnMap;
    GenericMidiProfile profile(&learnMap);
    EngineTelemetry telemetry;

    reportCheck("GenericMidiProfile identity & unmapped pass-through",
                profile.id() == "generic" &&
                    !profile.hasLcdDisplay() &&
                    profile.matchesMidiPort("USB MIDI Keyboard") &&
                    !profile.matchesDawPort("USB MIDI Keyboard"),
                failures);

    // 1. Learn capture workflow (ignore NoteOff & SysEx; capture CC, NoteOn, PitchBend; cancelLearn)
    {
        learnMap.startLearn("strip_gain", 2, "continuous", "Knob 3");
        const std::array<uint8_t, 3> noteOff = {0x80, 0x3C, 0x00};
        const std::array<uint8_t, 3> sysex = {0xF0, 0x7E, 0xF7};
        const std::array<uint8_t, 3> cc74 = {0xB0, 0x4A, 0x64};

        const bool ignoredOff = learnMap.tryCapture(noteOff.data(), 3).has_value();
        const bool ignoredSysex = learnMap.tryCapture(sysex.data(), 3).has_value();
        const bool stillLearning = learnMap.isLearning();
        const auto capCc = learnMap.tryCapture(cc74.data(), 3);

        learnMap.startLearn("looper_pad_trigger", 4, "momentary");
        const std::array<uint8_t, 3> padNote = {0x99, 0x24, 0x7F};
        const auto capNote = learnMap.tryCapture(padNote.data(), 3);

        learnMap.startLearn("master_gain", 0, "continuous");
        const std::array<uint8_t, 3> pb = {0xE1, 0x00, 0x40};
        const auto capPb = learnMap.tryCapture(pb.data(), 3);

        learnMap.startLearn("panic", 0, "momentary");
        learnMap.cancelLearn();

        reportCheck("MidiLearnMap capture CC, Note, PitchBend & cancelLearn",
                    !ignoredOff && !ignoredSysex && stillLearning &&
                        !learnMap.isLearning() &&
                        capCc.has_value() && capCc->channel == 1 && capCc->msgType == "cc" &&
                        capCc->data1 == 74 && capCc->action == "strip_gain" && capCc->targetIndex == 2 &&
                        capNote.has_value() && capNote->channel == 10 && capNote->msgType == "note" &&
                        capNote->data1 == 36 && capNote->targetIndex == 4 &&
                        capPb.has_value() && capPb->channel == 2 && capPb->msgType == "pitchbend" &&
                        learnMap.getMappings().size() == 3,
                    failures);
    }

    // 2. Conflict replacement (same hardware input AND same target action)
    {
        learnMap.startLearn("strip_mute", 0, "momentary");
        const std::array<uint8_t, 3> cc74 = {0xB0, 74, 0x7F};
        learnMap.tryCapture(cc74.data(), 3);

        learnMap.startLearn("strip_mute", 0, "momentary");
        const std::array<uint8_t, 3> cc75 = {0xB0, 75, 0x7F};
        learnMap.tryCapture(cc75.data(), 3);

        const auto mappings = learnMap.getMappings();
        bool hasOldCc74 = false;
        int muteCount = 0;
        for (const auto& m : mappings) {
            if (m.channel == 1 && m.msgType == "cc" && m.data1 == 74) {
                hasOldCc74 = true;
            }
            if (m.action == "strip_mute" && m.targetIndex == 0) {
                ++muteCount;
            }
        }
        reportCheck("MidiLearnMap conflict replacement (MIDI input & target action)",
                    !hasOldCc74 && muteCount == 1,
                    failures);
    }

    // 3. Dispatch modes (continuous, momentary, toggle, host actions) + GenericMidiProfile interception
    {
        learnMap.clearAll();
        learnMap.addOrReplaceMapping({"m1", "strip_gain", 1, 1, "cc", 75, "continuous", "CC 75"});
        learnMap.addOrReplaceMapping({"m2", "strip_mute", 0, 1, "note", 60, "momentary", "Note C4"});
        learnMap.addOrReplaceMapping({"m3", "transport_play", 0, 1, "cc", 65, "toggle", "CC 65"});
        learnMap.addOrReplaceMapping({"m4", "rig_next", 0, 1, "note", 62, "momentary", "Note D4"});
        learnMap.addOrReplaceMapping({"m5", "master_gain", 0, 2, "pitchbend", 0, "continuous", "PB Ch2"});

        const std::array<uint8_t, 3> ccGain = {0xB0, 75, 127};
        const std::array<uint8_t, 3> noteMuteOn = {0x90, 60, 100};
        const std::array<uint8_t, 3> noteMuteOff = {0x80, 60, 0};
        const std::array<uint8_t, 3> ccPlayOn = {0xB0, 65, 127};
        const std::array<uint8_t, 3> ccPlayLow = {0xB0, 65, 10};
        const std::array<uint8_t, 3> rigNextOn = {0x90, 62, 127};
        const std::array<uint8_t, 3> rigNextOff = {0x90, 62, 0};
        const std::array<uint8_t, 3> pbCenter = {0xE1, 0x00, 0x40};
        const std::array<uint8_t, 3> unmappedNote = {0x90, 64, 90};

        const auto state = ControllerDecodeState::fromTelemetry(telemetry, 1000, &learnMap);
        const auto rGain = profile.decodeMidiMessage(ccGain.data(), 3, false, state);
        const auto rMuteOn = learnMap.dispatchRt(noteMuteOn.data(), 3, telemetry);
        const auto rMuteOff = learnMap.dispatchRt(noteMuteOff.data(), 3, telemetry);
        const auto rPlayOn = learnMap.dispatchRt(ccPlayOn.data(), 3, telemetry);
        const auto rPlayLow = learnMap.dispatchRt(ccPlayLow.data(), 3, telemetry);
        const auto rRigOn = learnMap.dispatchRt(rigNextOn.data(), 3, telemetry);
        const auto rRigOff = learnMap.dispatchRt(rigNextOff.data(), 3, telemetry);
        const auto rPb = learnMap.dispatchRt(pbCenter.data(), 3, telemetry);
        const auto rUnmapped = profile.decodeMidiMessage(unmappedNote.data(), 3, false, state);

        reportCheck("MidiLearnMap dispatch modes & GenericMidiProfile interception",
                    rGain.handled && rGain.hasRtCommand &&
                        rGain.rtCommand.type == ControlCommandType::SetStripGain &&
                        rGain.rtCommand.targetIndex == 1 && approxEqual(rGain.rtCommand.floatValue, 1.0f) &&
                        rMuteOn.rtCommand.type == ControlCommandType::SetStripMute && rMuteOn.rtCommand.boolValue &&
                        rMuteOff.rtCommand.type == ControlCommandType::SetStripMute && !rMuteOff.rtCommand.boolValue &&
                        rPlayOn.hasRtCommand && rPlayOn.rtCommand.boolValue &&
                        rPlayLow.handled && !rPlayLow.hasRtCommand &&
                        rRigOn.hostAction == HostActionType::RigNext &&
                        rRigOff.handled && rRigOff.hostAction == HostActionType::None &&
                        rPb.rtCommand.type == ControlCommandType::SetMasterGain &&
                        approxEqual(rPb.rtCommand.floatValue, 0.5f) &&
                        rUnmapped.hasRtMidi && !rUnmapped.hasRtCommand && rUnmapped.rtMidi.data1 == 64,
                    failures);
    }

    // 4. Remove, ClearAll, JSON round-trip
    {
        const juce::String json = learnMap.toJsonString();
        MidiLearnMap restored;
        const bool loaded = restored.fromJsonString(json);
        const size_t loadedCount = restored.getMappings().size();
        const std::array<uint8_t, 3> ccGain = {0xB0, 75, 64};
        const auto rRestored = restored.dispatchRt(ccGain.data(), 3, telemetry);

        const bool removed = restored.removeMapping("m1");
        const auto rAfterRemove = restored.dispatchRt(ccGain.data(), 3, telemetry);
        restored.clearAll();

        reportCheck("MidiLearnMap JSON round-trip, removeMapping & clearAll",
                    loaded && loadedCount == 5 &&
                        rRestored.handled && rRestored.rtCommand.type == ControlCommandType::SetStripGain &&
                        removed && !rAfterRemove.handled && restored.getMappings().empty(),
                    failures);
    }
}

void runMidiControllerManagerAndBridgeTests(int& failures) {
    EngineTelemetry telemetry;

    // 1. Profile auto-selection & explicit override
    {
        MidiControllerManager manager(telemetry, [](int i) { return "Strip " + std::to_string(i + 1); });
        const std::string p1 = manager.resolveProfileIdForPorts({"KeyLab mkII 88 MIDI", "KeyLab mkII 88 DAW"});
        const std::string p2 = manager.resolveProfileIdForPorts({"MiniLab3 MIDI", "MiniLab3 MCU"});
        const std::string p3 = manager.resolveProfileIdForPorts({"Roland FP-30"});

        manager.setProfilePreference("keylab_minilab");
        const std::string pOverride = manager.resolveProfileIdForPorts({"KeyLab mkII 88 MIDI"});
        const auto inv = manager.getDeviceInventory();

        reportCheck("MidiControllerManager profile resolution & DeviceInventory",
                    p1 == "keylab_88_mk2" &&
                        p2 == "keylab_minilab" &&
                        p3 == "generic" &&
                        pOverride == "keylab_minilab" &&
                        inv.availableProfiles.size() == 3 &&
                        inv.activeProfileId == "keylab_minilab",
                    failures);
    }

    // 2. Per-port SPSC isolation, message-thread triggerPanic isolation, and HostAction callback
    {
        MidiControllerManager manager(telemetry, [](int i) { return "Strip " + std::to_string(i + 1); });
        manager.setProfilePreference("keylab_88_mk2");
        manager.configureTestSlot(0, false, "KeyLab mkII 88 MIDI");
        manager.configureTestSlot(1, true, "KeyLab mkII 88 DAW");

        std::vector<HostActionItem> callbackActions;
        manager.setHostActionCallback([&](HostActionType action, int delta) {
            callbackActions.push_back({action, delta});
        });

        // Interleave slot 0 playable notes + pad and slot 1 DAW fader + rig nav
        manager.processTestMidiMessage(0, juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(100)), 1000);
        manager.processTestMidiMessage(1, juce::MidiMessage::pitchWheel(1, 16383), 1001);
        manager.processTestMidiMessage(0, juce::MidiMessage::noteOn(10, 48, static_cast<uint8_t>(127)), 1002);
        manager.processTestMidiMessage(1, juce::MidiMessage::noteOn(1, 0x62, static_cast<uint8_t>(127)), 1003);
        manager.processTestMidiMessage(1, juce::MidiMessage::controllerEvent(1, 0x3C, 0x01), 1004);

        // Message-thread triggerPanic goes to dedicated messageControlFifo_ without corrupting slot 0/1 FIFOs
        manager.triggerPanic();

        std::array<RtMidiEvent, 16> rtMidi{};
        const int midiCount = manager.drainMidiEventsRt(rtMidi.data(), 16);

        std::array<ControlCommand, 16> rtCmds{};
        const int cmdCount = manager.drainControlCommandsRt(rtCmds.data(), 16);

        std::vector<HostActionItem> drainedActions;
        manager.drainPendingHostActionsForTest(drainedActions);

        const bool sawPanic = (cmdCount >= 1 && rtCmds[0].type == ControlCommandType::TriggerPanic);
        bool sawFader = false;
        bool sawPad = false;
        for (int i = 0; i < cmdCount; ++i) {
            if (rtCmds[static_cast<size_t>(i)].type == ControlCommandType::SetStripGain) {
                sawFader = true;
            }
            if (rtCmds[static_cast<size_t>(i)].type == ControlCommandType::TriggerLooperPad &&
                rtCmds[static_cast<size_t>(i)].targetIndex == 0) {
                sawPad = true;
            }
        }

        reportCheck("MidiControllerManager per-port SPSC, triggerPanic isolation & HostActions",
                    midiCount == 1 && rtMidi[0].data1 == 60 &&
                        sawPanic && sawFader && sawPad &&
                        callbackActions.size() == 2 &&
                        callbackActions[0].action == HostActionType::RigPrev &&
                        callbackActions[1].action == HostActionType::RigSelectDelta &&
                        callbackActions[1].delta == 1,
                    failures);
    }

    // 3. KeyLabBridge backward-compatibility smoke & SPSC-safe triggerPanic relay
    {
        LockFreeFifo<RtMidiEvent, 1024> midiFifo;
        LockFreeFifo<ControlCommand, 256> controlFifo;
        KeyLabBridge bridge(telemetry, midiFifo, controlFifo, [](int i) {
            return "Strip " + std::to_string(i + 1);
        });

        // Before start() (no relay running), triggerPanic() MUST NOT push directly to controlFifo
        bridge.triggerPanic();
        const bool directPushAvoided = (controlFifo.getNumReady() == 0);

        // Drain the queued panic from manager's isolated messageControlFifo_ before start()
        ControlCommand preCmd{};
        const bool inIsolatedFifo = bridge.manager().popControlCommand(preCmd) &&
                                    preCmd.type == ControlCommandType::TriggerPanic;

        bridge.start();
        bridge.triggerPanic();

        // Wait briefly for LegacyFifoRelayThread (single producer) to relay into controlFifo
        bool relayedPanic = false;
        for (int waitMs = 0; waitMs < 100; ++waitMs) {
            ControlCommand relayed{};
            if (controlFifo.pop(relayed) && relayed.type == ControlCommandType::TriggerPanic) {
                relayedPanic = true;
                break;
            }
            juce::Thread::sleep(2);
        }

        const std::string lcd1 = bridge.getLastLcdLine1();
        const std::string lcd2 = bridge.getLastLcdLine2();
        bridge.stop();

        reportCheck("KeyLabBridge backward-compatible lifecycle & isolated triggerPanic relay",
                    directPushAvoided && inIsolatedFifo && relayedPanic &&
                        !lcd1.empty() && !lcd2.empty(),
                    failures);
    }
}

void runMultiRigAndSettingsTests(int& failures) {
    const juce::File tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                   .getChildFile("sector_m2_test_" + juce::String(juce::Time::currentTimeMillis()));
    tempDir.createDirectory();

    // 1. AppSettings custom AU/VST3 folders + MIDI Learn JSON persistence
    {
        config::AppSettings s;
        const bool added1 = config::addCustomPluginFolder(s.customVst3Folders, "/Users/test/CustomVST3/");
        const bool addedDup = config::addCustomPluginFolder(s.customVst3Folders, "/Users/test/CustomVST3");
        const bool addedAu = config::addCustomPluginFolder(s.customAuFolders, "/Users/test/CustomAU");
        s.midiProfilePreference = "keylab_minilab";
        s.activeRigId = "song_one";
        MidiLearnBinding sampleBinding;
        sampleBinding.id = "b1";
        sampleBinding.action = "master_gain";
        sampleBinding.targetIndex = 0;
        sampleBinding.channel = 1;
        sampleBinding.msgType = "cc";
        sampleBinding.data1 = 74;
        sampleBinding.mode = "continuous";
        sampleBinding.label = "Ch 1 CC 74";
        s.midiLearnBindings.push_back(sampleBinding);

        const juce::File settingsFile = tempDir.getChildFile("settings.json");
        config::AppSettings loaded;
        const bool saved = config::saveAppSettingsToFile(s, settingsFile);
        const bool readBack = config::loadAppSettingsFromFile(settingsFile, loaded);
        const bool removed = config::removeCustomPluginFolder(loaded.customVst3Folders, "/Users/test/CustomVST3");

        reportCheck("AppSettings custom folders & MIDI Learn JSON round-trip",
                    added1 && !addedDup && addedAu && saved && readBack &&
                        loaded.customAuFolders.size() == 1 &&
                        loaded.midiProfilePreference == "keylab_minilab" &&
                        loaded.midiLearnBindings.size() == 1 &&
                        removed && loaded.customVst3Folders.empty(),
                    failures);
    }

    // 2. RigBankManager multi-rig save, load, bank stepping, and delete protection
    {
        config::RigBankManager mgr(tempDir);
        auto defRig = config::createDefaultRig();
        defRig.strips[0].insertPlugins[0] = "Rev PLATE-140";
        mgr.saveRig("default_rig", defRig);

        auto song2 = defRig;
        song2.bpm = 132.0;
        const std::string song2Id = mgr.createRig("Encore Song", song2);

        const auto rigs = mgr.listRigs();
        const std::string nextFromDef = mgr.getAdjacentRigId("default_rig", 1);
        const std::string prevFromDef = mgr.getAdjacentRigId("default_rig", -1);

        RigStateConfig loadedSong2;
        const bool loadedOk = mgr.loadRig(song2Id, loadedSong2);
        const bool delDefaultBlocked = !mgr.deleteRig("default_rig");
        const bool delSong2Ok = mgr.deleteRig(song2Id);

        reportCheck("RigBankManager multi-rig create, bank-step, instrument insert persistence & delete",
                    rigs.size() == 2 && nextFromDef == song2Id && prevFromDef == song2Id &&
                        loadedOk && approxEqual(static_cast<float>(loadedSong2.bpm), 132.0f) &&
                        loadedSong2.strips[0].insertPlugins[0] == "Rev PLATE-140" &&
                        delDefaultBlocked && delSong2Ok,
                    failures);
    }

    tempDir.deleteRecursively();
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI juceInit;

    int failures = 0;
    runKeyLab88Mk2ProfileTests(failures);
    runKeyLabMiniLabProfileTests(failures);
    runGenericMidiAndLearnTests(failures);
    runMidiControllerManagerAndBridgeTests(failures);
    runMultiRigAndSettingsTests(failures);

    std::cout << "Total failures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
