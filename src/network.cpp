#include "network.h"

#include <immintrin.h>

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

// The built-in network: src/network.nnue, turned into an array by CMake.
extern const unsigned long long NETWORK_DATA[];
extern const std::size_t NETWORK_SIZE;  // in bytes, 0 if there is none

namespace network {
namespace {

constexpr int INPUTS = 768, BUCKETS = 8;
// The weights are fractions, stored as whole numbers because those are faster:
// 1.0 is 255 in the first layer and 64 in the second. OUT turns the result into centipawns.
constexpr int QA = 255, QB = 64, OUT = 400;

struct alignas(64) Weights {
    std::int16_t input[INPUTS][HIDDEN];
    std::int16_t bias[HIDDEN];
    std::int16_t output[BUCKETS][2 * HIDDEN];
    std::int32_t outputBias[BUCKETS];
};
constexpr std::size_t HEADER = 8;  // "CHN1" and the hidden size
constexpr std::size_t FILE_SIZE = HEADER + 2 * (INPUTS * HIDDEN + HIDDEN + BUCKETS * 2 * HIDDEN) + 4 * BUCKETS;

std::unique_ptr<Weights> read(const char* data, std::size_t size) {
    std::uint32_t hidden = 0;
    if (size != FILE_SIZE || std::memcmp(data, "CHN1", 4) != 0) return nullptr;
    std::memcpy(&hidden, data + 4, 4);
    if (hidden != HIDDEN) return nullptr;
    auto w = std::make_unique<Weights>();
    const char* at = data + HEADER;
    auto take = [&](void* to, std::size_t bytes) { std::memcpy(to, at, bytes); at += bytes; };
    take(w->input, sizeof w->input);
    take(w->bias, sizeof w->bias);
    take(w->output, sizeof w->output);
    take(w->outputBias, sizeof w->outputBias);
    return w;
}

std::unique_ptr<Weights>& current() {
    static std::unique_ptr<Weights> w = read(reinterpret_cast<const char*>(NETWORK_DATA), NETWORK_SIZE);
    return w;
}

// The number of the question "is this piece on this square?", as `view` sees the board.
int input_index(Color view, bool mirrored, Piece p, Square s) {
    const int square = int(s) ^ (view == WHITE ? 0 : 56) ^ (mirrored ? 7 : 0);
    return ((color_of(p) == view ? 0 : 6) + int(type_of(p))) * 64 + square;
}
bool is_mirrored(const Board& b, Color view) { return file_of(b.king_square(view)) > 3; }

// 16 numbers at a time.
constexpr int STEP = 16;
__m256i at(const std::int16_t* p) { return _mm256_load_si256(reinterpret_cast<const __m256i*>(p)); }
void put(std::int16_t* p, __m256i v) { _mm256_store_si256(reinterpret_cast<__m256i*>(p), v); }

// Adds up the rows of every piece on the board.
void from_scratch(const Weights& w, const Board& b, Color view, Accumulator& a) {
    a.mirrored[view] = is_mirrored(b, view);
    std::int16_t* out = a.values[view];
    std::memcpy(out, w.bias, sizeof w.bias);
    for (Bitboard pieces = b.occupied(); pieces;) {
        const Square s = pop_lsb(pieces);
        const std::int16_t* row = w.input[input_index(view, a.mirrored[view], b.piece_on(s), s)];
        for (int i = 0; i < HIDDEN; i += STEP) put(out + i, _mm256_add_epi16(at(out + i), at(row + i)));
    }
    a.known[view] = true;
}

// From the position before to this one: only what the move changed.
void step(const Weights& w, Color view, const Accumulator& before, Accumulator& a) {
    a.mirrored[view] = before.mirrored[view];
    const std::int16_t* in = before.values[view];
    std::int16_t* out = a.values[view];
    const Changes& c = a.changes;
    auto row = [&](const Changes::Item& item) { return w.input[input_index(view, a.mirrored[view], item.piece, item.square)]; };
    if (c.addedCount == 0) {  // a pass
        std::memcpy(out, in, sizeof w.bias);
    } else if (c.addedCount == 1 && c.removedCount == 1) {
        const std::int16_t *plus = row(c.added[0]), *minus = row(c.removed[0]);
        for (int i = 0; i < HIDDEN; i += STEP) put(out + i, _mm256_sub_epi16(_mm256_add_epi16(at(in + i), at(plus + i)), at(minus + i)));
    } else if (c.addedCount == 1) {  // a capture
        const std::int16_t *plus = row(c.added[0]), *minus = row(c.removed[0]), *taken = row(c.removed[1]);
        for (int i = 0; i < HIDDEN; i += STEP)
            put(out + i, _mm256_sub_epi16(_mm256_add_epi16(at(in + i), at(plus + i)), _mm256_add_epi16(at(minus + i), at(taken + i))));
    } else {  // castling
        const std::int16_t *plus = row(c.added[0]), *plus2 = row(c.added[1]), *minus = row(c.removed[0]), *minus2 = row(c.removed[1]);
        for (int i = 0; i < HIDDEN; i += STEP)
            put(out + i, _mm256_sub_epi16(_mm256_add_epi16(at(in + i), _mm256_add_epi16(at(plus + i), at(plus2 + i))),
                                          _mm256_add_epi16(at(minus + i), at(minus2 + i))));
    }
    a.known[view] = true;
}

// Does this move take the view's king across the middle? Then that view is
// mirrored from now on, every row changes, and it has to be added up again.
bool turns(const Changes& c, Color view) {
    for (int i = 0; i < c.removedCount; ++i)
        if (c.removed[i].piece == make_piece(view, KING))
            return (file_of(c.removed[i].square) > 3) != (file_of(c.added[0].square) > 3);
    return false;
}

// Steps 2 and 3 for one view. Each number x, squeezed into 0..QA, counts for
// x * x * weight. (x * weight still fits into 16 bits, as the weights stay under 127.)
std::int32_t add_up(const std::int16_t* values, const std::int16_t* weights) {
    const __m256i zero = _mm256_setzero_si256(), top = _mm256_set1_epi16(QA);
    __m256i sum = zero;
    for (int i = 0; i < HIDDEN; i += STEP) {
        const __m256i x = _mm256_min_epi16(_mm256_max_epi16(at(values + i), zero), top);
        sum = _mm256_add_epi32(sum, _mm256_madd_epi16(_mm256_mullo_epi16(x, at(weights + i)), x));
    }
    const __m128i half = _mm_add_epi32(_mm256_castsi256_si128(sum), _mm256_extracti128_si256(sum, 1));
    const __m128i quarter = _mm_add_epi32(half, _mm_shuffle_epi32(half, 0x4E));
    return _mm_cvtsi128_si32(_mm_add_epi32(quarter, _mm_shuffle_epi32(quarter, 0xB1)));
}

int result(const Weights& w, const Board& b, const Accumulator& a) {
    const Color us = b.side_to_move();
    const int bucket = (std::popcount(b.occupied()) - 2) / 4;
    const std::int64_t sum = std::int64_t(add_up(a.values[us], w.output[bucket])) + add_up(a.values[opposite(us)], w.output[bucket] + HIDDEN);
    return int((sum / QA + w.outputBias[bucket]) * OUT / (QA * QB));
}

}  // namespace

bool ready() { return current() != nullptr; }

bool load(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::unique_ptr<Weights> w = read(data.data(), data.size());
    if (!w) return false;
    current() = std::move(w);
    return true;
}

bool is_lopsided(const Board& b) {
    auto points = [&](Color c) {
        return std::popcount(b.pieces(c, PAWN)) + 3 * std::popcount(b.pieces(c, KNIGHT) | b.pieces(c, BISHOP))
             + 5 * std::popcount(b.pieces(c, ROOK)) + 9 * std::popcount(b.pieces(c, QUEEN));
    };
    return std::abs(points(WHITE) - points(BLACK)) >= 13;
}

Changes changes_of(const Board& before, Move m) {
    Changes c;
    const Color us = before.side_to_move();
    const Square from = m.from(), to = m.to();
    const Piece moving = before.piece_on(from);
    c.removed[c.removedCount++] = { moving, from };
    c.added[c.addedCount++] = { m.is_promotion() ? make_piece(us, m.promotion_type()) : moving, to };
    if (m.flag() == EP_CAPTURE) {
        c.removed[c.removedCount++] = { make_piece(opposite(us), PAWN), Square(us == WHITE ? to - 8 : to + 8) };
    } else if (m.is_capture()) {
        c.removed[c.removedCount++] = { before.piece_on(to), to };
    } else if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        const bool kingSide = m.flag() == KING_CASTLE;
        const int rank = rank_of(from);
        c.removed[c.removedCount++] = { make_piece(us, ROOK), make_square(kingSide ? 7 : 0, rank) };
        c.added[c.addedCount++] = { make_piece(us, ROOK), make_square(kingSide ? 5 : 3, rank) };
    }
    return c;
}

int evaluate(const Board& board, Accumulator line[], int ply) {
    const Weights& w = *current();
    for (Color view : { WHITE, BLACK }) {
        // Back to the nearest known accumulator, as long as the view isn't mirrored on the way.
        int from = ply;
        while (from > 0 && !line[from].known[view] && !turns(line[from].changes, view)) --from;
        if (line[from].known[view]) {
            while (from < ply) { ++from; step(w, view, line[from - 1], line[from]); }
        } else {
            from_scratch(w, board, view, line[ply]);
        }
    }
    return result(w, board, line[ply]);
}

int evaluate(const Board& board) {
    Accumulator a;
    for (Color view : { WHITE, BLACK }) from_scratch(*current(), board, view, a);
    return result(*current(), board, a);
}

}  // namespace network
