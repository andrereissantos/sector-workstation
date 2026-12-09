#include "AppSettings.h"

#include <algorithm>

namespace sector::config {

namespace {

std::string normalizeFolderPath(const std::string& rawPath) {
    juce::String s = juce::String(rawPath).trim();
    while (s.length() > 1 && s.endsWithChar('/')) {
        s = s.dropLastCharacters(1);
    }
    return s.toStdString();
}

juce::Array<juce::var> stringVecToVarArray(const std::vector<std::string>& items) {
    juce::Array<juce::var> arr;
    for (const auto& item : items) {
        arr.add(juce::String(item));
    }
    return arr;
}

void varArrayToStringVec(const juce::var* v, std::vector<std::string>& out) {
    out.clear();
    if (v == nullptr || !v->isArray()) {
        return;
    }
    if (const auto* arr = v->getArray()) {
        for (const auto& entry : *arr) {
            const auto norm = normalizeFolderPath(entry.toString().toStdString());
            if (!norm.empty() && std::find(out.begin(), out.end(), norm) == out.end()) {
                out.push_back(norm);
            }
        }
    }
}

} // namespace

juce::String serializeAppSettingsToJson(const AppSettings& settings) {
    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    root->setProperty("customAuFolders", stringVecToVarArray(settings.customAuFolders));
    root->setProperty("customVst3Folders", stringVecToVarArray(settings.customVst3Folders));
    root->setProperty("midiProfilePreference", juce::String(settings.midiProfilePreference));
    root->setProperty("activeRigId", juce::String(settings.activeRigId));
    root->setProperty("setlistOrder", stringVecToVarArray(settings.setlistOrder));

    juce::Array<juce::var> learnArr;
    for (const auto& b : settings.midiLearnBindings) {
        auto* obj = new juce::DynamicObject();
        obj->setProperty("id", juce::String(b.id));
        obj->setProperty("action", juce::String(b.action));
        obj->setProperty("targetIndex", b.targetIndex);
        obj->setProperty("channel", b.channel);
        obj->setProperty("msgType", juce::String(b.msgType));
        obj->setProperty("data1", b.data1);
        obj->setProperty("mode", juce::String(b.mode));
        obj->setProperty("label", juce::String(b.label));
        learnArr.add(juce::var(obj));
    }
    root->setProperty("midiLearnBindings", learnArr);

    return juce::JSON::toString(juce::var(root.get()), false);
}

bool deserializeAppSettingsFromJson(const juce::String& jsonText, AppSettings& outSettings) {
    juce::var parsed;
    if (juce::JSON::parse(jsonText, parsed).failed() || !parsed.isObject()) {
        return false;
    }

    const auto* rootObj = parsed.getDynamicObject();
    if (rootObj == nullptr) {
        return false;
    }

    AppSettings result{};
    const auto& props = rootObj->getProperties();

    varArrayToStringVec(props.getVarPointer("customAuFolders"), result.customAuFolders);
    varArrayToStringVec(props.getVarPointer("customVst3Folders"), result.customVst3Folders);
    varArrayToStringVec(props.getVarPointer("setlistOrder"), result.setlistOrder);

    if (const auto* profVar = props.getVarPointer("midiProfilePreference"); profVar != nullptr) {
        const auto p = profVar->toString().trim().toStdString();
        if (!p.empty()) result.midiProfilePreference = p;
    }
    if (const auto* rigVar = props.getVarPointer("activeRigId"); rigVar != nullptr) {
        const auto r = rigVar->toString().trim().toStdString();
        if (!r.empty()) result.activeRigId = r;
    }

    if (const auto* learnVar = props.getVarPointer("midiLearnBindings");
        learnVar != nullptr && learnVar->isArray()) {
        if (const auto* arr = learnVar->getArray()) {
            for (const auto& entry : *arr) {
                const auto* obj = entry.getDynamicObject();
                if (obj == nullptr) continue;
                midi::MidiLearnBinding b{};
                b.id = obj->getProperty("id").toString().toStdString();
                b.action = obj->getProperty("action").toString().toStdString();
                b.targetIndex = static_cast<int>(obj->getProperty("targetIndex"));
                b.channel = static_cast<int>(obj->getProperty("channel"));
                b.msgType = obj->getProperty("msgType").toString().toStdString();
                if (b.msgType.empty()) b.msgType = "cc";
                b.data1 = static_cast<int>(obj->getProperty("data1"));
                b.mode = obj->getProperty("mode").toString().toStdString();
                if (b.mode.empty()) b.mode = "continuous";
                b.label = obj->getProperty("label").toString().toStdString();
                if (!b.action.empty()) {
                    result.midiLearnBindings.push_back(std::move(b));
                }
            }
        }
    }

    outSettings = std::move(result);
    return true;
}

bool saveAppSettingsToFile(const AppSettings& settings, const juce::File& file) {
    const auto parent = file.getParentDirectory();
    if (parent != juce::File{} && !parent.exists()) {
        if (parent.createDirectory().failed()) {
            return false;
        }
    }
    return file.replaceWithText(serializeAppSettingsToJson(settings));
}

bool loadAppSettingsFromFile(const juce::File& file, AppSettings& outSettings) {
    if (!file.existsAsFile()) {
        outSettings = AppSettings{};
        return false;
    }
    AppSettings parsed{};
    if (!deserializeAppSettingsFromJson(file.loadFileAsString(), parsed)) {
        outSettings = AppSettings{};
        return false;
    }
    outSettings = std::move(parsed);
    return true;
}

bool addCustomPluginFolder(std::vector<std::string>& folders, const std::string& path) {
    const std::string norm = normalizeFolderPath(path);
    if (norm.empty()) {
        return false;
    }
    if (std::find(folders.begin(), folders.end(), norm) != folders.end()) {
        return false;
    }
    folders.push_back(norm);
    return true;
}

bool removeCustomPluginFolder(std::vector<std::string>& folders, const std::string& path) {
    const std::string norm = normalizeFolderPath(path);
    const auto it = std::remove(folders.begin(), folders.end(), norm);
    if (it == folders.end()) {
        return false;
    }
    folders.erase(it, folders.end());
    return true;
}

} // namespace sector::config
