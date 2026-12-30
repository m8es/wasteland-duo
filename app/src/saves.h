// The saves in a game's folder, for the list of games and the main menu.
#pragma once

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <vector>

// Autosaves have slots of their own, out of reach of the player's: 91 to 95
// in both games.
const int kAutoSlotFirst = 90;
enum AutoSlot { kAutoArea = kAutoSlotFirst, // two in turn, on arriving somewhere
    kAutoFight = kAutoSlotFirst + 2, // two in turn, before a fight
    kAutoLeave = kAutoSlotFirst + 4, // on leaving the app
    kAutoSlotEnd = kAutoSlotFirst + 5 };

// Counted from 0. Set, the engine loads this save instead of its main menu.
inline int duoContinueSlot = -1;

struct DuoSave {
    int slot;
    time_t when;
    std::string place;
};

// A path in any mix of capitals.
inline std::string duoPath(const std::string& folder, const char* name)
{
    std::string found;
    if (DIR* dir = opendir(folder.c_str())) {
        while (dirent* entry = readdir(dir)) {
            if (strcasecmp(entry->d_name, name) == 0) found = folder + "/" + entry->d_name;
        }
        closedir(dir);
    }
    return found;
}

// Newest first.
inline std::vector<DuoSave> duoSaves(const std::string& game)
{
    std::vector<DuoSave> saves;
    std::string data = duoPath(game, "data");
    std::string folder = data.empty() ? "" : duoPath(data, "savegame");
    if (folder.empty()) return saves;
    std::vector<std::string> names;
    if (DIR* dir = opendir(folder.c_str())) {
        while (dirent* entry = readdir(dir)) names.push_back(entry->d_name);
        closedir(dir);
    }
    for (const std::string& name : names) {
        int number = 0;
        if (strncasecmp(name.c_str(), "slot", 4) != 0 || sscanf(name.c_str() + 4, "%d", &number) != 1 || number < 1) continue;
        std::string path = duoPath(folder + "/" + name, "save.dat");
        struct stat info;
        if (path.empty() || stat(path.c_str(), &info) != 0 || info.st_size < 200) continue;
        // 24 bytes of signature, 5 of version, 32 of the hero's name, then 30
        // of what the save is called.
        char head[92] = "";
        if (FILE* file = fopen(path.c_str(), "rb")) {
            if (fread(head, 1, 91, file) != 91) head[0] = '\0';
            fclose(file);
        }
        if (strncmp(head, "FALLOUT SAVE FILE", 17) != 0) continue;
        std::string place = head + 61;
        if (place.empty()) place = "Save " + std::to_string(number);
        saves.push_back({ number - 1, info.st_mtime, place });
    }
    std::sort(saves.begin(), saves.end(), [](const DuoSave& a, const DuoSave& b) { return a.when > b.when; });
    return saves;
}

inline std::string duoAgo(time_t when)
{
    long minutes = std::max(0L, static_cast<long>(time(nullptr) - when) / 60);
    if (minutes < 1) return "just now";
    if (minutes < 60) return std::to_string(minutes) + " min ago";
    if (minutes < 24 * 60) return std::to_string(minutes / 60) + (minutes < 120 ? " hour ago" : " hours ago");
    long days = minutes / (24 * 60);
    return std::to_string(days) + (days == 1 ? " day ago" : " days ago");
}
