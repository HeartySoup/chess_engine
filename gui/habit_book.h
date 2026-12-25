#pragma once

#include <QString>

#include <set>
#include <string>
#include <vector>

#include "game_study.h"

// The games that have been studied, kept in a file on this computer: so each
// game has to be studied only once, and habits can be found across all of
// them. The file is text (see write_study), and only ever added to.
class HabitBook {
public:
    // Normally in the folder that Windows has for the app's data.
    HabitBook();

    const std::vector<StudiedGame>& games() const { return known; }
    bool has(const std::string& key) const { return keys.count(key) > 0; }
    // False if the file couldn't be written; until the app is closed the game
    // is known all the same.
    bool add(const StudiedGame& game);
    const QString& file() const { return path; }

private:
    QString path;
    std::vector<StudiedGame> known;
    std::set<std::string> keys;
};
