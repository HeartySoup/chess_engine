#pragma once

#include <string>

#include "plan.h"
#include "theme.h"

// ---------------------------------------------------------------------------
// What the words of a plan mean, for someone who points at them: what the
// idea is, when it works, and when it doesn't. (What the labels on the board
// mean is in board_labels.h.)
// ---------------------------------------------------------------------------
struct Meaning {
    const char* what;
    const char* works;  // "Works if ..."
    const char* fails;  // "Fails if ..."
    bool empty() const { return !*what; }
};
Meaning meaning_of(Theme::Kind k);
Meaning meaning_of(IdeaKind k);
