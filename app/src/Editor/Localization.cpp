#include <Editor/Localization.hpp>

#include <Util/Logger.hpp>

#include <yaml-cpp/yaml.h>

#include <array>
#include <cstddef>
#include <fstream>
#include <string>
#include <unordered_set>

namespace Loc {

namespace {

struct Entry {
    std::string ja;
    std::string en;
};

constexpr size_t KEY_COUNT = static_cast<size_t>(LocKey::Count);

std::array<Entry, KEY_COUNT> g_table{};
std::array<bool, KEY_COUNT> g_warnedMissingKey{};
Lang g_lang = Lang::JA;
bool g_loaded = false;
bool g_warnedNotLoaded = false;

void resetLoadWarnings() {
    g_warnedNotLoaded = false;
    g_warnedMissingKey.fill(false);
}

const char* keyNameAt(size_t index) {
    switch (static_cast<LocKey>(index)) {
#define RCBN_LOC_KEY_NAME_CASE(name) \
    case LocKey::name: \
        return #name;
        RCBN_LOC_KEYS(RCBN_LOC_KEY_NAME_CASE)
#undef RCBN_LOC_KEY_NAME_CASE
    case LocKey::Count:
        break;
    }
    return "UnknownLocKey";
}

void clearTable() {
    for (Entry& entry : g_table) {
        entry.ja.clear();
        entry.en.clear();
    }
    g_loaded = false;
    resetLoadWarnings();
}

bool readLanguageString(
    const YAML::Node& entry,
    const char* languageKey,
    const std::filesystem::path& path,
    const char* locKeyName,
    std::string& out)
{
    const YAML::Node value = entry[languageKey];
    if (!value) {
        RCBN_ERROR("Localization: missing '" << languageKey << "' for key '"
                   << locKeyName << "' in " << path.string());
        return false;
    }
    if (!value.IsScalar()) {
        RCBN_ERROR("Localization: '" << languageKey << "' for key '"
                   << locKeyName << "' is not a string in " << path.string());
        return false;
    }
    std::string text;
    try {
        text = value.as<std::string>();
    }
    catch (const std::exception& error) {
        RCBN_ERROR("Localization: failed to read '" << languageKey << "' for key '"
                   << locKeyName << "' in " << path.string() << ": " << error.what());
        return false;
    }
    if (text.empty()) {
        RCBN_ERROR("Localization: empty '" << languageKey << "' for key '"
                   << locKeyName << "' in " << path.string());
        return false;
    }
    out = std::move(text);
    return true;
}

} // namespace

void setLanguage(Lang lang) {
    g_lang = lang;
}

Lang getLanguage() {
    return g_lang;
}

const char* keyName(LocKey key) {
    const size_t index = static_cast<size_t>(key);
    if (index >= KEY_COUNT) {
        RCBN_WARN("Localization: keyName received an invalid LocKey index " << index);
        return "UnknownLocKey";
    }
    return keyNameAt(index);
}

bool isLoaded() {
    return g_loaded;
}

const char* t(LocKey key) {
    const char* name = keyName(key);
    const size_t index = static_cast<size_t>(key);
    if (index >= KEY_COUNT) {
        RCBN_WARN("Localization: t() received an invalid LocKey; returning key name");
        return name;
    }
    if (!g_loaded) {
        if (!g_warnedNotLoaded) {
            RCBN_WARN("Localization: t(" << name
                      << ") called before a successful load; returning key name");
            g_warnedNotLoaded = true;
        }
        return name;
    }
    const Entry& entry = g_table[index];
    const std::string* text = &entry.en;
    if (g_lang == Lang::JA) {
        text = &entry.ja;
    }
    if (text->empty()) {
        if (!g_warnedMissingKey[index]) {
            RCBN_WARN("Localization: missing or empty string for key '" << name
                      << "'; returning key name");
            g_warnedMissingKey[index] = true;
        }
        return name;
    }
    return text->c_str();
}

bool loadFromFile(const std::filesystem::path& path) {
    std::error_code existsError;
    if (!std::filesystem::exists(path, existsError) || existsError) {
        RCBN_ERROR("Localization: file is missing: " << path.string());
        clearTable();
        return false;
    }
    if (!std::filesystem::is_regular_file(path, existsError) || existsError) {
        RCBN_ERROR("Localization: path is not a readable file: " << path.string());
        clearTable();
        return false;
    }

    std::ifstream input(path);
    if (!input) {
        RCBN_ERROR("Localization: file is unreadable: " << path.string());
        clearTable();
        return false;
    }

    YAML::Node root;
    try {
        root = YAML::Load(input);
    }
    catch (const std::exception& error) {
        RCBN_ERROR("Localization: YAML parse error in " << path.string()
                   << ": " << error.what());
        clearTable();
        return false;
    }

    if (!root || !root.IsMap()) {
        RCBN_ERROR("Localization: root is not a map in " << path.string());
        clearTable();
        return false;
    }

    std::unordered_set<std::string> knownKeys;
    knownKeys.reserve(KEY_COUNT);
    for (size_t i = 0; i < KEY_COUNT; ++i) {
        knownKeys.insert(keyNameAt(i));
    }

    for (const auto& item : root) {
        std::string yamlKey;
        try {
            yamlKey = item.first.as<std::string>();
        }
        catch (const std::exception& error) {
            RCBN_WARN("Localization: non-string key in " << path.string()
                      << ": " << error.what());
            continue;
        }
        if (knownKeys.find(yamlKey) == knownKeys.end()) {
            RCBN_WARN("Localization: unknown extra key '" << yamlKey
                      << "' in " << path.string());
        }
    }

    std::array<Entry, KEY_COUNT> loaded{};
    bool complete = true;
    for (size_t i = 0; i < KEY_COUNT; ++i) {
        const char* name = keyNameAt(i);
        const YAML::Node entry = root[name];
        if (!entry) {
            RCBN_ERROR("Localization: missing key '" << name << "' in " << path.string());
            complete = false;
            continue;
        }
        if (!entry.IsMap()) {
            RCBN_ERROR("Localization: entry for key '" << name
                       << "' is not a map in " << path.string());
            complete = false;
            continue;
        }
        if (!readLanguageString(entry, "ja", path, name, loaded[i].ja)) {
            complete = false;
        }
        if (!readLanguageString(entry, "en", path, name, loaded[i].en)) {
            complete = false;
        }
    }

    g_table = std::move(loaded);
    g_loaded = true;
    resetLoadWarnings();
    if (!complete) {
        RCBN_WARN("Localization: loaded " << path.string()
                  << " with missing or invalid entries");
    }
    return complete;
}

} // namespace Loc
