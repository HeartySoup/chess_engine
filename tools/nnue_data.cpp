// nnue_data: turns Lichess's file of positions scored by Stockfish into the
// small records the network is trained on (see tools/nnue_train.py, which runs it).
//
//   nnue_data <output file>     reads the positions, one JSON object per line, from its input
//
// A line looks like this (database.lichess.org, "Evaluations", CC0 license):
//   {"fen":"7r/1p3k2/... b - -","evals":[{"pvs":[{"cp":69,"line":"f7g7 ..."}],"knodes":200973,"depth":36}, ...]}
// Of several evaluations, the deepest counts, and of that its best line.
//
// Left out: positions in check, and positions where the best move captures or
// promotes. The search never asks the evaluation about the first kind, and
// plays out the captures in the second kind before it asks. Also left out:
// evaluations less than 12 plies deep.
//
// Every record is seen from the side to move. If that's Black, the board is
// turned over and the colors are swapped, so "our" pawns always move up. 32 bytes:
//   8  which squares are occupied
//   16 what stands there, in that order, 4 bits each: type, plus 8 if it's the opponent's
//   2  the score in Stockfish's centipawns (a mate counts as 3000)
//   1  our king's square
//   1  the opponent's king's square
//   4  unused

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#include "board.h"
#include "movegen.h"
#include "notation.h"

namespace {

struct Record {
    std::uint64_t occupied = 0;
    std::uint8_t pieces[16] = {};
    std::int16_t score = 0;
    std::uint8_t ourKing = 0, theirKing = 0;
    std::uint8_t unused[4] = {};
};
static_assert(sizeof(Record) == 32);

constexpr int MIN_DEPTH = 12;
constexpr int HIGHEST = 3000;

// The number after `name` in text, looking from `at` on. False if it isn't there before `end`.
bool number_after(std::string_view text, std::string_view name, std::size_t at, std::size_t end, int& value) {
    const std::size_t found = text.find(name, at);
    if (found == std::string_view::npos || found >= end) return false;
    value = std::atoi(text.data() + found + name.size());
    return true;
}

// The deepest evaluation's score (White's view) and first move.
bool read_evaluation(std::string_view line, int& score, std::string_view& move) {
    int deepest = -1;
    std::size_t at = 0;
    while ((at = line.find("\"pvs\":[", at)) != std::string_view::npos) {
        // The depth is written after the lines, and the first line is the best.
        int depth = 0;
        const std::size_t close = line.find(']', at);
        if (close == std::string_view::npos || !number_after(line, "\"depth\":", close, line.size(), depth)) return false;
        if (depth > deepest) {
            const std::size_t lineEnd = line.find('}', at);
            int cp = 0, mate = 0;
            if (number_after(line, "\"cp\":", at, lineEnd, cp)) score = cp;
            else if (number_after(line, "\"mate\":", at, lineEnd, mate)) score = mate > 0 ? HIGHEST : -HIGHEST;
            else return false;
            const std::size_t start = line.find("\"line\":\"", at);
            if (start == std::string_view::npos || start > lineEnd) return false;
            move = line.substr(start + 8, 5);
            if (const std::size_t stop = move.find_first_of(" \""); stop != std::string_view::npos) move = move.substr(0, stop);
            deepest = depth;
        }
        at = close;
    }
    return deepest >= MIN_DEPTH;
}

Record make_record(const Board& board, int whiteScore) {
    Record r;
    const Color us = board.side_to_move();
    const int turn = us == WHITE ? 0 : 56;  // turning the board over swaps rank 1 and 8, 2 and 7, ...
    Bitboard all = board.occupied();
    r.occupied = us == WHITE ? all : std::uint64_t(_byteswap_uint64(all));
    int n = 0;
    for (Bitboard b = r.occupied; b; ++n) {
        const Square s = pop_lsb(b);
        const Piece p = board.piece_on(Square(s ^ turn));
        const int code = int(type_of(p)) + (color_of(p) == us ? 0 : 8);
        r.pieces[n / 2] |= std::uint8_t(code << (n % 2 * 4));
    }
    const int score = us == WHITE ? whiteScore : -whiteScore;
    r.score = std::int16_t(score > HIGHEST ? HIGHEST : score < -HIGHEST ? -HIGHEST : score);
    r.ourKing = std::uint8_t(board.king_square(us) ^ turn);
    r.theirKing = std::uint8_t(board.king_square(opposite(us)) ^ turn);
    return r;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) { std::fprintf(stderr, "usage: nnue_data <output file>\n"); return 1; }
    init_attack_tables();
    std::FILE* out = std::fopen(argv[1], "wb");
    if (!out) { std::fprintf(stderr, "can't write %s\n", argv[1]); return 1; }
    std::setvbuf(out, nullptr, _IOFBF, 1 << 20);
    std::setvbuf(stdin, nullptr, _IOFBF, 1 << 20);

    long long lines = 0, kept = 0, shallow = 0, checks = 0, noisy = 0, bad = 0;
    std::string line;
    std::string buffer(1 << 20, '\0');
    Board board;
    bool more = true;
    while (more) {
        line.clear();
        while (true) {  // a line can be longer than the buffer
            if (!std::fgets(buffer.data(), int(buffer.size()), stdin)) { more = false; break; }
            line += buffer.c_str();
            if (!line.empty() && line.back() == '\n') break;
        }
        if (line.size() < 20) continue;
        ++lines;
        const std::size_t start = line.find("\"fen\":\"");
        const std::size_t end = start == std::string::npos ? start : line.find('"', start + 7);
        int score = 0;
        std::string_view move;
        if (end == std::string::npos || !board.set_fen(line.substr(start + 7, end - start - 7)) || std::popcount(board.occupied()) > 32) { ++bad; continue; }
        if (!read_evaluation(line, score, move)) { ++shallow; continue; }
        if (move.size() < 4) { ++bad; continue; }  // (a few entries have a score but no move)
        if (board.in_check()) { ++checks; continue; }
        // Does the best move capture or promote? (Lichess writes castling as
        // the king taking its own rook: that's a quiet move.)
        const Square from = square_from_string(std::string(move.substr(0, 2))), to = square_from_string(std::string(move.substr(2, 2)));
        if (from == NO_SQUARE || to == NO_SQUARE || board.piece_on(from) == NO_PIECE) { ++bad; continue; }
        const Piece victim = board.piece_on(to);
        const bool enPassant = type_of(board.piece_on(from)) == PAWN && file_of(from) != file_of(to) && victim == NO_PIECE;
        if (move.size() > 4 || enPassant || (victim != NO_PIECE && color_of(victim) != board.side_to_move())) { ++noisy; continue; }
        const Record r = make_record(board, score);
        std::fwrite(&r, sizeof r, 1, out);
        ++kept;
    }
    std::fclose(out);
    std::fprintf(stderr, "%lld %lld %lld %lld %lld %lld\n", lines, kept, shallow, checks, noisy, bad);
    return 0;
}
