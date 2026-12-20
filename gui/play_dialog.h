#pragma once

#include <optional>

#include "types.h"

class QWidget;

// What kind of game to play against the engine.
struct GameChoice {
    Color you = WHITE;
    int level = 0;          // which of levels()
    bool fromHere = false;  // from the position on the board instead of the usual one
};

// Asks for it in a small window. Nothing if the user changes their mind. It
// starts with what was chosen last time. fromHere is only offered if the
// position on the board can be played.
std::optional<GameChoice> ask_for_game(QWidget* parent, bool canStartHere);
