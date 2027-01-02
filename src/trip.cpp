#include "trip.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "plan_why.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr std::size_t FAR = 12;  // plies of the line
}

std::optional<Trip> trip_of(const Board& start, const std::vector<Move>& line) {
    if (line.empty()) return std::nullopt;
    const Color us = start.side_to_move(), them = opposite(us);
    const PieceType piece = type_of(start.piece_on(line[0].from()));
    if (piece != KNIGHT && piece != BISHOP) return std::nullopt;
    Trip t;
    t.from = t.to = line[0].from();
    for (std::size_t i = 0; i < line.size() && i < FAR; ++i) {
        if (i % 2 == 0 && line[i].from() == t.to) {
            if (line[i].is_capture()) return std::nullopt;
            t.to = line[i].to(), t.steps.push_back(i), t.moves.push_back(line[i]);
        } else if (line[i].to() == t.to) return std::nullopt;  // it's taken
    }
    if (t.steps.size() < 2 || t.to == t.from || relative_rank(us, t.to) < 3) return std::nullopt;
    if (!(never_guarded(start, them) & square_bb(t.to))) return std::nullopt;
    return t;
}

int trips_in(const Trip& t, const std::vector<std::vector<Move>>& games) {
    int n = 0;
    for (const std::vector<Move>& g : games) {
        Square at = t.from;
        for (std::size_t i = 0; i < g.size(); ++i) {
            if (i % 2 == 0 && g[i].from() == at) at = g[i].to();
            else if (i % 2 && g[i].to() == at) break;
            if (at == t.to) { ++n; break; }
        }
    }
    return n;
}

std::string steps_text(const Board& start, const std::vector<Move>& line, const Trip& t) {
    std::vector<std::string> names;
    for (std::size_t k = 1; k < t.steps.size(); ++k) names.push_back("**" + move_text(played(start, {line.begin(), line.begin() + std::ptrdiff_t(t.steps[k])}), line[t.steps[k]]) + "**");
    return listed(names);
}

std::string arrived_text(const Board& start, const std::vector<Move>& line, const Trip& t) {
    const Color us = start.side_to_move(), them = opposite(us);
    const Board then = played(start, {line.begin(), line.begin() + std::ptrdiff_t(t.steps.back()) + 1});
    const Bitboard hits = piece_attacks(then.piece_on(t.to), t.to, then.occupied()) & then.pieces(them);
    std::string text = "no pawn of " + name_of(them) + "'s can ever chase it away";
    if (hits && std::popcount(hits) <= 3) text += ", and it attacks " + whats_on(then, hits);
    return text;
}
