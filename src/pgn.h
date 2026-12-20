#pragma once

#include <string>
#include <vector>

#include "game.h"

// Reading and writing games as PGN ("Portable Game Notation"), the text
// format that every chess website and program uses:
//
//   [White "Anderssen, Adolf"]          facts about the game, called tags
//   [Result "1-0"]
//
//   1. e4 e5 2. f4 {The King's Gambit}  a comment
//   exf4 (2... d5 3. exd5) 3. Bc4!      a variation, and a good move
//   Qh4+ $6 1-0                         the same kind of mark, as a number
//
// A file can hold many games, one after another.

// Cuts a file into its games, without looking at the moves, so this is quick
// even for thousands of games. The text of each game is kept as it was.
std::vector<std::string> split_pgn(const std::string& text);

struct PgnGame {
    Game game;
    std::string error;  // what couldn't be read, or "" if everything was fine
};

// Reads one game. Files from the internet aren't always perfect, so it keeps
// what it can: after a move that makes no sense it skips the rest of that
// variation, or stops if it's in the main line, and says so in `error`.
PgnGame read_pgn(const std::string& text);

// Reads only the tags, for a list of the games in a file.
Game read_pgn_tags(const std::string& text);

// Writes a game, with all its variations, comments and symbols.
std::string write_pgn(const Game& game);
