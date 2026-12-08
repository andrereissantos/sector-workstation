#include "RigConfig.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace sector::config {

namespace {

juce::String stripTypeToString(StripType type) {
    switch (type) {
        case StripType::Instrument: return "Instrument";
        case StripType::MicInput:   return "MicInput";
        case StripType::HiZInput:   return "HiZInput";
    }
    return "Instrument";
}

StripType stripTypeFromVar(const juce::var& value, StripType fallback) {
    if (value.isString()) {
        const auto lower = value.toString().trim().toLowerCase();
        if (lower == "instrument") return StripType::Instrument;
        if (lower == "micinput" || lower == "mic") return StripType::MicInput;
        if (lower == "hizinput" || lower == "hiz") return StripType::HiZInput;
    } else if (value.isInt() || value.isInt64() || value.isDouble()) {
        const auto raw = static_cast<int>(value);
        if (raw == 0) return StripType::Instrument;
        if (raw == 1) return StripType::MicInput;
        if (raw == 2) return StripType::HiZInput;
    }
    return fallback;
}

juce::String velocityCurveToString(VelocityCurve curve) {
    switch (curve) {
        case VelocityCurve::Linear: return "Linear";
        case VelocityCurve::Soft:   return "Soft";
        case VelocityCurve::Hard:   return "Hard";
        case VelocityCurve::Fixed:  return "Fixed";
    }
    return "Linear";
}

VelocityCurve velocityCurveFromVar(const juce::var& value, VelocityCurve fallback) {
    if (value.isString()) {
        const auto lower = value.toString().trim().toLowerCase();
        if (lower == "linear") return VelocityCurve::Linear;
        if (lower == "soft")   return VelocityCurve::Soft;
        if (lower == "hard")   return VelocityCurve::Hard;
        if (lower == "fixed")  return VelocityCurve::Fixed;
    } else if (value.isInt() || value.isInt64() || value.isDouble()) {
        const auto raw = static_cast<int>(value);
        if (raw == 0) return VelocityCurve::Linear;
        if (raw == 1) return VelocityCurve::Soft;
        if (raw == 2) return VelocityCurve::Hard;
        if (raw == 3) return VelocityCurve::Fixed;
    }
    return fallback;
}

std::string getStringOr(const juce::NamedValueSet& props, const juce::Identifier& key, const std::string& fallback) {
    if (const auto* value = props.getVarPointer(key); value != nullptr && value->isString())
        return value->toString().toStdString();
    return fallback;
}

bool getBoolOr(const juce::NamedValueSet& props, const juce::Identifier& key, bool fallback) {
    if (const auto* value = props.getVarPointer(key); value != nullptr && value->isBool())
        return static_cast<bool>(*value);
    return fallback;
}

int getIntOr(const juce::NamedValueSet& props, const juce::Identifier& key, int fallback) {
    if (const auto* value = props.getVarPointer(key);
        value != nullptr && (value->isInt() || value->isInt64() || value->isDouble())) {
        return static_cast<int>(*value);
    }
    return fallback;
}

double getDoubleOr(const juce::NamedValueSet& props, const juce::Identifier& key, double fallback) {
    if (const auto* value = props.getVarPointer(key);
        value != nullptr && (value->isDouble() || value->isInt() || value->isInt64())) {
        return static_cast<double>(*value);
    }
    return fallback;
}

float getFloatOr(const juce::NamedValueSet& props, const juce::Identifier& key, float fallback) {
    if (const auto* value = props.getVarPointer(key);
        value != nullptr && (value->isDouble() || value->isInt() || value->isInt64())) {
        return static_cast<float>(static_cast<double>(*value));
    }
    return fallback;
}

template <std::size_t N>
juce::Array<juce::var> stringArrayToVarArray(const std::array<std::string, N>& values) {
    juce::Array<juce::var> result;
    result.ensureStorageAllocated(static_cast<int>(N));
    for (const auto& item : values)
        result.add(juce::String(item));
    return result;
}

template <std::size_t N>
void readStringArray(const juce::NamedValueSet& props, const juce::Identifier& key, std::array<std::string, N>& outValues) {
    const auto* value = props.getVarPointer(key);
    if (value == nullptr || !value->isArray())
        return;

    const auto* arr = value->getArray();
    if (arr == nullptr)
        return;

    const int count = std::min(arr->size(), static_cast<int>(N));
    for (int i = 0; i < count; ++i) {
        const auto& element = arr->getReference(i);
        if (element.isString())
            outValues[static_cast<std::size_t>(i)] = element.toString().toStdString();
    }
}

juce::var serializeKeyZone(const KeyZoneConfig& keyZone) {
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("minNote", keyZone.minNote);
    obj->setProperty("maxNote", keyZone.maxNote);
    obj->setProperty("octaveTranspose", keyZone.octaveTranspose);
    obj->setProperty("velocityCurve", velocityCurveToString(keyZone.velocityCurve));
    obj->setProperty("fixedVelocity", static_cast<int>(keyZone.fixedVelocity));
    return juce::var(obj.get());
}

void deserializeKeyZone(const juce::var& value, KeyZoneConfig& outKeyZone) {
    if (!value.isObject())
        return;

    const auto* obj = value.getDynamicObject();
    if (obj == nullptr)
        return;

    const auto& props = obj->getProperties();
    outKeyZone.minNote = std::clamp(getIntOr(props, "minNote", outKeyZone.minNote), 0, 127);
    outKeyZone.maxNote = std::clamp(getIntOr(props, "maxNote", outKeyZone.maxNote), 0, 127);
    outKeyZone.octaveTranspose = std::clamp(getIntOr(props, "octaveTranspose", outKeyZone.octaveTranspose), -4, 4);
    if (const auto* curveVar = props.getVarPointer("velocityCurve"); curveVar != nullptr)
        outKeyZone.velocityCurve = velocityCurveFromVar(*curveVar, outKeyZone.velocityCurve);
    outKeyZone.fixedVelocity = static_cast<uint8_t>(
        std::clamp(getIntOr(props, "fixedVelocity", static_cast<int>(outKeyZone.fixedVelocity)), 0, 127));
}

juce::var serializeStrip(const StripConfig& strip) {
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("index", strip.index);
    obj->setProperty("name", juce::String(strip.name));
    obj->setProperty("icon", juce::String(strip.icon));
    obj->setProperty("colorHex", juce::String(strip.colorHex));
    obj->setProperty("type", stripTypeToString(strip.type));
    obj->setProperty("instrumentPlugin", juce::String(strip.instrumentPlugin));
    obj->setProperty("instrumentStateBase64", juce::String(strip.instrumentStateBase64));
    obj->setProperty("insertPlugins", stringArrayToVarArray(strip.insertPlugins));
    obj->setProperty("insertStatesBase64", stringArrayToVarArray(strip.insertStatesBase64));
    obj->setProperty("gain", static_cast<double>(strip.gain));
    obj->setProperty("pan", static_cast<double>(strip.pan));
    obj->setProperty("muted", strip.muted);
    obj->setProperty("soloed", strip.soloed);
    obj->setProperty("armed", strip.armed);
    obj->setProperty("inputMonitoring", strip.inputMonitoring);
    obj->setProperty("keyZone", serializeKeyZone(strip.keyZone));
    return juce::var(obj.get());
}

void deserializeStrip(const juce::NamedValueSet& props, int targetIndex, StripConfig& outStrip) {
    outStrip.index = targetIndex;
    outStrip.name = getStringOr(props, "name", outStrip.name);
    outStrip.icon = getStringOr(props, "icon", outStrip.icon);
    outStrip.colorHex = getStringOr(props, "colorHex", outStrip.colorHex);
    if (const auto* typeVar = props.getVarPointer("type"); typeVar != nullptr)
        outStrip.type = stripTypeFromVar(*typeVar, outStrip.type);
    outStrip.instrumentPlugin = getStringOr(props, "instrumentPlugin", outStrip.instrumentPlugin);
    outStrip.instrumentStateBase64 = getStringOr(props, "instrumentStateBase64", outStrip.instrumentStateBase64);
    readStringArray(props, "insertPlugins", outStrip.insertPlugins);
    readStringArray(props, "insertStatesBase64", outStrip.insertStatesBase64);
    outStrip.gain = std::clamp(getFloatOr(props, "gain", outStrip.gain), 0.0f, 1.0f);
    outStrip.pan = std::clamp(getFloatOr(props, "pan", outStrip.pan), -1.0f, 1.0f);
    outStrip.muted = getBoolOr(props, "muted", outStrip.muted);
    outStrip.soloed = getBoolOr(props, "soloed", outStrip.soloed);
    outStrip.armed = getBoolOr(props, "armed", outStrip.armed);
    outStrip.inputMonitoring = getBoolOr(props, "inputMonitoring", outStrip.inputMonitoring);
    if (const auto* keyZoneVar = props.getVarPointer("keyZone"); keyZoneVar != nullptr)
        deserializeKeyZone(*keyZoneVar, outStrip.keyZone);
}

StripConfig makeInstrumentStrip(int index,
                                const char* name,
                                const char* icon,
                                const char* plugin,
                                float gain,
                                bool armed,
                                int minNote,
                                int maxNote) {
    StripConfig strip;
    strip.index = index;
    strip.name = name;
    strip.icon = icon;
    strip.colorHex = kStripHexColors[static_cast<std::size_t>(index)];
    strip.type = StripType::Instrument;
    strip.instrumentPlugin = plugin;
    strip.gain = gain;
    strip.pan = 0.0f;
    strip.muted = false;
    strip.soloed = false;
    strip.armed = armed;
    strip.inputMonitoring = false;
    strip.keyZone.minNote = minNote;
    strip.keyZone.maxNote = maxNote;
    return strip;
}

StripConfig makeAudioInputStrip(int index,
                                StripType type,
                                const char* name,
                                const char* icon,
                                const char* insert0,
                                const char* insert1,
                                float gain) {
    StripConfig strip;
    strip.index = index;
    strip.name = name;
    strip.icon = icon;
    strip.colorHex = kStripHexColors[static_cast<std::size_t>(index)];
    strip.type = type;
    strip.insertPlugins = {insert0, insert1};
    strip.gain = gain;
    strip.pan = 0.0f;
    strip.muted = false;
    strip.soloed = false;
    strip.armed = false;
    strip.inputMonitoring = false;
    return strip;
}

void resetSceneStripStates(RigStateConfig& rig) {
    for (auto& strip : rig.strips) {
        strip.armed = false;
        strip.muted = false;
        strip.soloed = false;
        if (strip.type != StripType::Instrument)
            strip.inputMonitoring = false;
    }
}

} // namespace

RigStateConfig createDefaultRig() {
    RigStateConfig rig;
    rig.rigName = "Grand Piano";
    rig.bpm = 120.0;
    rig.beatsPerBar = 4;
    rig.metronomeEnabled = false;
    rig.multiLayerMode = false;
    rig.loopEnabled = true;
    rig.masterGain = 0.85f;
    rig.defaultLoopBars = 4;

    rig.strips[0] = makeInstrumentStrip(0, "Grand Piano", "piano", "Piano V3", 0.85f, true, 21, 108);
    rig.strips[1] = makeInstrumentStrip(1, "Electric Piano", "keys", "Stage-73 V2", 0.80f, false, 21, 108);
    rig.strips[2] = makeInstrumentStrip(2, "Lush Strings", "strings", "Augmented STRINGS", 0.78f, false, 48, 108);
    rig.strips[3] = makeInstrumentStrip(3, "B-3 Organ", "organ", "B-3 V2", 0.78f, false, 60, 108);
    rig.strips[4] = makeInstrumentStrip(4, "Funk Bass", "synth", "Mini V4", 0.82f, false, 21, 59);
    rig.strips[5] = makeInstrumentStrip(5, "Pigments Synth", "spark", "Pigments", 0.78f, false, 21, 108);
    rig.strips[6] = makeAudioInputStrip(6, StripType::MicInput, "Vocal Mic", "mic", "Pre 1973", "Rev PLATE-140", 0.82f);
    rig.strips[7] = makeAudioInputStrip(7, StripType::HiZInput, "Guitar / Bass", "guitar", "AmpliTube 5", "Comp FET-76", 0.82f);

    return rig;
}

RigStateConfig applyQuickScene(const std::string& sceneId, const RigStateConfig& baseRig) {
    RigStateConfig rig = baseRig;

    if (sceneId == "grand_piano") {
        resetSceneStripStates(rig);
        rig.rigName = "Grand Piano";
        rig.multiLayerMode = false;
        rig.bpm = 120.0;
        rig.strips[0].armed = true;
        rig.strips[0].keyZone.minNote = 21;
        rig.strips[0].keyZone.maxNote = 108;
        rig.strips[6].inputMonitoring = false;
        rig.strips[7].inputMonitoring = false;
    } else if (sceneId == "piano_strings") {
        resetSceneStripStates(rig);
        rig.rigName = "Piano + Strings";
        rig.multiLayerMode = true;
        rig.bpm = 96.0;
        rig.strips[0].armed = true;
        rig.strips[0].keyZone.minNote = 21;
        rig.strips[0].keyZone.maxNote = 108;
        rig.strips[2].armed = true;
        rig.strips[2].keyZone.minNote = 48;
        rig.strips[2].keyZone.maxNote = 108;
        rig.strips[2].gain = 0.70f;
        rig.strips[6].inputMonitoring = false;
        rig.strips[7].inputMonitoring = false;
    } else if (sceneId == "funk_band") {
        resetSceneStripStates(rig);
        rig.rigName = "Funk Band";
        rig.multiLayerMode = true;
        rig.bpm = 108.0;
        rig.strips[4].armed = true;
        rig.strips[4].keyZone.minNote = 21;
        rig.strips[4].keyZone.maxNote = 59;
        rig.strips[1].armed = true;
        rig.strips[1].keyZone.minNote = 60;
        rig.strips[1].keyZone.maxNote = 108;
        rig.strips[3].armed = true;
        rig.strips[3].keyZone.minNote = 60;
        rig.strips[3].keyZone.maxNote = 108;
        rig.strips[3].gain = 0.62f;
        rig.strips[6].inputMonitoring = false;
        rig.strips[7].inputMonitoring = false;
    } else if (sceneId == "guitar_vocal_jam") {
        resetSceneStripStates(rig);
        rig.rigName = "Guitar & Vocal Jam";
        rig.multiLayerMode = false;
        rig.bpm = 115.0;
        rig.strips[0].armed = true;
        rig.strips[0].keyZone.minNote = 21;
        rig.strips[0].keyZone.maxNote = 108;
        rig.strips[6].armed = true;
        rig.strips[6].inputMonitoring = true;
        rig.strips[7].armed = true;
        rig.strips[7].inputMonitoring = true;
    }

    return rig;
}

juce::String serializeRigToJson(const RigStateConfig& config) {
    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    root->setProperty("rigName", juce::String(config.rigName));
    root->setProperty("bpm", config.bpm);
    root->setProperty("beatsPerBar", config.beatsPerBar);
    root->setProperty("metronomeEnabled", config.metronomeEnabled);
    root->setProperty("multiLayerMode", config.multiLayerMode);
    root->setProperty("loopEnabled", config.loopEnabled);
    root->setProperty("masterGain", static_cast<double>(config.masterGain));
    root->setProperty("defaultLoopBars", config.defaultLoopBars);
    root->setProperty("activeStripIndex", config.activeStripIndex);

    juce::Array<juce::var> stripsArray;
    stripsArray.ensureStorageAllocated(kNumStrips);
    for (const auto& strip : config.strips)
        stripsArray.add(serializeStrip(strip));
    root->setProperty("strips", stripsArray);

    juce::Array<juce::var> padBarsArray;
    padBarsArray.ensureStorageAllocated(kNumLooperPads);
    for (int bars : config.padLengthBars)
        padBarsArray.add(bars);
    root->setProperty("padLengthBars", padBarsArray);

    return juce::JSON::toString(juce::var(root.get()), false);
}

bool deserializeRigFromJson(const juce::String& jsonText, RigStateConfig& outConfig) {
    juce::var parsed;
    const auto parseResult = juce::JSON::parse(jsonText, parsed);
    if (parseResult.failed() || !parsed.isObject())
        return false;

    const auto* rootObj = parsed.getDynamicObject();
    if (rootObj == nullptr)
        return false;

    RigStateConfig rig = createDefaultRig();
    const auto& props = rootObj->getProperties();

    rig.rigName = getStringOr(props, "rigName", rig.rigName);
    rig.bpm = std::clamp(getDoubleOr(props, "bpm", rig.bpm), 20.0, 300.0);
    rig.beatsPerBar = std::clamp(getIntOr(props, "beatsPerBar", rig.beatsPerBar), 1, 16);
    rig.metronomeEnabled = getBoolOr(props, "metronomeEnabled", rig.metronomeEnabled);
    rig.multiLayerMode = getBoolOr(props, "multiLayerMode", rig.multiLayerMode);
    rig.loopEnabled = getBoolOr(props, "loopEnabled", rig.loopEnabled);
    rig.masterGain = std::clamp(getFloatOr(props, "masterGain", rig.masterGain), 0.0f, 1.0f);
    rig.defaultLoopBars = std::max(1, getIntOr(props, "defaultLoopBars", rig.defaultLoopBars));
    rig.activeStripIndex = std::clamp(getIntOr(props, "activeStripIndex", rig.activeStripIndex), 0, kNumStrips - 1);

    if (const auto* stripsVar = props.getVarPointer("strips"); stripsVar != nullptr && stripsVar->isArray()) {
        if (const auto* stripsArr = stripsVar->getArray(); stripsArr != nullptr) {
            for (int i = 0; i < stripsArr->size(); ++i) {
                const auto& entry = stripsArr->getReference(i);
                if (!entry.isObject())
                    continue;

                const auto* stripObj = entry.getDynamicObject();
                if (stripObj == nullptr)
                    continue;

                const auto& stripProps = stripObj->getProperties();
                int targetIndex = getIntOr(stripProps, "index", i);
                if (targetIndex < 0 || targetIndex >= kNumStrips)
                    continue;

                deserializeStrip(stripProps, targetIndex, rig.strips[static_cast<std::size_t>(targetIndex)]);
            }
        }
    }

    if (const auto* padBarsVar = props.getVarPointer("padLengthBars");
        padBarsVar != nullptr && padBarsVar->isArray()) {
        if (const auto* padBarsArr = padBarsVar->getArray(); padBarsArr != nullptr) {
            const int count = std::min(padBarsArr->size(), kNumLooperPads);
            for (int i = 0; i < count; ++i) {
                const auto& entry = padBarsArr->getReference(i);
                if (entry.isInt() || entry.isInt64() || entry.isDouble()) {
                    const int bars = static_cast<int>(entry);
                    if (bars > 0)
                        rig.padLengthBars[static_cast<std::size_t>(i)] = bars;
                }
            }
        }
    }

    outConfig = std::move(rig);
    return true;
}

bool saveRigToFile(const RigStateConfig& config, const juce::File& file) {
    if (file == juce::File())
        return false;

    const auto parent = file.getParentDirectory();
    if (parent != juce::File() && !parent.exists()) {
        if (!parent.createDirectory())
            return false;
    }

    const auto jsonText = serializeRigToJson(config);
    return file.replaceWithText(jsonText);
}

bool loadRigFromFile(const juce::File& file, RigStateConfig& outConfig) {
    if (!file.existsAsFile()) {
        outConfig = createDefaultRig();
        return false;
    }

    const auto jsonText = file.loadFileAsString();
    if (!deserializeRigFromJson(jsonText, outConfig)) {
        outConfig = createDefaultRig();
        return false;
    }

    return true;
}

std::string encodeStateBase64(const juce::MemoryBlock& block) {
    if (block.getSize() == 0)
        return {};

    return juce::Base64::toBase64(block.getData(), block.getSize()).toStdString();
}

bool decodeStateBase64(const std::string& base64Text, juce::MemoryBlock& outBlock) {
    outBlock.reset();
    if (base64Text.empty())
        return true;

    juce::MemoryOutputStream stream(outBlock, false);
    if (!juce::Base64::convertFromBase64(stream, juce::String(base64Text))) {
        outBlock.reset();
        return false;
    }

    return true;
}

} // namespace sector::config
