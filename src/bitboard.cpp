#include "bitboard.h"

#include <cassert>
#include <format>
#include <iterator>
#include <vector>

// The actual arrays promised by "extern" in bitboard.h. Arrays like these,
// created outside any function, start out filled with zeros.
Bitboard PawnAttacks[COLOR_NB][SQUARE_NB];
Bitboard KnightAttacks[SQUARE_NB];
Bitboard KingAttacks[SQUARE_NB];
Magic BishopMagics[SQUARE_NB];
Magic RookMagics[SQUARE_NB];
Bitboard BetweenBB[SQUARE_NB][SQUARE_NB];
Bitboard LineBB[SQUARE_NB][SQUARE_NB];

namespace {

// The attack tables for sliding pieces. Each square gets its own slice, with
// one entry per way its mask squares can be filled (2^bits entries). Added up
// over all 64 squares, that's 5,248 entries for bishops and 102,400 for
// rooks: about 840 KB in total.
Bitboard BishopTable[5248];
Bitboard RookTable[102400];

// Directions as (files right, ranks up).
constexpr int BISHOP_DIRECTIONS[4][2] = { {1, 1}, {1, -1}, {-1, -1}, {-1, 1} };
constexpr int ROOK_DIRECTIONS[4][2]   = { {0, 1}, {1, 0}, {0, -1}, {-1, 0} };

// Where the random search for magic numbers starts, one seed per rank.
// Any seed finds working magics eventually; these were picked by trying
// seeds 1 to 20,000 and keeping, for each rank, the one that finds them
// fastest. In an optimized build that cut the whole search from about
// 300 ms to about 50 ms.
constexpr std::uint64_t MAGIC_SEEDS[8] = { 728, 10316, 12504, 18793, 12281, 15100, 16645, 255 };

bool on_board(int file, int rank) {
    return file >= 0 && file <= 7 && rank >= 0 && rank <= 7;
}

// The square reached from s by moving df files to the right and dr ranks up,
// as a bitboard. Returns an empty bitboard if that would leave the board.
//
// Working with file and rank separately, instead of just adding to the
// square number, is what stops pieces from "wrapping around" the edge:
// one file right of h4 is off the board, but square number H4 + 1 is A5.
Bitboard step(Square s, int df, int dr) {
    int file = file_of(s) + df;
    int rank = rank_of(s) + dr;
    if (!on_board(file, rank)) return 0;
    return square_bb(make_square(file, rank));
}

// All squares a sliding piece on s sees in one direction (df, dr): keep
// stepping until we leave the board or land on an occupied square. That
// occupied square is included, but nothing behind it.
Bitboard ray(Square s, int df, int dr, Bitboard occupied) {
    Bitboard attacks = 0;
    int file = file_of(s) + df;
    int rank = rank_of(s) + dr;
    while (on_board(file, rank)) {
        Bitboard sq = square_bb(make_square(file, rank));
        attacks |= sq;
        if (sq & occupied) break;  // a piece is in the way: can't see past it
        file += df;
        rank += dr;
    }
    return attacks;
}

// The slow way from part 2: walk all four rays. Now it only runs at startup,
// to work out the answers that get stored in the magic tables.
Bitboard slow_attacks(const int (&directions)[4][2], Square s, Bitboard occupied) {
    Bitboard attacks = 0;
    for (const auto& [df, dr] : directions)
        attacks |= ray(s, df, dr, occupied);
    return attacks;
}

// The squares that can block a slider on s: its rays on an empty board,
// minus the last square of each ray. A piece on that last (edge) square
// changes nothing, because the ray ends there anyway. Leaving the edges out
// makes every table slice 4 to 16 times smaller.
Bitboard blocker_mask(const int (&directions)[4][2], Square s) {
    Bitboard mask = 0;
    for (const auto& [df, dr] : directions) {
        int file = file_of(s) + df;
        int rank = rank_of(s) + dr;
        // Add a square only if there is another square after it in this direction.
        while (on_board(file + df, rank + dr)) {
            mask |= square_bb(make_square(file, rank));
            file += df;
            rank += dr;
        }
    }
    return mask;
}

// A small, fast random number generator ("xorshift64*"). The same seed
// always gives the same sequence of numbers, so the engine finds the same
// magic numbers every run.
class Random {
public:
    explicit Random(std::uint64_t seed) : state(seed) {}

    std::uint64_t next() {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return state * 2685821657736338717ULL;
    }

    // ANDing three random numbers leaves only about 1 bit in 8 set. Numbers
    // with few bits set turn out to be good magics far more often.
    std::uint64_t sparse() { return next() & next() & next(); }

private:
    std::uint64_t state;
};

// Sets up the magic lookup on every square, for one kind of slider.
// ([[maybe_unused]] because tableSize is only used by assert, and Release
// builds remove asserts, which would otherwise cause an "unused" warning.)
void init_magics(Magic magics[], Bitboard* table, [[maybe_unused]] std::size_t tableSize,
                 const int (&directions)[4][2]) {
    std::size_t used = 0;
    std::vector<Bitboard> layouts, answers;
    std::vector<int> claimedIn;

    for (int i = 0; i < SQUARE_NB; ++i) {
        Square s = Square(i);
        Magic& m = magics[s];

        m.mask = blocker_mask(directions, s);
        int bits = std::popcount(m.mask);
        m.shift = 64 - bits;
        m.attacks = table + used;  // this square's slice starts where the last one ended
        std::size_t size = std::size_t{1} << bits;
        used += size;
        assert(used <= tableSize);  // stops a debug build right here if the table is too small

        // 1. List every way the mask squares can be filled ("layouts"), and
        //    work out the attacks for each one the slow way.
        //    The line  subset = (subset - mask) & mask  steps through every
        //    combination of mask squares, like a binary counter whose digits
        //    are spread out over the mask. After the last one it's back to 0.
        layouts.clear();
        answers.clear();
        Bitboard subset = 0;
        do {
            layouts.push_back(subset);
            answers.push_back(slow_attacks(directions, s, subset));
            subset = (subset - m.mask) & m.mask;
        } while (subset != 0);

        // 2. Try random numbers until one sends every layout to a table slot
        //    without a clash. A clash means two layouts with *different*
        //    attacks landing in the same slot. (Two layouts with the same
        //    attacks may share a slot; that's harmless.)
        //    claimedIn[slot] records which attempt last wrote to that slot,
        //    so the slots don't need wiping before each new attempt.
        claimedIn.assign(size, 0);
        Random rng(MAGIC_SEEDS[rank_of(s)]);
        for (int attempt = 1; ; ++attempt) {
            m.magic = rng.sparse();

            // Quick filter: a usable magic moves plenty of mask bits into the
            // top 8 bits of the product. Skip candidates that clearly don't.
            if (std::popcount((m.mask * m.magic) >> 56) < 6) continue;

            bool works = true;
            for (std::size_t k = 0; k < layouts.size() && works; ++k) {
                unsigned slot = m.index(layouts[k]);
                if (claimedIn[slot] != attempt) {
                    claimedIn[slot] = attempt;
                    m.attacks[slot] = answers[k];
                } else if (m.attacks[slot] != answers[k]) {
                    works = false;
                }
            }
            if (works) break;
        }
    }
}

}  // namespace

void init_attack_tables() {
    // Each piece's possible steps, as (files right, ranks up).
    const int knightSteps[8][2] = { {1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2} };
    const int kingSteps[8][2]   = { {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1} };

    for (int i = 0; i < SQUARE_NB; ++i) {
        Square s = Square(i);

        // Pawns capture one square diagonally forward: up for white, down for black.
        PawnAttacks[WHITE][s] = step(s, -1, 1) | step(s, 1, 1);
        PawnAttacks[BLACK][s] = step(s, -1, -1) | step(s, 1, -1);

        // OR together every square the knight / king can step to.
        KnightAttacks[s] = 0;
        for (const auto& [df, dr] : knightSteps)
            KnightAttacks[s] |= step(s, df, dr);

        KingAttacks[s] = 0;
        for (const auto& [df, dr] : kingSteps)
            KingAttacks[s] |= step(s, df, dr);
    }

    // Sliding pieces: find a magic number for every square and fill the tables.
    init_magics(BishopMagics, BishopTable, std::size(BishopTable), BISHOP_DIRECTIONS);
    init_magics(RookMagics, RookTable, std::size(RookTable), ROOK_DIRECTIONS);

    // Lines and in-between squares, built from slider attacks (which must
    // already be set up, so this comes last).
    //   - Two squares are on one line if a rook (or bishop) on one, on an
    //     empty board, attacks the other.
    //   - The whole line: what a rook on a and a rook on b both attack, plus
    //     a and b themselves.
    //   - The squares between: let a rook on a be blocked by b, and a rook on
    //     b be blocked by a. The only squares both still see are the ones in
    //     between.
    for (int i = 0; i < SQUARE_NB; ++i) {
        for (int j = 0; j < SQUARE_NB; ++j) {
            Square a = Square(i), b = Square(j);
            Bitboard ends = square_bb(a) | square_bb(b);
            if (a == b) continue;
            if (rook_attacks(a, 0) & square_bb(b)) {
                LineBB[a][b] = (rook_attacks(a, 0) & rook_attacks(b, 0)) | ends;
                BetweenBB[a][b] = rook_attacks(a, square_bb(b)) & rook_attacks(b, square_bb(a));
            } else if (bishop_attacks(a, 0) & square_bb(b)) {
                LineBB[a][b] = (bishop_attacks(a, 0) & bishop_attacks(b, 0)) | ends;
                BetweenBB[a][b] = bishop_attacks(a, square_bb(b)) & bishop_attacks(b, square_bb(a));
            }
        }
    }
}

std::string bitboard_to_string(Bitboard b) {
    std::string out;
    for (int rank = 7; rank >= 0; --rank) {
        out += char('1' + rank);
        out += ' ';
        for (int file = 0; file < 8; ++file) {
            out += ' ';
            out += (b & square_bb(make_square(file, rank))) ? 'X' : '.';
        }
        out += '\n';
    }
    out += "   a b c d e f g h\n\n";

    out += std::format("hex     : 0x{:016X}\n", b);
    out += "squares :";
    for (Bitboard rest = b; rest; )   // pop_lsb in action: visit each set square
        out += ' ' + square_to_string(pop_lsb(rest));
    out += '\n';
    return out;
}
