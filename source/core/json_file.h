#pragma once

// ─────────────────────────────────────────────
// JSON files that survive a crash or power loss while they are written.
// The previous version stays next to the file as "<name>.bak".
// ─────────────────────────────────────────────

#include "rapidjson/document.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace ss {

// Reads the file, or its backup when the file is missing or damaged
inline bool loadJsonFile(const std::string& path, rapidjson::Document& doc) {
    for (const std::string& name : {path, path + ".bak"}) {
        std::ifstream file(name, std::ios::binary);
        if (!file.is_open()) continue;
        const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        doc.Parse(content.c_str(), content.size());
        if (!doc.HasParseError() && doc.IsObject()) return true;
        printf("[Storage] %s is damaged\n", name.c_str());
    }
    return false;
}

inline bool saveJsonFile(const std::string& path, const std::string& content) {
    const std::string fresh = path + ".tmp", backup = path + ".bak";
    {
        std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
        file << content;
        file.close();
        if (!file) return false; // e.g. the card is full: the old file is untouched
    }
    // The console's rename does not replace existing files. A damaged file must not replace a good backup.
    rapidjson::Document current;
    std::ifstream old(path, std::ios::binary);
    if (old.is_open()) {
        const std::string text((std::istreambuf_iterator<char>(old)), std::istreambuf_iterator<char>());
        old.close();
        current.Parse(text.c_str(), text.size());
        if (!current.HasParseError() && current.IsObject()) {
            remove(backup.c_str());
            rename(path.c_str(), backup.c_str());
        } else {
            remove(path.c_str());
        }
    }
    return rename(fresh.c_str(), path.c_str()) == 0;
}

} // namespace ss
