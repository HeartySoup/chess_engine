#pragma once

#include <random>
#include <span>
#include <vector>

// ---------------------------------------------------------------------------
// How strong a computer opponent plays.
//
// Two things make the engine weaker. It looks less far ahead, so it misses
// more. And it judges less exactly: before choosing, every move's score gets a
// random mistake added. With a small mistake it sometimes plays the second
// best move. With a big one, now and then a bad move looks best.
// ---------------------------------------------------------------------------
struct Level {
    const char* name;
    int depth;         // how many moves it looks ahead, counting both sides' (0: as far as the time allows)
    int milliseconds;  // ... the time, if there is no depth
    int mistake;       // the usual size of the random mistakes, in centipawns
    int lines;         // how many of the best moves it chooses from
    int bookMoves;     // how long it plays from the opening list, counting both sides' moves
};
std::span<const Level> levels();  // from weak to strong

// Which of these moves to play, by their scores in centipawns for the player,
// after adding the random mistakes. Returns its place in the list.
int choose(const std::vector<int>& scores, int mistake, std::mt19937& random);
