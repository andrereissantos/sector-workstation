#pragma once

#include "Types.h"

#include <juce_core/juce_core.h>

#include <string>

namespace sector::config {

// Builds the default 8-strip rig pre-mapped to AudioUnits discovered on this macOS machine:
// 1: Piano V3, 2: Stage-73 V2, 3: Augmented STRINGS, 4: B-3 V2, 5: Mini V4, 6: Pigments,
// 7: Mic In 1 (Pre 1973 + Rev PLATE-140), 8: Guitar/Bass Hi-Z In 2 (AmpliTube 5 + Comp FET-76).
RigStateConfig createDefaultRig();

// Applies one of the 4 kid-friendly 1-click Quick-Scene presets:
// - "grand_piano"      ("Grand Piano")
// - "piano_strings"    ("Piano + Strings")
// - "funk_band"        ("Funk Band")
// - "guitar_vocal_jam" ("Guitar & Vocal Jam")
RigStateConfig applyQuickScene(const std::string& sceneId, const RigStateConfig& baseRig);

// Serialize / deserialize RigStateConfig (including Base64-encoded AudioUnit getStateInformation blobs)
juce::String serializeRigToJson(const RigStateConfig& config);
bool deserializeRigFromJson(const juce::String& jsonText, RigStateConfig& outConfig);

// Save / load to disk (e.g., config/default_rig.json)
bool saveRigToFile(const RigStateConfig& config, const juce::File& file);
bool loadRigFromFile(const juce::File& file, RigStateConfig& outConfig);

// Base64 helpers for AudioUnit getStateInformation() / setStateInformation()
std::string encodeStateBase64(const juce::MemoryBlock& block);
bool decodeStateBase64(const std::string& base64Text, juce::MemoryBlock& outBlock);

} // namespace sector::config
