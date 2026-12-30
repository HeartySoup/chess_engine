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
std::string number(int n) {
    constexpr const char* WORDS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight"};
    return n >= 0 && n <= 8 ? WORDS[n] : std::to_string(n);
}
Bitboard hits(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
Bitboard men_of(const Board& b, Color c) { return b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); }
}  // namespace

const char* use_name(PatternUse::How h) {
    constexpr const char* NAMES[] = {"wing pawn", "break", "frees", "leaves", "out of reach"};
    static_assert(std::size(NAMES) == PatternUse::COUNT);
    return NAMES[h];
}
const char* pattern_name(Pattern::Kind k) {
    constexpr const char* NAMES[] = {"Locked center", "Own color", "Bishop color", "Their bishop"};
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

std::vector<Pattern> patterns_of(const Board& b) {
    std::vector<Pattern> all;
    const Bitboard white = b.pieces(WHITE, PAWN), black = b.pieces(BLACK, PAWN);
    const auto add = [&](Pattern::Kind kind, Color good, double strength, std::string name, std::string detail, Bitboard squares) -> Pattern& {
        Pattern p{kind, good};
        p.strength = strength, p.name = std::move(name), p.detail = std::move(detail), p.squares = squares;
        all.push_back(std::move(p));
        return all.back();
    };

    // The center: locked?
    const Bitboard rams = (white << 8) & black, locked = rams & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5));
    const Bitboard middle = file_bb(3) | file_bb(4);
    if (count_of(locked) >= 2 && (locked & middle)) {
        Pattern& p = add(Pattern::LOCKED, b.side_to_move(), count_of(locked) - 1.0, "The center is locked", "White's pawns on " + squares_text(locked >> 8) + " and Black's on " + squares_text(locked) + " stand head to head", locked | (locked >> 8));
        p.both = true;
    }

    for (const Color c : {WHITE, BLACK}) {
        const Color them = opposite(c);
        const std::string we = name_of(c), they = name_of(them);
        const Bitboard own = b.pieces(c, PAWN);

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

std::optional<PatternUse> use_of(const Board& b, Move m, const Pattern& p) {
    const Color us = b.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const bool ours = p.good == us;
    const Square from = m.from(), to = m.to();
    const PieceType type = type_of(b.piece_on(from));
    if (m.is_capture() || m.is_promotion() || type == KING) return {};
    Board after = b;
    after.make_move(m);
    const Bitboard at = square_bb(to), theirs = b.pieces(them, PAWN);
    const Bitboard attacks = type == PAWN ? pawn_attacks(us, to) : hits(after, to);
    // A pawn that attacks something, or runs to the last rank, isn't played for the color it stands on.
    const bool plain = type == PAWN && !(attacks & after.pieces(them)) && !(passed_pawns(b, us) & square_bb(from));
    const auto found = [](PatternUse::How how, std::string text) { return PatternUse{how, std::move(text)}; };
    const std::string other = p.color == LIGHT ? "dark" : "light";
    switch (p.kind) {
        case Pattern::LOCKED: {
            if (type != PAWN) break;
            if (const Bitboard hit = attacks & p.squares & theirs) return found(PatternUse::BREAK, "attacks the pawn on " + square_to_string(lsb(hit)) + ", and that's how a locked center gets opened");
            const int file = file_of(to);
            if (file == 3 || file == 4 || relative_rank(us, to) < 3) break;
            const std::vector<Move> breaks = breaks_of(after, them);
            if (breaks.size() > 2) break;  // it isn't that locked
            std::string why = they + " has no pawn that could open the center in return";
            if (!breaks.empty()) {
                why = "the only way for " + they + " to open the center in return is ";
                for (std::size_t k = 0; k < breaks.size(); ++k) why += (k ? " or " : "") + square_to_string(breaks[k].from()) + "-" + square_to_string(breaks[k].to());
            }
            return found(PatternUse::WING_PAWN, std::string("goes forward on the ") + (file < 3 ? "queenside" : "kingside") + ", and there's time for that: " + why);
        }
        case Pattern::OWN_COLOR: {
            const Square bishop = lsb(p.squares & b.pieces(us, BISHOP) & p.color);
            if (ours || type != PAWN) break;  // (ours: it's theirs that is shut in)
            const int before = count_of(hits(b, bishop) & ~b.pieces(us)), now = count_of(hits(after, bishop) & ~after.pieces(us));
            if (now >= before + 2) return found(PatternUse::FREES, "makes way for that bishop: it can go to " + number(now) + " squares now, " + (before ? "not " + number(before) : "before it had none"));
            if (plain && (square_bb(from) & p.color) && !(at & p.color)) return found(PatternUse::LEAVES, "takes at least one pawn off the " + std::string(p.color == LIGHT ? "light" : "dark") + " squares");
            break;
        }
        case Pattern::BISHOP_COLOR:
            if (ours && plain && (square_bb(from) & p.color) && !(at & p.color))
                return found(PatternUse::LEAVES, "puts the pawn on a " + other + " square, out of the bishop's way: the pawns guard one color, the bishop the other");
            break;
        case Pattern::THEIR_BISHOP:
            if (ours && type == KNIGHT && !(at & p.color) && relative_rank(us, to) >= 3 && !(pawn_attacks_of(after, them) & at))
                return found(PatternUse::OUT_OF_REACH, "puts the knight on " + square_to_string(to) + ", where that bishop can never attack it");
            break;
        default: break;
    }
    return {};
}
