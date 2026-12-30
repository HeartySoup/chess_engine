#include "patterns.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
int count_of(Bitboard b) { return std::popcount(b); }
Bitboard ranks_of(Color c, int first, int last) {
    Bitboard b = 0;
    for (int r = first; r <= last; ++r) b |= 0xFFULL << (8 * (c == WHITE ? r : 7 - r));
    return b;
}
Bitboard wing_squares(int w) { return w == 0 ? file_bb(0) | file_bb(1) | file_bb(2) : w == 1 ? file_bb(3) | file_bb(4) : file_bb(5) | file_bb(6) | file_bb(7); }
const char* wing_text(int w) { return w == 0 ? "queenside" : w == 1 ? "center" : "kingside"; }
std::string number(int n) {
    constexpr const char* WORDS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight"};
    return n >= 0 && n <= 8 ? WORDS[n] : std::to_string(n);
}
Bitboard hits(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
Bitboard men_of(const Board& b, Color c) { return b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); }
}  // namespace

const char* use_name(PatternUse::How h) {
    constexpr const char* NAMES[] = {"wing pawn", "break", "to center", "frees", "leaves", "out", "shuts", "enters", "aims", "out of reach", "in its way", "opens", "hits", "untangles", "trades"};
    static_assert(std::size(NAMES) == PatternUse::COUNT);
    return NAMES[h];
}
const char* pattern_name(Pattern::Kind k) {
    constexpr const char* NAMES[] = {"Locked center", "Open center", "Room", "Wing", "Own color", "Bishop color", "Their bishop", "Weak color", "Space"};
    static_assert(std::size(NAMES) == Pattern::COUNT);
    return NAMES[k];
}

Lines lines_of(const Board& b) {
    const Bitboard white = b.pieces(WHITE, PAWN), black = b.pieces(BLACK, PAWN);
    const int pawns = count_of(white | black), locked = count_of((white << 8) & black & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)));
    return pawns >= 15 || locked >= 2 ? Lines::CLOSED : pawns <= 12 && !locked ? Lines::OPEN : Lines::BETWEEN;
}

Bitboard aimed_at(const Board& b, Color c) {
    const Bitboard ring = king_attacks(b.king_square(c)) | square_bb(b.king_square(c));
    Bitboard all = 0;
    for (Bitboard p = men_of(b, opposite(c)); p;) { const Square s = pop_lsb(p); if (hits(b, s) & ring) all |= square_bb(s); }
    return all;
}

Reach reach_of(const Board& b, Color c) {
    Reach r;
    const Bitboard safe = ~pawn_attacks_of(b, opposite(c));
    for (Bitboard p = men_of(b, c); p;) {
        const Square s = pop_lsb(p);
        const Bitboard h = hits(b, s) & safe;
        r.all += count_of(h & ~b.pieces(c));
        for (int w = 0; w < 3; ++w) {
            const int n = count_of(h & wing_squares(w) & ranks_of(c, 3, 7));
            r.squares[w] += n, r.pieces[w] += n > 0;
        }
    }
    return r;
}

std::vector<Pattern> patterns_of(const Board& b) {
    std::vector<Pattern> all;
    const Bitboard white = b.pieces(WHITE, PAWN), black = b.pieces(BLACK, PAWN);
    const auto add = [&](Pattern::Kind kind, Color good, double strength, std::string name, std::string detail, Bitboard squares) -> Pattern& {
        Pattern p{kind, good};
        p.strength = strength, p.name = std::move(name), p.detail = std::move(detail), p.squares = squares;
        all.push_back(std::move(p));
        return all.back();
    };

    // The center: locked, or open?
    const Bitboard rams = (white << 8) & black, locked = rams & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5));
    const Bitboard middle = file_bb(3) | file_bb(4);
    if (count_of(locked) >= 2 && (locked & middle)) {
        Pattern& p = add(Pattern::LOCKED, b.side_to_move(), count_of(locked) - 1.0, "The center is locked", "White's pawns on " + squares_text(locked >> 8) + " and Black's on " + squares_text(locked) + " stand head to head", locked | (locked >> 8));
        p.both = true, p.wing = 1;
    } else if (!((white | black) & middle) && b.game_phase() >= 8) {
        Pattern& p = add(Pattern::OPEN, b.side_to_move(), 1, "The center is wide open", "no pawns are left on the d- and e-file", 0);
        p.both = true, p.wing = 1;
    }

    const Reach reach[COLOR_NB] = {reach_of(b, WHITE), reach_of(b, BLACK)};
    for (const Color c : {WHITE, BLACK}) {
        const Color them = opposite(c);
        const std::string we = name_of(c), they = name_of(them);
        const Bitboard own = b.pieces(c, PAWN), foe = b.pieces(them, PAWN);

        // Room: who can go to many more squares? And which piece of theirs suffers most?
        const Reach &us = reach[c], &other = reach[them];
        if (us.all >= other.all + 12 && us.all * 2 >= other.all * 3 && count_of(men_of(b, c)) <= count_of(men_of(b, them))) {
            Square worst = NO_SQUARE;
            int least = 99;
            for (Bitboard p = men_of(b, them); p;) {
                const Square s = pop_lsb(p);
                // (A rook in its corner has no squares in any opening.)
                if (type_of(b.piece_on(s)) == ROOK && relative_rank(them, s) == 0 && b.game_phase() >= 16) continue;
                const int n = count_of(hits(b, s) & ~b.pieces(them) & ~pawn_attacks_of(b, c));
                if (n < least) least = n, worst = s;
            }
            std::string detail = std::to_string(us.all) + " squares to go to, " + they + "'s have " + std::to_string(other.all);
            if (worst != NO_SQUARE && least <= 1) detail += ", and the " + piece_on_text(b, worst) + (least ? " only one" : " none at all");
            add(Pattern::ROOM, c, us.all / double(std::max(1, other.all)) / 1.5, we + "'s pieces have much more room", detail, worst != NO_SQUARE && least <= 1 ? square_bb(worst) : 0);
        }

        // Where the king stands: who has more pieces there?
        const Square king = b.king_square(them);
        const int side = file_of(king) >= 5 ? 2 : file_of(king) <= 2 ? 0 : 1;
        if (side != 1 && b.pieces(c, QUEEN)) {
            const Bitboard zone = wing_squares(side) & ranks_of(c, 4, 7);
            Bitboard attack = 0, defence = 0;
            for (Bitboard p = men_of(b, c); p;) { const Square s = pop_lsb(p); if (count_of(hits(b, s) & zone) >= 2) attack |= square_bb(s); }
            for (Bitboard p = men_of(b, them); p;) { const Square s = pop_lsb(p); if (count_of((hits(b, s) | square_bb(s)) & zone) >= 2) defence |= square_bb(s); }
            if (count_of(attack) >= 3 && count_of(attack) >= count_of(defence) + 2) {
                Pattern& p = add(Pattern::WING, c, (count_of(attack) - count_of(defence)) / 2.0, we + " has more pieces on the " + wing_text(side), number(count_of(attack)) + " look at " + they + "'s king there, " + (defence ? "only " + number(count_of(defence)) + (count_of(defence) == 1 ? " defends" : " defend") : "nothing defends"), attack);
                p.wing = side;
            }
        }

        // The only bishop, and the own pawns on its color.
        const Bitboard bishops = b.pieces(c, BISHOP);
        if (count_of(bishops) == 1) {
            const Bitboard color = bishops & LIGHT ? LIGHT : ~LIGHT;
            const Bitboard same = own & color & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)), stuck = same & (c == WHITE ? (white | black) >> 8 : (white | black) << 8);
            const Square s = lsb(bishops);
            // Shut in: own pawns stand in its way forward, and it doesn't get past them.
            const Bitboard way = bishop_attacks(s, b.occupied()), forward = ranks_of(c, relative_rank(c, s) + 1, 7);
            if (count_of(same) >= 3 && stuck && (way & same & forward) && count_of(way & forward & ~b.pieces(c)) <= 2 && !(way & ~b.pieces(c) & ranks_of(c, 4, 7))) {
                Pattern& p = add(Pattern::OWN_COLOR, them, count_of(same) - 2 + count_of(stuck) / 2.0, we + "'s bishop on " + square_to_string(s) + " is shut in", "its own pawns on " + squares_text(same) + " stand on " + (color == LIGHT ? "light" : "dark") + " squares, too", bishops | same);
                p.color = color;
            } else if (count_of(same) >= 2) {
                const std::string shade = color == LIGHT ? "light" : "dark";
                Pattern& p = add(Pattern::BISHOP_COLOR, c, 0.5, we + "'s only bishop is the " + shade + "-squared one", "the pawns on " + squares_text(same) + " share its color", bishops | same);
                p.color = color;
            }
        }
        // Half of the board is out of its reach.
        if (count_of(bishops) == 1 && b.game_phase() >= 6) {
            const Bitboard color = bishops & LIGHT ? LIGHT : ~LIGHT;
            const std::string shade = color == LIGHT ? "light" : "dark";
            Pattern& p = add(Pattern::THEIR_BISHOP, them, 0.4, we + "'s only bishop is the " + shade + "-squared one", std::string("it can never attack anything on a ") + (color == LIGHT ? "dark" : "light") + " square", bishops);
            p.color = color;
        }
        // A color that was given up: no pawn guards it, and the bishop for it is gone.
        for (const Bitboard color : {LIGHT, ~LIGHT}) {
            if ((bishops & color) || b.game_phase() < 8) continue;  // (few pieces left: nobody to use it)
            const Bitboard weak = holes(b, c) & color, rest = holes(b, c) & ~color;
            const Bitboard use = b.pieces(them) & (b.pieces(BISHOP) & color);
            if (count_of(weak) < 3 || count_of(weak) < count_of(rest) + 2 || !(use || b.pieces(them, QUEEN))) continue;
            const std::string shade = color == LIGHT ? "light" : "dark";
            Pattern& p = add(Pattern::WEAK_COLOR, them, (count_of(weak) - 2) * (use ? 1.0 : 0.6), we + "'s " + shade + " squares are weak", "no pawn can guard " + squares_text(weak) + " any more, and the " + shade + "-squared bishop is gone", weak);
            p.color = color;
        }
        // Pawns far up on one wing.
        for (const int w : {0, 2}) {
            const Bitboard up = own & wing_squares(w) & ranks_of(c, 3, 5) & ~passed_pawns(b, c), against = foe & wing_squares(w) & ranks_of(them, 3, 5);
            if (count_of(up) < 2 || against || b.game_phase() < 10) continue;
            Pattern& p = add(Pattern::SPACE, c, count_of(up) - 1.0, we + " has space on the " + wing_text(w), "the pawns on " + squares_text(up) + " take squares away there", up);
            p.wing = w;
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const Pattern& a, const Pattern& b) { return a.strength > b.strength; });
    return all;
}

std::vector<Move> breaks_of(const Board& b, Color c) {
    std::vector<Move> all;
    const int up = c == WHITE ? 8 : -8;
    const Bitboard theirs = b.pieces(opposite(c), PAWN), center = file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5);
    for (Bitboard p = b.pieces(c, PAWN); p;) {
        const Square s = pop_lsb(p);
        if (pawn_attacks(c, s) & theirs) continue;  // (it can take already)
        Square to = s;
        for (int step = 0; step < 2; ++step) {
            if (relative_rank(c, to) >= 6) break;
            to = Square(int(to) + up);
            if (b.piece_on(to) != NO_PIECE) break;
            if (pawn_attacks(c, to) & theirs & center) { all.push_back(Move(s, to)); break; }
        }
    }
    return all;
}

std::optional<PatternUse> use_of(const Board& start, const std::vector<Move>& line, const Pattern& p) {
    const Color us = start.side_to_move(), them = opposite(us);
    const std::string they = name_of(them), we = name_of(us);
    const bool ours = p.good == us;
    Board b = start;
    for (std::size_t i = 0; i < line.size() && i < 3; ++i) {
        const Move m = line[i];
        if (i % 2) { b.make_move(m); continue; }
        Board after = b;
        after.make_move(m);
        const Square from = m.from(), to = m.to();
        const PieceType type = type_of(b.piece_on(from));
        const Bitboard at = square_bb(to), theirs = b.pieces(them, PAWN);
        const int wing = file_of(to) <= 2 ? 0 : file_of(to) <= 4 ? 1 : 2;
        const bool piece = type != PAWN && type != KING, quiet = !m.is_capture() && !m.is_promotion();
        const Bitboard attacks = type == PAWN ? pawn_attacks(us, to) : piece_attacks(after.piece_on(to), to, after.occupied());
        PatternUse u;
        u.when = int(i);
        // A pawn that attacks something, or runs to the last rank, isn't played for the color it stands on.
        const bool plain = type == PAWN && quiet && !(attacks & after.pieces(them)) && !(passed_pawns(b, us) & square_bb(from));
        const auto found = [&](PatternUse::How how, std::string text) { u.how = how, u.text = std::move(text); return u; };
        switch (p.kind) {
            case Pattern::LOCKED: {
                if (type != PAWN || !quiet) break;
                if (attacks & p.squares & theirs) return found(PatternUse::BREAK, "attacks the pawn on " + square_to_string(lsb(attacks & p.squares & theirs)) + ", and that's how a locked center gets opened");
                if (wing == 1 || relative_rank(us, to) < 3) break;
                const std::vector<Move> breaks = breaks_of(after, them);
                std::string why = they + " has no pawn that could open the center in return";
                if (!breaks.empty()) {
                    std::vector<std::string> names;
                    for (std::size_t k = 0; k < breaks.size() && k < 2; ++k) names.push_back(square_to_string(breaks[k].from()) + "-" + square_to_string(breaks[k].to()));
                    if (breaks.size() > 2) break;  // it isn't that locked
                    why = "the only way for " + they + " to open the center in return is " + (names.size() == 2 ? names[0] + " or " + names[1] : names[0]);
                }
                return found(PatternUse::WING_PAWN, std::string("goes forward on the ") + wing_text(wing) + ", and there's time for that: " + why);
            }
            case Pattern::OPEN:
                if (piece && quiet && wing == 1 && file_of(from) != file_of(to) && (type == ROOK || (relative_rank(us, to) >= 3 && !(pawn_attacks_of(after, them) & at))))
                    return found(PatternUse::TO_CENTER, type == ROOK ? "puts the rook on the open " + file_text(file_of(to)) : "puts the " + std::string(word_of(type)) + " in the middle of the board, where no pawn can chase it away");
                break;
            case Pattern::OWN_COLOR: {
                const Square bishop = lsb(p.squares & start.pieces(BISHOP));
                if (ours) {  // it's theirs that is shut in
                    if (type == PAWN && quiet && b.piece_on(bishop) != NO_PIECE && (theirs & p.color & square_bb(Square(int(to) + (us == WHITE ? 8 : -8))) & p.squares)) return found(PatternUse::SHUTS, "stops the pawn on " + square_to_string(Square(int(to) + (us == WHITE ? 8 : -8))) + ", so it has to stay on the bishop's color");
                    break;
                }
                if (b.piece_on(bishop) == NO_PIECE || type_of(b.piece_on(bishop)) != BISHOP) break;
                if (from == bishop) {
                    const bool past = count_of(bishop_attacks(to, after.occupied()) & ~after.pieces(us) & ranks_of(us, 4, 7)) >= 2 || relative_rank(us, to) >= 4;
                    if (past && quiet) return found(PatternUse::OUTSIDE, "gets that bishop out past its own pawns");
                    break;
                }
                const int before = count_of(bishop_attacks(bishop, b.occupied()) & ~b.pieces(us)), now = count_of(bishop_attacks(bishop, after.occupied()) & ~after.pieces(us));
                if (type == PAWN && now >= before + 2) return found(PatternUse::FREES, "makes way for that bishop: it can go to " + number(now) + " squares now, not " + number(before));
                if (plain && (square_bb(from) & p.color) && !(at & p.color)) return found(PatternUse::LEAVES, std::string("takes at least one pawn off the ") + (p.color == LIGHT ? "light" : "dark") + " squares");
                break;
            }
            case Pattern::BISHOP_COLOR:
                if (ours && plain && (square_bb(from) & p.color) && !(at & p.color) && (b.pieces(us, BISHOP) & p.color))
                    return found(PatternUse::LEAVES, std::string("puts the pawn on a ") + (p.color == LIGHT ? "dark" : "light") + " square, out of the bishop's way: the pawns guard one color, the bishop the other");
                break;
            case Pattern::THEIR_BISHOP: {
                const Square bishop = lsb(p.squares);
                if (!ours || !quiet || b.piece_on(bishop) == NO_PIECE || type_of(b.piece_on(bishop)) != BISHOP) break;
                if (type == KNIGHT && !(at & p.color) && relative_rank(us, to) >= 3 && !(pawn_attacks_of(after, them) & at))
                    return found(PatternUse::OUT_OF_REACH, "puts the knight on " + square_to_string(to) + ", where that bishop can never attack it");
                const int before = count_of(bishop_attacks(bishop, b.occupied())), now = count_of(bishop_attacks(bishop, after.occupied()));
                if (type == PAWN && (at & p.color) && (bishop_attacks(bishop, b.occupied()) & at) && now <= before - 2 && (after.attackers_to(to) & after.pieces(us)))
                    return found(PatternUse::IN_ITS_WAY, "closes the diagonal of the bishop on " + square_to_string(bishop));
                break;
            }
            case Pattern::WEAK_COLOR:
                if (!ours || !piece || !quiet) break;
                if (at & p.squares) return found(PatternUse::ENTERS, "goes to one of them, and no pawn can chase it away from " + square_to_string(to));
                {
                    const Bitboard was = piece_attacks(b.piece_on(from), from, b.occupied()) & p.squares, now = attacks & p.squares;
                    if (type != ROOK && count_of(now) >= 2 && count_of(now) >= count_of(was) + 2) return found(PatternUse::AIMS, "looks at " + squares_text(now));
                }
                break;
            case Pattern::SPACE:
                if (type != PAWN || !quiet) break;
                if (ours) {
                    if (wing != p.wing) break;
                    if (attacks & theirs) return found(PatternUse::OPENS, "attacks the pawn on " + square_to_string(lsb(attacks & theirs)) + ", to open lines where " + we + " has more space");
                } else if (attacks & p.squares) return found(PatternUse::HITS, "attacks the pawn on " + square_to_string(lsb(attacks & p.squares)) + ", before " + they + " gets any further there");
                break;
            case Pattern::ROOM: {
                if (ours || !piece || !quiet) break;
                const int before = count_of(hits(b, from) & ~b.pieces(us) & ~pawn_attacks_of(b, them)), now = count_of(hits(after, to) & ~after.pieces(us) & ~pawn_attacks_of(after, them));
                if (before <= 2 && now >= before + 3) return found(PatternUse::UNTANGLES, "gives the " + std::string(word_of(type)) + " something to do: " + number(now) + " squares instead of " + number(before));
                const Bitboard same = (type == KNIGHT || type == BISHOP ? b.pieces(KNIGHT) | b.pieces(BISHOP) : b.pieces(type)) & b.pieces(them);
                if (after.attackers_to(to) & same) return found(PatternUse::TRADES, "offers a trade: with fewer pieces, the others have more room");
                break;
            }
            default: break;
        }
        b.make_move(m);
    }
    return {};
}
