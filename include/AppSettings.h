#pragma once

#include "MidiLearnMap.h"

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace sector::config {

struct AppSettings {
    std::vector<std::string> customAuFolders;
    std::vector<std::string> customVst3Folders;
    std::string midiProfilePreference = "auto";
    std::string activeRigId = "default_rig";
    std::vector<std::string> setlistOrder;
    std::vector<midi::MidiLearnBinding> midiLearnBindings;
};

juce::String serializeAppSettingsToJson(const AppSettings& settings);
bool deserializeAppSettingsFromJson(const juce::String& jsonText, AppSettings& outSettings);

bool saveAppSettingsToFile(const AppSettings& settings, const juce::File& file);
bool loadAppSettingsFromFile(const juce::File& file, AppSettings& outSettings);

// Deduplicated folder add/remove helpers (normalizes trailing slashes, rejects empty)
bool addCustomPluginFolder(std::vector<std::string>& folders, const std::string& path);
bool removeCustomPluginFolder(std::vector<std::string>& folders, const std::string& path);

} // namespace sector::config
