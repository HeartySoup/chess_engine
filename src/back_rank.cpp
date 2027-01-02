#include "back_rank.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "plan_why.h"
#include "squares.h"
#include "words.h"

namespace {
Bitboard rank_of_king(Color c) { return c == WHITE ? RANK_1_BB : RANK_8_BB; }
Bitboard heavy_of(const Board& b, Color c) { return b.pieces(c, ROOK) | b.pieces(c, QUEEN); }
bool is_mate(const Board& b) {
    if (!b.in_check()) return false;
    MoveList legal;
    generate_legal_moves(b, legal);
    return legal.begin() == legal.end();
}
}  // namespace

std::optional<BackRank> back_rank(const Board& b, Color side) {
    const Color foe = opposite(side);
    BackRank r;
    r.side = side, r.king = b.king_square(side);
    const Bitboard rank = rank_of_king(side);
    if (!(square_bb(r.king) & rank) || !heavy_of(b, foe)) return std::nullopt;
    for (Bitboard out = king_attacks(r.king) & ~rank; out;) {
        const Square s = pop_lsb(out);
        if (b.pieces(side) & square_bb(s)) r.wall |= square_bb(s);
        else if (!(b.attackers_to(s) & b.pieces(foe))) return std::nullopt;
    }
    r.guards = heavy_of(b, side) & rank;
    return r;
}

std::string wall_text(const Board& b, const BackRank& r) {
    const Color foe = opposite(r.side);
    const Bitboard front = king_attacks(r.king) & ~rank_of_king(r.side), covered = front & ~r.wall;
    const std::string its = r.wall ? whats_on(b, r.wall) + (std::popcount(r.wall) > 1 ? " stand" : " stands") + " in front of it" : "";
    if (!covered) return its;
    return (its.empty() ? "" : its + ", and ") + name_of(foe) + " covers " + squares_text(covered);
}

std::vector<Move> mate_by_checks(const Board& b, int moves) {
    if (moves < 1) return {};
    MoveList legal;
    generate_legal_moves(b, legal);
    std::vector<std::pair<Move, Board>> checks;
    for (const Move m : legal) {
        const Board then = played(b, {m});
        if (!then.in_check()) continue;
        if (is_mate(then)) return {m};
        checks.emplace_back(m, then);
    }
    if (moves > 1)
        for (const auto& [m, then] : checks) {
            MoveList replies;
            generate_legal_moves(then, replies);
            std::vector<Move> longest;
            bool all = true;
            for (const Move a : replies) {
                std::vector<Move> rest = mate_by_checks(played(then, {a}), moves - 1);
                if (rest.empty()) { all = false; break; }
                if (rest.size() + 2 > longest.size()) longest = {m, a}, longest.insert(longest.end(), rest.begin(), rest.end());
            }
            if (all) return longest;
        }
    return {};
}

std::optional<Tied> tied(const Board& b, Square piece) {
    const Color us = b.side_to_move(), foe = opposite(us);
    if (b.piece_on(piece) == NO_PIECE || color_of(b.piece_on(piece)) != us || type_of(b.piece_on(piece)) == KING || b.in_check()) return std::nullopt;
    MoveList legal;
    generate_legal_moves(b, legal);
    std::vector<std::pair<Move, int>> firsts;
    int quickest = 99;
    std::vector<Move> shown;
    Board at;
    for (const Move m : legal) {
        if (m.from() != piece) continue;
        const Board then = played(b, {m});
        const std::vector<Move> mate = mate_by_checks(then, 2);
        if (mate.empty()) return std::nullopt;
        auto same = std::find_if(firsts.begin(), firsts.end(), [&](const auto& f) { return f.first == mate[0]; });
        if (same == firsts.end()) firsts.emplace_back(mate[0], 1);
        else ++same->second;
        if (int(mate.size()) < quickest) quickest = int(mate.size());
    }
    if (firsts.empty()) return std::nullopt;  // it's pinned or blocked: another story
    // (If it moves and there's the mate anyway, the piece has nothing to do with it.)
    if (!mate_by_checks(pass_from(b), 2).empty()) return std::nullopt;
    Tied t;
    t.piece = piece;
    t.check = std::max_element(firsts.begin(), firsts.end(), [](const auto& x, const auto& y) { return x.second < y.second; })->first;
    // Along which line does it come?
    for (const Move m : legal) {
        if (m.from() != piece) continue;
        const Board then = played(b, {m});
        const std::vector<Move> mate = mate_by_checks(then, 2);
        if (mate[0] != t.check) continue;
        t.mate = mate.size() == 1;
        const Board end = played(then, mate);
        const Square king = end.king_square(us);
        t.backRank = (square_bb(king) & rank_of_king(us)) && back_rank(end, us) && (end.attackers_to(king) & heavy_of(end, foe) & rank_of_king(us));
        break;
    }
    t.shuts = (between_bb(t.check.from(), t.check.to()) & square_bb(piece)) != 0;
    t.squares = square_bb(piece) | square_bb(t.check.from()) | square_bb(t.check.to()) | between_bb(t.check.from(), t.check.to());
    return t;
}

std::vector<Tied> tied_to_back_rank(const Board& b, const BackRank& r) {
    std::vector<Tied> all;
    if (b.in_check()) return all;
    const Color foe = opposite(r.side);
    const Board at = b.side_to_move() == r.side ? b : pass_from(b);
    const Bitboard rank = rank_of_king(r.side);
    for (Bitboard p = b.pieces(r.side) & ~b.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        // (Quick to see: without it, could a rook or queen get to the rank at all?)
        const Bitboard others = b.occupied() & ~square_bb(s);
        bool reaches = false;
        for (Bitboard h = heavy_of(b, foe); h && !reaches;) {
            const Square from = pop_lsb(h);
            for (Bitboard to = piece_attacks(b.piece_on(from), from, others) & rank & ~b.pieces(foe); to && !reaches;)
                reaches = (piece_attacks(make_piece(foe, ROOK), pop_lsb(to), others & ~square_bb(from)) & square_bb(r.king)) != 0;
        }
        if (!reaches) continue;
        if (auto t = tied(at, s); t && t->backRank) all.push_back(*t);
    }
    return all;
}

std::string tied_text(const Board& b, const Tied& t) {
    // The check as it's written once the piece is gone.
    static const char* LETTER[] = {"", "N", "B", "R", "Q", "K"};
    const std::string check = LETTER[int(type_of(b.piece_on(t.check.from())))] + square_to_string(t.check.to()) + (t.mate ? "#" : "+");
    std::string text = "it can't move: ";
    if (t.shuts) {
        const Square from = t.check.from(), to = t.check.to();
        text += "it shuts the " + (file_of(from) == file_of(to) ? file_text(file_of(from)) : rank_of(from) == rank_of(to) ? std::string("rank") : std::string("diagonal")) + ", and without it ";
    } else text += "without it ";
    text += "**" + check + "** " + (t.mate ? "is" : "leads to") + " mate" + (t.backRank ? " on the back rank" : "");
    return text;
}
