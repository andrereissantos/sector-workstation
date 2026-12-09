#pragma once

#include "RigConfig.h"
#include "Types.h"

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace sector::config {

struct RigBankEntry {
    std::string id;       // Filename stem (e.g. "default_rig", "funk_set_song_2")
    std::string rigName;  // Display name inside JSON
    double bpm = 120.0;
    int bankNumber = 1;   // 1-based position in bank list
    std::string filePath;
    bool isDefault = false;
};

class RigBankManager {
public:
    explicit RigBankManager(const juce::File& configDir = {});

    void setConfigDirectory(const juce::File& configDir);
    juce::File getConfigDirectory() const { return configDir_; }
    juce::File getRigsDirectory() const { return configDir_.getChildFile("rigs"); }

    // Scans config/default_rig.json + config/rigs/*.json, ordered by setlistOrder then alphabetically.
    std::vector<RigBankEntry> listRigs(const std::vector<std::string>& setlistOrder = {}) const;

    juce::File resolveRigFile(const std::string& rigId) const;
    bool loadRig(const std::string& rigId, RigStateConfig& outConfig) const;
    bool saveRig(const std::string& rigId, const RigStateConfig& config) const;
    std::string createRig(const std::string& displayName, const RigStateConfig& templateConfig) const;
    bool deleteRig(const std::string& rigId) const;

    // Bank navigation helpers (wraps around cleanly for pedalboard-style live switching)
    std::string getAdjacentRigId(const std::string& currentRigId,
                                 int delta,
                                 const std::vector<std::string>& setlistOrder = {}) const;

    static std::string sanitizeRigId(const std::string& name);

private:
    juce::File configDir_;
};

} // namespace sector::config
