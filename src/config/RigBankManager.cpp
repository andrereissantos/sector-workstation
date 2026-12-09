#include "RigBankManager.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace sector::config {

RigBankManager::RigBankManager(const juce::File& configDir)
    : configDir_(configDir) {}

void RigBankManager::setConfigDirectory(const juce::File& configDir) {
    configDir_ = configDir;
}

std::string RigBankManager::sanitizeRigId(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    bool prevUnderscore = false;
    for (unsigned char ch : name) {
        if (std::isalnum(ch)) {
            out.push_back(static_cast<char>(std::tolower(ch)));
            prevUnderscore = false;
        } else if (!prevUnderscore && !out.empty()) {
            out.push_back('_');
            prevUnderscore = true;
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.empty()) {
        return "custom_rig";
    }
    return out;
}

juce::File RigBankManager::resolveRigFile(const std::string& rigId) const {
    const std::string safeId = (rigId == "default_rig" || rigId.empty())
                                   ? "default_rig"
                                   : sanitizeRigId(rigId);
    if (safeId == "default_rig") {
        return configDir_.getChildFile("default_rig.json");
    }
    return getRigsDirectory().getChildFile(juce::String(safeId) + ".json");
}

std::vector<RigBankEntry> RigBankManager::listRigs(const std::vector<std::string>& setlistOrder) const {
    std::vector<RigBankEntry> rawEntries;

    auto appendFromFile = [&](const juce::File& file, bool isDefault) {
        if (!file.existsAsFile()) return;
        RigStateConfig cfg;
        if (!loadRigFromFile(file, cfg)) return;
        RigBankEntry e;
        e.id = isDefault ? "default_rig" : file.getFileNameWithoutExtension().toStdString();
        e.rigName = cfg.rigName.empty() ? e.id : cfg.rigName;
        e.bpm = cfg.bpm;
        e.filePath = file.getFullPathName().toStdString();
        e.isDefault = isDefault;
        rawEntries.push_back(std::move(e));
    };

    appendFromFile(configDir_.getChildFile("default_rig.json"), true);

    const auto rigsDir = getRigsDirectory();
    if (rigsDir.isDirectory()) {
        auto files = rigsDir.findChildFiles(juce::File::findFiles, false, "*.json");
        files.sort();
        for (const auto& f : files) {
            if (f.getFileNameWithoutExtension() == "default_rig") continue;
            appendFromFile(f, false);
        }
    }

    // Sort by setlistOrder if provided, keeping default_rig first if unlisted
    if (!setlistOrder.empty()) {
        std::unordered_map<std::string, size_t> orderMap;
        for (size_t i = 0; i < setlistOrder.size(); ++i) {
            orderMap[setlistOrder[i]] = i;
        }
        std::stable_sort(rawEntries.begin(), rawEntries.end(),
                         [&](const RigBankEntry& a, const RigBankEntry& b) {
                             const auto itA = orderMap.find(a.id);
                             const auto itB = orderMap.find(b.id);
                             const size_t posA = (itA != orderMap.end()) ? itA->second : (a.isDefault ? 0 : 100000);
                             const size_t posB = (itB != orderMap.end()) ? itB->second : (b.isDefault ? 0 : 100000);
                             if (posA != posB) return posA < posB;
                             return a.rigName < b.rigName;
                         });
    }

    for (size_t i = 0; i < rawEntries.size(); ++i) {
        rawEntries[i].bankNumber = static_cast<int>(i) + 1;
    }
    return rawEntries;
}

bool RigBankManager::loadRig(const std::string& rigId, RigStateConfig& outConfig) const {
    const auto file = resolveRigFile(rigId);
    if (!file.existsAsFile()) {
        return false;
    }
    return loadRigFromFile(file, outConfig);
}

bool RigBankManager::saveRig(const std::string& rigId, const RigStateConfig& config) const {
    const auto file = resolveRigFile(rigId);
    return saveRigToFile(config, file);
}

std::string RigBankManager::createRig(const std::string& displayName, const RigStateConfig& templateConfig) const {
    std::string baseId = sanitizeRigId(displayName);
    if (baseId == "default_rig") {
        baseId = "song_rig";
    }
    std::string candidateId = baseId;
    int suffix = 2;
    while (resolveRigFile(candidateId).existsAsFile()) {
        candidateId = baseId + "_" + std::to_string(suffix++);
    }

    RigStateConfig copy = templateConfig;
    copy.rigName = displayName.empty() ? candidateId : displayName;
    if (!saveRig(candidateId, copy)) {
        return {};
    }
    return candidateId;
}

bool RigBankManager::deleteRig(const std::string& rigId) const {
    if (rigId.empty() || rigId == "default_rig") {
        return false; // Never delete primary default_rig.json
    }
    const auto file = resolveRigFile(rigId);
    if (!file.existsAsFile()) {
        return false;
    }
    return file.deleteFile();
}

std::string RigBankManager::getAdjacentRigId(const std::string& currentRigId,
                                             int delta,
                                             const std::vector<std::string>& setlistOrder) const {
    const auto rigs = listRigs(setlistOrder);
    if (rigs.empty()) {
        return "default_rig";
    }
    if (rigs.size() == 1 || delta == 0) {
        return rigs[0].id;
    }

    int curIdx = 0;
    for (size_t i = 0; i < rigs.size(); ++i) {
        if (rigs[i].id == currentRigId) {
            curIdx = static_cast<int>(i);
            break;
        }
    }

    const int n = static_cast<int>(rigs.size());
    const int nextIdx = ((curIdx + delta) % n + n) % n;
    return rigs[static_cast<size_t>(nextIdx)].id;
}

} // namespace sector::config
