#include "position_facts.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "eval_values.h"
#include "evaluate.h"
#include "squares.h"
#include "words.h"

namespace {

int count_of(Bitboard b) { return std::popcount(b); }

std::string amount(PieceType t, int n) {
    if (n == 1) return std::string("a ") + word_of(t);
    constexpr const char* NUMBERS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight"};
    return std::string(NUMBERS[std::min(n, 8)]) + " " + word_of(t) + "s";
}

// The squares a piece can go to without being taken by a pawn: as the
// evaluation counts them.
int room_of(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    return count_of(piece_attacks(p, s, b.occupied()) & ~b.pieces(color_of(p)) & ~pawn_attacks_of(b, opposite(color_of(p))));
}

struct Finder {
    const Board& b;
    EvalDetails eval;
    std::vector<PositionFact> found;

    void add(PositionFact::Kind kind, Color good, double weight, std::string text, Bitboard squares) {
        found.push_back({kind, good, weight, std::move(text), squares});
    }
    // How much more of a term one side has than the other.
    double lead(EvalTerm t, Color c) const {
        return taper(eval.terms[t][c], eval.phase) - taper(eval.terms[t][opposite(c)], eval.phase);
    }

    void material() {
        std::vector<std::string> more[COLOR_NB];
        int value = 0;  // White's lead
        constexpr int VALUE[] = {100, 300, 310, 500, 900};
        for (PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT, PAWN}) {
            const int n = count_of(b.pieces(WHITE, t)) - count_of(b.pieces(BLACK, t));
            value += n * VALUE[t];
            if (n) more[n > 0 ? WHITE : BLACK].push_back(amount(t, std::abs(n)));
        }
        if (more[WHITE].empty() && more[BLACK].empty()) return;
        if (std::abs(value) < 50) return;  // a bishop for a knight: as good as even
        const Color up = value > 0 ? WHITE : BLACK;
        std::string text = name_of(up);
        if (more[opposite(up)].empty()) {
            const bool onePawn = std::abs(value) == 100;
            text += onePawn ? " is a pawn up" : " is " + listed(more[up]) + " up";
        } else {
            text += " has " + listed(more[up]) + " for " + listed(more[opposite(up)]);
        }
        add(PositionFact::MATERIAL, up, std::abs(value), text, 0);
    }

    void pawns(Color c) {
        const Color them = opposite(c);
        for (Bitboard p = passed_pawns(b, c); p;) {
            const Square s = pop_lsb(p);
            const int rank = relative_rank(c, s);
            const double weight = taper(EVAL_VALUES.passedPawn[rank], eval.phase);
            const bool guarded = (pawn_attacks(them, s) & b.pieces(c, PAWN)) != 0;
            const Square next = Square(s + (c == WHITE ? 8 : -8));
            const bool stopped = (b.pieces(them) & square_bb(next)) != 0;
            std::string text = name_of(c) + " has a passed pawn on " + square_to_string(s);
            if (guarded) text += ", protected by another pawn";
            if (stopped) text += std::string(guarded ? ", but " : ", but ") + "a " + word_of(type_of(b.piece_on(next))) + " stands in its way";
            else if (rank >= 5) text += ", close to becoming a queen";
            add(PositionFact::PASSED_PAWN, c, std::max(10.0, weight) + (guarded ? 15 : 0) - (stopped ? 15 : 0), text, square_bb(s));
        }
        // The pawns that need pieces to look after them. Good for the others.
        const Bitboard weak = weak_pawns(b, c) & ~passed_pawns(b, c);
        const bool heavy = (b.pieces(them, ROOK) | b.pieces(them, QUEEN)) != 0;
        Bitboard told = 0, open = 0;
        double weight = 0;
        for (Bitboard p = weak; p;) {
            const Square s = pop_lsb(p);
            const bool onOpen = heavy && (file_bb(file_of(s)) & ahead_of(c, s) & b.occupied() & (b.pieces(PAWN))) == 0;
            const int attackers = count_of(b.attackers_to(s) & b.pieces(them));
            const double w = 8 + (onOpen ? 10 : 0) + 6 * attackers;
            if (w < 14) continue;
            told |= square_bb(s);
            if (onOpen) open |= square_bb(s);
            weight += w;
        }
        if (!told) return;
        std::string text = name_of(c) + "'s pawn" + (count_of(told) > 1 ? "s on " : " on ") + squares_text(told) + (count_of(told) > 1 ? " are" : " is") + " weak: no other pawn can protect ";
        text += count_of(told) > 1 ? "them" : "it";
        if (count_of(told) == 1 && open) text += ", and rooks can attack it along the " + file_text(file_of(lsb(told)));
        add(PositionFact::WEAK_PAWNS, them, weight, text, told);
    }

    void kings() {
        for (Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            if (!b.pieces(them, QUEEN) && eval.phase < 14) continue;
            const Square k = b.king_square(c);
            const bool middle = file_of(k) == 3 || file_of(k) == 4;
            const bool canCastle = b.castling_rights() & (c == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
            const Square other = b.king_square(them);
            const bool theirsSafe = (file_of(other) >= 5 || file_of(other) <= 2) && relative_rank(them, other) == 0;
            // Its files without a pawn of its own in front of it.
            Bitboard bare = 0;
            for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f)
                if (!(file_bb(f) & ahead_of(c, k) & b.pieces(c, PAWN))) bare |= file_bb(f);
            int aimed = 0;
            const Bitboard zone = king_attacks(k) | square_bb(k);
            Bitboard who = 0;
            for (Bitboard p = b.pieces(them) & ~b.pieces(them, PAWN) & ~b.pieces(them, KING); p;) {
                const Square s = pop_lsb(p);
                if (piece_attacks(b.piece_on(s), s, b.occupied()) & zone) { ++aimed; who |= square_bb(s); }
            }
            std::vector<std::string> files;
            for (int f = 0; f < 8; ++f) if (bare & file_bb(f)) files.push_back("the " + file_text(f));
            const double term = lead(KING_SAFETY, them);
            if (middle && relative_rank(c, k) == 0 && eval.phase >= 16 && theirsSafe) {
                const Bitboard center = file_bb(3) | file_bb(4);
                const bool open = !(center & ~file_bb(3) & b.pieces(PAWN)) || !(center & ~file_bb(4) & b.pieces(PAWN));
                add(PositionFact::KING, them, 10 + (canCastle ? 0 : 20) + (open ? 20 : 0),  // (nothing to speak of while it can castle and the center is closed)
                    name_of(c) + "'s king is still in the middle" + (canCastle ? "" : " and can't castle any more") + (open ? ", with an open file next to it" : ""), square_bb(k));
            } else if (term >= 20 && (aimed >= 2 || !files.empty())) {
                std::string text = name_of(c) + "'s king is less safe";
                std::vector<std::string> why;
                if (!files.empty()) why.push_back("no pawn covers it on " + listed(files));
                if (aimed >= 2) why.push_back(std::to_string(aimed) + " of " + name_of(them) + "'s pieces aim at it");
                add(PositionFact::KING, them, term, text + ": " + listed(why), square_bb(k) | who);
            }
        }
    }

    void pieces(Color c) {
        const Color them = opposite(c);
        const bool opening = eval.phase >= 20 && b.fullmove_number() <= 14;
        const Bitboard back = c == WHITE ? RANK_1_BB : RANK_8_BB;
        // A piece that can do hardly anything.
        for (Bitboard p = b.pieces(c, KNIGHT) | b.pieces(c, BISHOP) | b.pieces(c, ROOK); p;) {
            const Square s = pop_lsb(p);
            const PieceType t = type_of(b.piece_on(s));
            const int room = room_of(b, s);
            const Bitboard color = (0x55AA55AA55AA55AAULL >> s) & 1 ? 0x55AA55AA55AA55AAULL : ~0x55AA55AA55AA55AAULL;
            // Own pawns on its color that can't move out of the way.
            const Bitboard stuck = b.pieces(c, PAWN) & color & (c == WHITE ? b.pieces(PAWN) >> 8 : b.pieces(PAWN) << 8);
            if (t == BISHOP && room <= 4 && count_of(stuck) >= 2 && !(opening && (square_bb(s) & back))) {
                add(PositionFact::STUCK_PIECE, them, 24, name_of(c) + "'s bishop on " + square_to_string(s) + " is a bad one: " + name_of(c) + "'s own pawns on " +
                    squares_text(stuck) + " are fixed on its color", square_bb(s) | stuck);
            } else if (room <= (t == ROOK ? 1 : 1) && !opening && !(t == ROOK && eval.phase >= 18)) {
                add(PositionFact::STUCK_PIECE, them, 22, name_of(c) + "'s " + piece_on_text(b, s) + " does little: it has " + (room == 0 ? "no safe square to go to" : "only one safe square to go to"), square_bb(s));
            }
            if (t != ROOK && is_outpost(b, c, s) && relative_rank(c, s) >= 4)
                add(PositionFact::OUTPOST, c, t == KNIGHT ? 32 : 22, name_of(c) + "'s " + piece_on_text(b, s) + " stands where no pawn can ever chase it away", square_bb(s));
            if (t == ROOK) {
                const Bitboard file = file_bb(file_of(s));
                const bool open = !(file & b.pieces(PAWN));
                const bool shared = file & (b.pieces(them, ROOK) | b.pieces(them, QUEEN));
                if (relative_rank(c, s) == 6 && (b.pieces(them, PAWN) & (c == WHITE ? RANK_7_BB : RANK_2_BB)))
                    add(PositionFact::SEVENTH_RANK, c, 32, name_of(c) + "'s rook on " + square_to_string(s) + " attacks the pawns from the side", square_bb(s));
                else if (open && !shared)
                    add(PositionFact::OPEN_FILE, c, 22, name_of(c) + "'s rook has the open " + file_text(file_of(s)) + " for itself", square_bb(s));
            }
        }
        // Pawns that take squares from the other side's pieces.
        for (Bitboard p = b.pieces(c, PAWN) & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)) & ~passed_pawns(b, c); p;) {
            const Square s = pop_lsb(p);
            if (relative_rank(c, s) != 4 || !(pawn_attacks(them, s) & b.pieces(c, PAWN))) continue;
            if (eval.phase < 14) continue;
            add(PositionFact::SPACE, c, 20, name_of(c) + "'s pawn on " + square_to_string(s) + " gains space: it keeps " + name_of(them) + "'s pieces out of " + squares_text(pawn_attacks(c, s)), square_bb(s) | pawn_attacks(c, s));
        }
    }

    void both() {
        for (Color c : {WHITE, BLACK}) {
            if (count_of(b.pieces(c, BISHOP)) >= 2 && count_of(b.pieces(opposite(c), BISHOP)) < 2)
                add(PositionFact::BISHOP_PAIR, c, lead(BISHOP_PAIR, c), name_of(c) + " has the two bishops", b.pieces(c, BISHOP));
            // More room for the pieces together.
            const double active = lead(MOBILITY, c);
            int room[COLOR_NB] = {}, out[COLOR_NB] = {};
            for (Color side : {WHITE, BLACK}) {
                for (Bitboard p = b.pieces(side) & ~b.pieces(PAWN) & ~b.pieces(KING); p;) room[side] += room_of(b, pop_lsb(p));
                const Bitboard home = side == WHITE ? RANK_1_BB : RANK_8_BB;
                out[side] = count_of((b.pieces(side, KNIGHT) | b.pieces(side, BISHOP)) & ~home);
                const Square k = b.king_square(side);
                if (relative_rank(side, k) == 0 && (file_of(k) >= 6 || file_of(k) <= 2)) ++out[side];
            }
            const bool opening = eval.phase >= 20 && b.fullmove_number() <= 14;
            if (opening && out[c] >= out[opposite(c)] + 2)
                add(PositionFact::DEVELOPMENT, c, 14.0 * (out[c] - out[opposite(c)]), name_of(c) + " is ahead in development", 0);
            else if (active >= 20 && room[c] >= room[opposite(c)] + 5)
                add(PositionFact::ACTIVITY, c, active, name_of(c) + "'s pieces are more active: together they have " + std::to_string(room[c]) + " squares to go to, " + name_of(opposite(c)) + "'s have " + std::to_string(room[opposite(c)]), 0);
        }
    }
};

}  // namespace

std::vector<PositionFact> position_facts(const Board& b) {
    Finder f{b, evaluate_details(b), {}};
    f.material();
    f.kings();
    f.both();
    for (Color c : {WHITE, BLACK}) { f.pawns(c); f.pieces(c); }
    // Two rooks on one open file say the same thing twice.
    for (std::size_t i = 0; i < f.found.size(); ++i)
        for (std::size_t k = f.found.size(); --k > i;) if (f.found[k].text == f.found[i].text) f.found.erase(f.found.begin() + k);
    std::stable_sort(f.found.begin(), f.found.end(), [](const PositionFact& x, const PositionFact& y) { return x.weight > y.weight; });
    return f.found;
}

std::vector<PositionFact> new_facts(const Board& from, const Board& to) {
    const std::vector<PositionFact> before = position_facts(from);
    std::vector<PositionFact> now = position_facts(to);
    // The same thing on other squares is new too, but not if it only counts for more.
    std::erase_if(now, [&](const PositionFact& f) {
        return std::any_of(before.begin(), before.end(), [&](const PositionFact& o) {
            const bool numbers = f.kind == PositionFact::ACTIVITY || f.kind == PositionFact::KING || f.kind == PositionFact::DEVELOPMENT;
            return o.kind == f.kind && o.good == f.good && (numbers || f.text == o.text || (f.kind == PositionFact::WEAK_PAWNS && !(f.squares & ~o.squares)));
        });
    });
    return now;
}
