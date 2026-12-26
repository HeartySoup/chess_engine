#pragma once

#include <QString>

#include <vector>

#include "board_labels.h"
#include "board_widget.h"

// Turns the labels (board_labels.h) into signs for the board, and into the
// text that appears when you point at one: the word, what it means, why it's
// true here, and what is easily missed.

// `b`: the position that the label belongs to.
QString label_tip(const Board& b, const BoardLabel& label);

// All of `labels` as tags. Only those in `drawn` get a sign; the others just
// answer the mouse. Green: good for `side`. `shown` is the position on the
// board: a label on a piece that isn't there any more is left out.
std::vector<BoardTag> board_tags(const Board& b, const std::vector<BoardLabel>& labels, const std::vector<BoardLabel>& drawn, Color side, const Board& shown);
