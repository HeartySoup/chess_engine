#pragma once

// ---------------------------------------------------------------------------
// Score: a value in two halves, one for the middlegame and one for the
// endgame. Pieces are worth different amounts, and want different squares,
// at different stages of the game (a king hides in the middlegame and comes
// out to fight in the endgame), so the engine keeps both numbers and blends
// them by how much material is left (see taper() in evaluate.h).
// ---------------------------------------------------------------------------
struct Score {
    int mg = 0;  // middlegame
    int eg = 0;  // endgame

    constexpr Score& operator+=(Score o) { mg += o.mg; eg += o.eg; return *this; }
    constexpr Score& operator-=(Score o) { mg -= o.mg; eg -= o.eg; return *this; }
    friend constexpr Score operator+(Score a, Score b) { return a += b; }
    friend constexpr Score operator-(Score a, Score b) { return a -= b; }
    friend constexpr Score operator-(Score a) { return {-a.mg, -a.eg}; }
    friend constexpr Score operator*(Score a, int n) { return {a.mg * n, a.eg * n}; }
    bool operator==(const Score&) const = default;
};
