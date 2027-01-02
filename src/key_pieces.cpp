#include "key_pieces.h"

#include <algorithm>
#include <bit>
#include <optional>

#include "bitboard.h"
#include "king_danger.h"
#include "move_facts.h"
#include "recap.h"
#include "movegen.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {
int count_of(Bitboard b) { return std::popcount(b); }

int steps_between(Square x, Square y) { return std::max(std::abs(file_of(x) - file_of(y)), std::abs(rank_of(x) - rank_of(y))); }
// All squares that this side's pieces and pawns hit.
Bitboard attacks_of(const Board& b, Color c) {
    Bitboard all = 0;
    for (Bitboard p = b.pieces(c); p;) { const Square s = pop_lsb(p); all |= piece_attacks(b.piece_on(s), s, b.occupied()); }
    return all;
}
// The board without these, if that is a position that can be played on.
std::optional<Board> without(const Board& b, Bitboard gone) {
    Setup x = setup_of(b);
    for (Bitboard g = gone; g;) x.squares[pop_lsb(g)] = NO_PIECE;
    x.castling &= castling_possible(x);
    x.epSquare = NO_SQUARE;
    if (!setup_problem(x).empty()) return std::nullopt;
    Board o;
    if (!o.set_fen(setup_fen(x)) || o.in_check() || is_over(o)) return std::nullopt;
    return o;
}
// Does something hang only because of it? Then that would count, and not the piece.
bool hangs(const Board& b, const Board& o) {
    for (const Color c : {WHITE, BLACK}) if (loose_pieces(o, c) & ~loose_pieces(b, c)) return true;
    return false;
}
Bitboard safe_squares(const Board& b, Square s) {
    const Color c = color_of(b.piece_on(s));
    return piece_attacks(b.piece_on(s), s, b.occupied()) & ~b.pieces(c) & ~pawn_attacks_of(b, opposite(c));
}
// What can be seen of it on the board: all reasons, the clearest first. First what
// the move that is strong without it says, then what stands there.
std::vector<KeyPiece> reasons(const Board& b, const KeyPiece& found) {
    std::vector<KeyPiece> all;
    const Square s = found.square;
    const Color c = color_of(b.piece_on(s)), profits = found.kind == KeyPiece::KEY_PAWN ? opposite(c) : c;
    const auto add = [&](KeyPiece::Why why, Square piece, Square about) {
        KeyPiece k = found;
        k.why = why, k.piece = piece, k.about = about;
        if (std::none_of(all.begin(), all.end(), [&](const KeyPiece& o) { return o.piece == piece; })) all.push_back(k);
    };
    if (!found.then.is_null()) {
        const Square from = found.then.from(), to = found.then.to();
        if (to == s) add(KeyPiece::STANDS_THERE, from, s);
        else if (between_bb(from, to) & square_bb(s)) add(KeyPiece::BLOCKS, from, to);
        else if (profits != c && (pawn_attacks(c, s) & square_bb(to))) add(b.piece_on(to) != NO_PIECE ? KeyPiece::PROTECTS : KeyPiece::KEEPS_OUT, from, to);
    }
    // A line that would go on through it: to their king, or to a piece or pawn.
    const Color others = opposite(profits);
    const Bitboard king = king_attacks(b.king_square(others)) | square_bb(b.king_square(others));
    for (const PieceType t : {BISHOP, ROOK, QUEEN})
        for (Bitboard p = b.pieces(profits, t); p;) {
            const Square x = pop_lsb(p);
            const Bitboard more = piece_attacks(b.piece_on(x), x, found.without.occupied()) & ~piece_attacks(b.piece_on(x), x, b.occupied());
            if (!(piece_attacks(b.piece_on(x), x, b.occupied()) & square_bb(s))) continue;
            // (At the king itself, or only at a square next to it: the nearest one.)
            if (more & king) {
                Square at = b.king_square(others);
                if (!(more & square_bb(at)))
                    for (Bitboard q = more & king, best = 0; q;) {
                        const Square y = pop_lsb(q);
                        if (!best || steps_between(x, y) < steps_between(x, at)) at = y, best = 1;
                    }
                add(KeyPiece::SHUTS, x, at);
            }
            else if (const Bitboard hits = more & (b.pieces(others) & ~b.pieces(PAWN))) add(KeyPiece::SHUTS, x, lsb(hits));
            else if (count_of(more) >= 3) add(KeyPiece::SHUTS, x, NO_SQUARE);
        }
    if (found.kind == KeyPiece::KEY_PAWN) {
        for (Bitboard p = passed_pawns(found.without, profits) & ~passed_pawns(b, profits); p;)
            if (const Square x = pop_lsb(p); relative_rank(profits, x) >= 3) add(KeyPiece::STOPS, x, NO_SQUARE);
    }
    return all;
}
}  // namespace

int usual_worth(PieceType t) {
    switch (t) {
        case PAWN: return 98;
        case KNIGHT: return 339;
        case BISHOP: return 376;
        case ROOK: return 507;
        default: return 1056;
    }
}

KeyWords key_words(const Board& b, const KeyPiece& k, const std::vector<Move>& line) {
    KeyWords w;
    const Color us = b.side_to_move(), c = color_of(b.piece_on(k.square));
    const std::string whose = k.own ? "Your" : name_of(c) + "'s", they = name_of(opposite(us)), at = piece_on_text(b, k.square);
    const auto theirs = [&](Square s) { return (color_of(b.piece_on(s)) == us ? "your " : "the ") + piece_on_text(b, s); };
    w.squares = square_bb(k.square) | (k.piece == NO_SQUARE ? 0 : square_bb(k.piece));
    if (k.kind == KeyPiece::PASSENGER) {
        w.name = whose + " idle " + at, w.good = !k.own;
        const int n = count_of(safe_squares(b, k.square));
        w.text = std::string(n == 0 ? "it has no safe square to go to" : n == 1 ? "it has only one safe square to go to" : "it has only two safe squares to go to") + ": " + (k.own ? "you're" : they + " is") + " almost playing without it.";
    } else {
        const Square king = b.king_square(k.kind == KeyPiece::KEY_PAWN ? c : opposite(c));
        const std::string x = k.piece == NO_SQUARE ? "" : theirs(k.piece);
        switch (k.why) {
            case KeyPiece::STANDS_THERE: w.text = "it stands where " + x + " would like to go"; break;
            case KeyPiece::BLOCKS: w.text = "it keeps " + x + " from " + (b.piece_on(k.about) != NO_PIECE ? "taking " + theirs(k.about) : "going to " + square_to_string(k.about)); break;
            case KeyPiece::KEEPS_OUT: w.text = "it keeps " + x + " out of " + square_to_string(k.about); break;
            case KeyPiece::PROTECTS: w.text = "it protects " + theirs(k.about) + " from " + x; break;
            case KeyPiece::SHUTS:
                w.text = k.about != NO_SQUARE && (king_attacks(king) & square_bb(k.about))
                             ? "it keeps " + x + " from aiming at " + square_to_string(k.about) + ", right next to " + (color_of(b.piece_on(king)) == us ? "your" : they + "'s") + " king"
                       : k.about == king ? "it's all that stands between " + x + " and " + (color_of(b.piece_on(king)) == us ? "your" : they + "'s") + " king"
                       : k.kind == KeyPiece::IN_THE_WAY ? "it shuts " + x + " in"
                       : "it shuts " + x + " out" + (k.about != NO_SQUARE ? ": behind it is " + theirs(k.about) : "");
                break;
            case KeyPiece::TAKES_SQUARE: if (const auto clamp = king_clamp(b, k.square)) w.text = clamp_text(b, *clamp); else return {}; break;
            case KeyPiece::STOPS: w.text = "without it, " + x + " would be a passed pawn"; break;
            default: return {};
        }
        if (k.kind == KeyPiece::KEY_PAWN) {
            w.name = whose + " key " + at, w.good = k.own;
            if (k.why == KeyPiece::TAKES_SQUARE) {
                // What it would be without it says more than a number.
                const int now = state_of(k.now), then = state_of(k.then_);
                w.squares |= square_bb(k.about);
                w.text += ". Without that pawn " + (now == then ? std::string(k.own ? "you'd have much less" : they + " would have much less")
                                                    : then == 0 ? std::string("it would be about equal") : then > 0 ? "you'd " + std::string(now > then ? "only be " : "be ") + state_text(then)
                                                    : they + " would " + std::string(now < then ? "only be " : "be ") + state_text(-then)) + ".";
            }
            else w.text += k.worth >= 450 ? ". It's worth about a knight here." : k.worth >= 300 ? ". It's worth over two pawns here." : ". It's worth about two pawns here.";
        } else {
            w.name = whose + " own " + at + (k.own ? " is in your way" : " is in the way"), w.good = !k.own;
            if (k.own) w.name = "Your " + at + " is in your own way";
            w.text += k.own ? ". You'd be better off without it." : ". Don't take it.";
        }
    }
    // What the line does about it.
    if (k.why == KeyPiece::TAKES_SQUARE && k.own) {
        Board at = b;
        for (std::size_t i = 0; i < line.size() && i < 5; at.make_move(line[i++])) {
            if (i % 2) continue;
            const std::string does = type_of(at.piece_on(line[i].from())) == PAWN ? "" : clamp_move(at, line[i], &w.squares);
            if (does.empty()) continue;
            w.used = true, w.does = does, w.by = int(i);
            break;
        }
        return w;
    }
    Board now = b;
    Square s = k.square;  // (where it stands by then)
    for (std::size_t i = 0; i < line.size() && i < 4; ++i) {
        const Move m = line[i];
        const bool mine = i % 2 == 0, takes = m.to() == s && m.is_capture(), moves = m.from() == s;
        const Bitboard before = attacks_of(now, us) & square_bb(s);
        now.make_move(m);
        const bool hits = mine && !k.own && !takes && !before && (piece_attacks(now.piece_on(m.to()), m.to(), now.occupied()) & square_bb(s));
        // (An idle piece that is attacked is no longer idle; and nobody wants to
        // take what is in their way.)
        const bool counts = moves || takes || (hits && k.kind == KeyPiece::KEY_PAWN);
        w.used = w.used || counts;
        if (i == 0 && counts && !(k.kind == KeyPiece::KEY_PAWN && k.own) && !(k.kind == KeyPiece::IN_THE_WAY && !k.own))
            w.does = takes ? "takes it" : hits ? "attacks it" : k.kind == KeyPiece::IN_THE_WAY ? "gets it out of the way" : "brings it into the game";
        if (takes) break;
        if (moves) s = m.to();
    }
    return w;
}

KeyFinder::KeyFinder(const Board& b) : start(b), wanted(b) {
    try { study(); finished = true; } catch (const Missing&) {}
}
const PlanLine& KeyFinder::ask(const Board& at, int nodes) {
    const auto known = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = at, size = nodes;
    throw Missing();
}
void KeyFinder::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.fen() + "|" + std::to_string(size)] = lines.empty() ? PlanLine() : lines[0];
    try { study(); finished = true; } catch (const Missing&) {}
}
void KeyFinder::study() {
    found.clear();
    if (is_over(start) || start.in_check()) return;
    const LineScore now = ask(start, LOOK).score;
    const auto clamps = {king_clamp_of(start, WHITE), king_clamp_of(start, BLACK)};
    if (now.mateIn || std::abs(now.cp) > LOST) return;
    const Color us = start.side_to_move();
    // What its side loses with it.
    const auto lost = [&](const Board& o, Color c, int nodes) {
        const LineScore then = ask(o, nodes).score, before = ask(start, nodes).score;
        const int cp = then.mateIn ? (then.mateIn > 0 ? 3000 : -3000) : then.cp;
        return (c == us ? 1 : -1) * (before.cp - cp);
    };
    // First a pawn next to their king: what is it worth with the queens, and without?
    Bitboard atKing = 0;
    for (const auto& clamp : clamps) {
        if (!clamp || !clamp->mate) continue;
        const Color c = color_of(start.piece_on(clamp->pawn));
        KeyPiece k;
        k.square = clamp->pawn, k.own = c == us, k.why = KeyPiece::TAKES_SQUARE, k.about = clamp->takes;
        const auto o = without(start, square_bb(k.square)), off = without(start, start.pieces(QUEEN)), both = without(start, start.pieces(QUEEN) | square_bb(k.square));
        if (!o || !off || !both) continue;
        k.without = *o, k.worth = lost(*o, c, SURE);
        if (k.worth < AT_KING || k.worth > TACTIC) continue;
        const auto cp = [](const LineScore& v) { return v.mateIn ? (v.mateIn > 0 ? 3000 : -3000) : v.cp; };
        k.alone = (c == us ? 1 : -1) * (cp(ask(*off, TEST).score) - cp(ask(*both, TEST).score));
        if (k.alone > PROVES_KING * k.worth) continue;
        k.now = ask(start, SURE).score, k.then_ = ask(k.without, SURE).score;
        found.push_back(k), atKing |= square_bb(k.square);
    }
    if (std::abs(now.cp) > 300) return;  // (decided: any other pawn more or less says nothing)
    std::vector<KeyPiece> all;
    for (const Color c : {us, opposite(us)}) {
        // Pawns: the most important one, and one that is only in the way.
        std::vector<KeyPiece> pawns;
        for (Bitboard p = start.pieces(c, PAWN) & ~atKing; p;) {
            KeyPiece k;
            k.square = pop_lsb(p), k.own = c == us;
            const auto o = without(start, square_bb(k.square));
            if (!o) continue;
            k.without = *o, k.worth = lost(*o, c, LOOK);
            pawns.push_back(k);
        }
        const auto more = [](const KeyPiece& x, const KeyPiece& y) { return x.worth > y.worth; };
        std::sort(pawns.begin(), pawns.end(), more);
        if (!pawns.empty()) {
            KeyPiece k = pawns[0];
            if (k.worth >= KEY - 30 && !hangs(start, k.without)) k.kind = KeyPiece::KEY_PAWN, all.push_back(k);
            k = pawns.back();
            if (k.worth <= WAY + 15 && !hangs(start, k.without)) k.kind = KeyPiece::IN_THE_WAY, all.push_back(k);
        }
        // Pieces: the one that does least.
        const Bitboard loose = loose_pieces(start, c);
        KeyPiece lazy;
        double least = LAZY + 0.15;
        for (Bitboard p = start.pieces(c) & ~start.pieces(PAWN) & ~start.pieces(KING) & ~loose; p;) {
            KeyPiece k;
            k.square = pop_lsb(p), k.own = c == us, k.kind = KeyPiece::PASSENGER;
            const auto o = without(start, square_bb(k.square));
            if (!o) continue;
            k.without = *o, k.worth = lost(*o, c, LOOK);
            const double share = double(k.worth) / usual_worth(type_of(start.piece_on(k.square)));
            if (share < least) least = share, lazy = k;
        }
        if (lazy.square != NO_SQUARE) all.push_back(lazy);
    }
    // And the long look.
    for (KeyPiece& k : all) {
        const Color c = color_of(start.piece_on(k.square));
        k.worth = lost(k.without, c, SURE);
        if (k.kind == KeyPiece::KEY_PAWN && (k.worth < (k.own ? OWN : KEY) || k.worth > TACTIC)) continue;
        if (k.kind == KeyPiece::IN_THE_WAY && (k.worth > WAY || k.worth < -TACTIC / 2)) continue;
        if (k.kind == KeyPiece::PASSENGER) {
            if (k.worth > LAZY * usual_worth(type_of(start.piece_on(k.square))) || k.worth < -TACTIC / 2) continue;
            if (count_of(safe_squares(start, k.square)) > 2) continue;
            k.why = KeyPiece::SHUT_IN;
            found.push_back(k);
            continue;
        }
        // What becomes strong without it: for the others, or for its own side if
        // it was only in the way.
        const std::vector<Move>& line = ask(k.without, SURE).moves;
        if (!line.empty() && (k.without.side_to_move() != c) == (k.kind == KeyPiece::KEY_PAWN)) k.then = line[0];
        // The first reason that passes the test.
        bool proven = false;
        for (const KeyPiece& r : reasons(start, k)) {
            k = r;
            const auto o = without(start, square_bb(r.piece)), both = without(start, square_bb(r.piece) | square_bb(r.square));
            if (!o || !both) continue;
            const LineScore x = ask(*o, TEST).score, y = ask(*both, TEST).score;
            const auto cp = [](const LineScore& v) { return v.mateIn ? (v.mateIn > 0 ? 3000 : -3000) : v.cp; };
            k.alone = (c == us ? 1 : -1) * (cp(x) - cp(y));
            if (k.kind == KeyPiece::KEY_PAWN ? k.alone <= PROVES * k.worth : k.alone >= PROVES_WAY * k.worth) { proven = true; break; }
        }
        if (!proven) continue;
        found.push_back(k);
    }
}
