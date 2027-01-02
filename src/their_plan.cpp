#include "their_plan.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "line_words.h"
#include "move_facts.h"
#include "plan_why.h"
#include "squares.h"
#include "words.h"

namespace {
std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }
int count_of(Bitboard b) { return std::popcount(b); }

// The pawn that it's about: their passed pawn, or your weak one.
Square pawn_of(const Theme& t, const Board& start) {
    if (t.kind == Theme::PAWN) return t.target ? lsb(t.target) : NO_SQUARE;
    if (t.kind != Theme::PASSED) return NO_SQUARE;
    for (Bitboard p = start.pieces(t.side, PAWN); p;) {
        const Square s = pop_lsb(p), next = Square(t.side == WHITE ? s + 8 : s - 8);
        if (t.target & square_bb(next)) return s;
    }
    return NO_SQUARE;
}

// Does your move `m` do something against it? (A piece that takes something is there for that,
// and not for this.)
bool against(const Theme& t, const Board& at, Move m, Square pawn) {
    const Color us = at.side_to_move();
    const PieceType piece = type_of(at.piece_on(m.from()));
    const Square to = m.to();
    Board after = at;
    after.make_move(m);
    if (piece != KING && exchange(after, to, t.side) >= 100) return false;
    const auto more = [&](Square s) { return count_of(after.attackers_to(s) & after.pieces(us)) > count_of(at.attackers_to(s) & at.pieces(us)); };
    switch (t.kind) {
        case Theme::FILE: {
            const Bitboard file = file_bb(file_of(lsb(t.target)));
            if (piece != ROOK || !(file & square_bb(to)) || (file & square_bb(m.from()))) return false;
            return !m.is_capture() || type_of(at.piece_on(to)) == ROOK;
        }
        case Theme::PASSED: {
            if (to == pawn) return true;
            const Square next = Square(t.side == WHITE ? pawn + 8 : pawn - 8);
            if (m.is_capture() || next > 63) return false;
            return (piece != PAWN && (t.target & square_bb(to)) && !(t.target & square_bb(m.from()))) || more(pawn) || more(next);
        }
        case Theme::PAWN: return m.from() == pawn || (!m.is_capture() && more(pawn));
        case Theme::SQUARE: return !m.is_capture() && (to == lsb(t.target) || (piece != PAWN && piece != KING && more(lsb(t.target))));
        default: return false;
    }
}
}

std::optional<TheirPlan> their_plan(const Board& start, const std::vector<std::vector<Move>>& games, const std::vector<std::vector<Move>>& longer, const std::vector<Move>& line) {
    const Color us = start.side_to_move(), them = opposite(us);
    const auto theme = shared_theme(start, them, games, longer, line);
    if (!theme) return std::nullopt;
    TheirPlan p;
    p.theme = *theme, p.squares = theme->target;
    const Square pawn = pawn_of(*theme, start);
    if (!theme->target) return std::nullopt;
    const auto before = [&](std::size_t i) { return played(start, {line.begin(), line.begin() + std::ptrdiff_t(i)}); };
    // With which move do they start on it? Not just one that has to do with it: a rook that
    // gets to the file, the pawn itself, a piece that aims at yours. If there is none, the line
    // only gets close to it.
    const auto serves = [&](std::size_t i) {
        const Board at = before(i), after = before(i + 1);
        const Move m = line[i];
        const PieceType piece = type_of(at.piece_on(m.from()));
        const auto more = [&](Square s) { return count_of(after.attackers_to(s) & after.pieces(them)) > count_of(at.attackers_to(s) & at.pieces(them)); };
        switch (theme->kind) {
            case Theme::FILE: return piece == ROOK && file_of(m.to()) == file_of(lsb(theme->target)) && file_of(m.from()) != file_of(m.to());
            case Theme::PASSED: return m.from() == pawn && !m.is_capture();
            case Theme::PAWN: return m.to() == pawn || (!m.is_capture() && more(pawn));
            case Theme::SQUARE: return piece != PAWN && piece != KING && (square_bb(m.to()) & theme->target) != 0;
            default: return false;
        }
    };
    std::size_t when = 1;
    while (when < line.size() && !serves(when)) {
        // (Your pawn or theirs has moved or has gone: then it's another story.)
        if (pawn != NO_SQUARE && (line[when].from() == pawn || line[when].to() == pawn || line[when - 1].from() == pawn || line[when - 1].to() == pawn)) return std::nullopt;
        when += 2;
    }
    if (when >= line.size()) return std::nullopt;
    if (when == 1 && line[1].to() == pawn) return std::nullopt;  // (taken at once: that's no long run)
    p.when = when;
    // Does the best line do something about it?
    for (std::size_t i = 0; i < line.size(); i += 2) {
        if (pawn != NO_SQUARE && std::any_of(line.begin(), line.begin() + std::ptrdiff_t(i), [&](Move m) { return m.from() == pawn || m.to() == pawn; })) break;  // (another story by then)
        if (!only_saves(start, line, i) && against(*theme, before(i), line[i], pawn)) return std::nullopt;
    }
    const std::string they = name_of(them), move = " (" + bold(before(when), line[when]) + ")";
    switch (theme->kind) {
        case Theme::FILE: {
            const int f = file_of(lsb(theme->target));
            const Bitboard mine = file_bb(f) & start.pieces(us, PAWN);
            const std::string file = std::string(mine ? "the half-open " : "the open ") + file_text(f);
            p.wants = they + (mine ? " wants to press on " : " wants a rook on ") + file + move + ": " +
                      (mine ? "there's no pawn of its own in the way, so its rook looks at your pawn on " + square_to_string(them == WHITE ? lsb(mine) : Square(63 - std::countl_zero(mine))) + "." : "no pawn stands on it, so a rook there looks right into your position.");
            break;
        }
        case Theme::PASSED:
            if (pawn == NO_SQUARE) return std::nullopt;
            p.wants = they + " wants to push the passed pawn on " + square_to_string(pawn) + move + ": no pawn of yours can stop it any more, so your pieces have to.";
            p.squares |= square_bb(pawn);
            break;
        case Theme::PAWN:
            p.wants = they + " wants to go for your pawn on " + square_to_string(pawn) + move + ": no other pawn can protect it, so your pieces have to.";
            break;
        case Theme::SQUARE:
            p.wants = they + " wants a piece on " + square_to_string(lsb(theme->target)) + move + ": no pawn of yours can ever chase it away from there.";
            break;
        default: return std::nullopt;  // (its pieces that aren't out, or its two bishops, are on the board already. And that it wants to trade was right in only 6 of 10.)
    }
    return p;
}

bool still_true(const TheirPlan& p, const Board& start, const Board& now) {
    if (!p.theme.target) return false;
    const int f = file_of(lsb(p.theme.target));
    const Bitboard near = file_bb(f) | (p.theme.kind == Theme::FILE ? 0 : (f > 0 ? file_bb(f - 1) : 0) | (f < 7 ? file_bb(f + 1) : 0));
    return (start.pieces(PAWN) & near) == (now.pieces(PAWN) & near) && (start.pieces(WHITE, PAWN) & near) == (now.pieces(WHITE, PAWN) & near);
}
