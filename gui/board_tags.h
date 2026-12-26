#pragma once

#include <QString>

#include <string>
#include <vector>

#include "board_labels.h"
#include "board_widget.h"
#include "plan.h"

// Turns the labels (board_labels.h) into signs for the board, and into the
// text that appears when you point at one: the word, what it means, why it's
// true here, and what is easily missed.

// `b`: the position that the label belongs to.
// `plan`: what the plan does about it, or nothing.
QString label_tip(const Board& b, const BoardLabel& label, const std::string& plan = "");

// All of `labels` as tags. Only those in `drawn` get a sign; the others just
// answer the mouse. Green: good for `side`. `shown` is the position on the
// board, and `plan` the plan if there is one: a label on a piece that isn't there any more is left out.
std::vector<BoardTag> board_tags(const Board& b, const std::vector<BoardLabel>& labels, const std::vector<BoardLabel>& drawn, Color side, const Board& shown, const GamePlan* plan = nullptr);
