#pragma once

#include <vector>

#include "move.h"
#include "recap.h"

// ---------------------------------------------------------------------------
// The text of a recap names moves: "after **18... exf4** ... **24. Rb7** is the
// move for it". To show one on the board, it takes all the moves before it.
//
// A move in the text can be the next one after the one named before it ("But
// then comes **17... Bg4**. Your best answer is **18. Nd2**"), or a later one in
// a line the recap knows. If it's neither, there is no way to it: "with a free
// move, Black would play ..." is about a position that the game can't get to.
// ---------------------------------------------------------------------------
struct MovePaths {
    std::vector<Move> name;                // of the part's name, if that is a move
    std::vector<std::vector<Move>> text;   // one for each "**...**" in the text, in order. Empty: no way there
};
MovePaths move_paths(const Recap& recap, const Recap::Part& part);
