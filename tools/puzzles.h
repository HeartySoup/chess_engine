#pragma once

// Reading the Lichess puzzle database, for the tools that measure the tactic
// detector against it (tactics_check, explain_check).
//
// The database is free to use (CC0): https://database.lichess.org/#puzzles
// Download lichess_db_puzzle.csv.zst and unpack it to data/lichess_db_puzzle.csv.
//
// Each line: PuzzleId,FEN,Moves,Rating,RatingDeviation,Popularity,NbPlays,Themes,GameUrl,OpeningTags,...
// Moves are in UCI. The first is the opponent's move that sets the puzzle
// up; the solution starts with the second.

#include <cstdint>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "board.h"
#include "notation.h"

struct Puzzle {
    std::string id, fen, moves, themes;
};

inline std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> parts;
    std::string part;
    std::istringstream in(s);
    while (std::getline(in, part, sep)) parts.push_back(part);
    return parts;
}

inline bool parse_puzzle(const std::string& line, Puzzle& p) {
    const auto f = split(line, ',');
    if (f.size() < 8 || f[0] == "PuzzleId") return false;
    p = {f[0], f[1], f[2], f[7]};
    return true;
}

// Which set a puzzle is in: a tenth of them (by a hash of the id) are the
// test set, kept for the final measurement; the rest are for development.
// Rules tuned while looking at the test set would look better there than
// they are.
inline bool in_test_set(const std::string& id) {
    std::uint32_t h = 2166136261u;
    for (char c : id) h = (h ^ std::uint8_t(c)) * 16777619u;
    return h % 10 == 0;
}

// The puzzle's start position and its moves, setup move first. False if
// something can't be read.
inline bool read_puzzle_line(const Puzzle& p, Board& start, std::vector<Move>& line) {
    if (!start.set_fen(p.fen)) return false;
    line.clear();
    Board b = start;
    for (const std::string& u : split(p.moves, ' ')) {
        const Move m = parse_uci(b, u);
        if (m.is_null()) return false;
        line.push_back(m);
        b.make_move(m);
    }
    return line.size() >= 2;
}

// Lichess's themes for the puzzle. Every puzzle its tagger has seen gets one
// of mate / crushing / advantage / equality; some have lost their themes
// (only "middlegame" or "endgame" is left), and those can't be compared with.
inline std::set<std::string> puzzle_themes(const Puzzle& p, bool& tagged) {
    std::set<std::string> themes;
    for (const std::string& t : split(p.themes, ' ')) themes.insert(t);
    tagged = themes.count("mate") || themes.count("crushing") || themes.count("advantage") || themes.count("equality");
    return themes;
}
