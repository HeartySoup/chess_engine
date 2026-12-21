#include "explain.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "movegen.h"

int explain_variant = 0;
double explain_margin = 0.7;

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};  // by PieceType, as in tactics.cpp

// The material of `side` minus the other side's.
int material(const Board& b, Color side) {
    int sum = 0;
    for (int t = PAWN; t <= QUEEN; ++t)
        sum += VALUE[t] * (std::popcount(b.pieces(side, PieceType(t))) - std::popcount(b.pieces(opposite(side), PieceType(t))));
    return sum;
}

int legal_moves(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size();
}

bool is_mate(const Board& b) { return b.in_check() && legal_moves(b) == 0; }

// Nothing to go on with: no legal moves, a draw by the 50 moves, or a
// position seen before (the line goes round in circles).
bool game_over(const Board& b) {
    return legal_moves(b) == 0 || b.halfmove_clock() >= 100 || b.repetitions() >= 1;
}

double wc_cp(double cp) { return 2 / (1 + std::exp(-0.00368208 * cp)) - 1; }

}  // namespace

double win_chances(LineScore s) {
    if (s.mateIn) return s.mateIn > 0 ? 1 : -1;
    return wc_cp(s.cp);
}

bool is_only_move(LineScore best, const std::optional<LineScore>& second) {
    if (!second) return true;
    // A mate in one: whatever else there is, it doesn't matter much (and
    // several mates in one are all fine to name).
    if (best.mateIn == 1) return true;
    if (best.mateIn || second->mateIn || explain_variant == 1) return win_chances(best) > win_chances(*second) + explain_margin;
    // Lichess's test is for positions where the winner has 2 pawns or more.
    // Ours come from any game, so it's taken around the middle of the two
    // scores: the gap that counts is the same wherever the game stands.
    // (Lichess's own range, +2 to +6, asks for a gap of 4 to 5.5 pawns.)
    const double middle = (best.cp + second->cp) / 2.0;
    return wc_cp(best.cp - middle) > wc_cp(second->cp - middle) + explain_margin;
}

WinningLine::WinningLine(const Board& start_, std::vector<Move> before)
    : start(start_), now(start_), moves(std::move(before)), firstAttackerMove(int(moves.size())) {
    for (Move m : moves) now.make_move(m);
    finished = game_over(now);
}

void WinningLine::answer(const std::vector<Move>& bestLine, LineScore best, const std::optional<LineScore>& second) {
    if (finished) return;
    if (bestLine.empty() || !is_only_move(best, second)) { finished = true; return; }

    // A forced mate: the engine's line is the line, to the mate.
    if (best.mateIn > 0) {
        Board b = now;
        std::vector<Move> rest;
        for (Move m : bestLine) {
            if (legal_moves(b) == 0) break;
            b.make_move(m);
            rest.push_back(m);
        }
        if (is_mate(b)) {
            for (std::size_t i = 0; i < rest.size(); i += 2) forced.push_back(false);
            moves.insert(moves.end(), rest.begin(), rest.end());
            finished = true;
            return;
        }
        // The line doesn't get there (the engine knew the rest from its
        // memory): go on one move at a time, like any other.
    }

    forced.push_back(!second);
    moves.push_back(bestLine[0]);
    now.make_move(bestLine[0]);
    if (game_over(now) || bestLine.size() < 2) { finished = true; return; }
    moves.push_back(bestLine[1]);
    now.make_move(bestLine[1]);
    if (game_over(now) || attacker_moves() >= 12) finished = true;
}

int WinningLine::attacker_moves() const { return int(forced.size()); }

std::vector<Move> WinningLine::line() const {
    std::vector<Move> result = moves;
    Board end = start;
    for (Move m : result) end.make_move(m);
    if (is_mate(end)) return result;
    // End with the attacker's move, and not with one that was the only legal
    // move (there was nothing to find): drop moves from the end until it does.
    int kept = attacker_moves();
    while (int(result.size()) > firstAttackerMove) {
        if ((result.size() - firstAttackerMove) % 2 == 0) result.pop_back();  // the defender's move
        else if (forced[kept - 1]) { result.pop_back(); --kept; }
        else break;
    }
    return result;
}

int material_won(const Board& start, const std::vector<Move>& line, int firstAttackerMove) {
    if (int(line.size()) <= firstAttackerMove) return 0;
    Board b = start;
    for (int i = 0; i < firstAttackerMove; ++i) b.make_move(line[i]);
    const Color attacker = b.side_to_move();
    Board end = start;
    for (Move m : line) end.make_move(m);
    return material(end, attacker) - material(start, attacker);
}
