// The positions that the engine played out, as cause_study and cause_model see
// them: what happened in each, and where on the board. See cause_study.cpp.
#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "causes.h"
#include "movegen.h"
#include "notation.h"
#include "plan.h"

// Besides the ideas: what simply happens to a piece or square. These are as
// tangible as it gets, and don't depend on how plan.cpp defines its ideas.
enum Happening { MOVES_NOW = IDEA_NB, MOVES_SOON, GOES_THERE, IS_TAKEN, ATTACKED_MORE, GUARDED_MORE, IS_LOST, EFFECT_NB };
inline const char* effect_name(int e) {
    static const char* const NAMES[] = {"[best move is with it]", "[moves soon]", "[a piece goes there]", "[gets taken]", "[attacked by more]", "[protected by more]", "[gets traded or lost]"};
    return e < IDEA_NB ? idea_name(IdeaKind(e)) : NAMES[e - IDEA_NB];
}

// How things are grouped to compare like with like: squares by what stands
// there, how many pieces are left, rank and kind of file; whole files and
// boards in a similar way.
constexpr int SQUARE_GROUPS = 13 * 4 * 8 * 4, FILE_GROUPS = 4 * 4 * 4, BOARD_GROUPS = 8 * 3 * 2;

struct Row {
    Bitboard where[EFFECT_NB] = {};      // on which squares, or with which of our pieces, each effect happens
    std::uint8_t files[EFFECT_NB] = {};  // ... or on which files
    std::uint64_t any = 0;               // ... or at all: a bit for each
    std::uint16_t square[SQUARE_NB];     // the fine group of each square
    std::uint8_t fileGroup[8], boardGroup;
};

// All bitboards are turned so that the side to move goes up the board.
inline Bitboard turned(Bitboard b, bool black) {
    if (!black) return b;
    Bitboard r = 0;
    for (int i = 0; i < 8; ++i) r |= ((b >> (8 * i)) & 0xFF) << (8 * (7 - i));
    return r;
}
inline std::uint8_t files_in(Bitboard b) {
    std::uint8_t f = 0;
    for (int i = 0; i < 8; ++i) f |= std::uint8_t(b >> (8 * i));
    return f;
}

inline Row make_row(const Board& start, const std::vector<Move>& whole) {
    Row row;
    const Color us = start.side_to_move(), them = opposite(us);
    const bool black = us == BLACK;
    const std::vector<Move> line = to_quiet_end(start, whole);
    std::vector<Square> origin(line.size());  // where the piece that moves stood at the start
    Bitboard taken[COLOR_NB] = {};
    Square came[SQUARE_NB];
    for (int s = 0; s < 64; ++s) came[s] = start.piece_on(Square(s)) == NO_PIECE ? NO_SQUARE : Square(s);
    Board end = start;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const Move m = line[i];
        const Color mover = end.side_to_move();
        if (m.is_capture()) {
            const Square at = m.flag() == EP_CAPTURE ? Square(mover == WHITE ? m.to() - 8 : m.to() + 8) : m.to();
            if (came[at] != NO_SQUARE) taken[opposite(mover)] |= square_bb(came[at]);
            came[at] = NO_SQUARE;
        }
        origin[i] = came[m.from()];
        came[m.to()] = came[m.from()];
        came[m.from()] = NO_SQUARE;
        if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
            const bool king = m.flag() == KING_CASTLE;
            const Square a = Square(king ? m.from() + 3 : m.from() - 4), b = Square(king ? m.from() + 1 : m.from() - 1);
            came[b] = came[a];
            came[a] = NO_SQUARE;
        }
        end.make_move(m);
    }
    auto start_of = [&](std::size_t i) { return origin[i] == NO_SQUARE ? 0 : square_bb(origin[i]); };

    const Bitboard ourPieces = start.pieces(us) & ~start.pieces(us, PAWN), ourPawns = start.pieces(us, PAWN);
    for (const Idea& idea : find_ideas(start, line)) {
        Bitboard starts = 0, to = 0;
        std::size_t k = 0;
        for (Move m : idea.moves) {
            while (k < line.size() && !(line[k] == m)) ++k;
            if (k == line.size()) break;
            starts |= start_of(k);
            to |= square_bb(m.to());
        }
        const Bitboard where = (starts & ourPieces) | ((starts | idea.about) & ourPawns) | ((idea.about | idea.squares | to) & ~ourPieces & ~ourPawns);
        const int e = int(idea.kind);
        row.where[e] |= where;
        row.files[e] |= files_in(idea.about ? idea.about : to);
        row.any |= std::uint64_t{1} << e;
    }
    auto happens = [&](int e, Bitboard where) {
        row.where[e] = where;
        row.files[e] = files_in(where);
        if (where) row.any |= std::uint64_t{1} << e;
    };
    Bitboard soon = 0, there = 0, more = 0, guarded = 0;
    for (std::size_t i = 0; i < line.size() && i < 6; i += 2) {
        soon |= start_of(i);
        there |= square_bb(line[i].to());
    }
    for (Bitboard b = start.occupied(); b;) {
        const Square s = pop_lsb(b);
        if (came[s] != s) continue;  // it moved, or it's gone
        const bool ours = color_of(start.piece_on(s)) == us;
        if (std::popcount(end.attackers_to(s) & end.pieces(us)) > std::popcount(start.attackers_to(s) & start.pieces(us))) (ours ? guarded : more) |= square_bb(s);
    }
    happens(MOVES_NOW, whole.empty() ? 0 : square_bb(whole[0].from()));
    happens(MOVES_SOON, soon);
    happens(GOES_THERE, there);
    happens(IS_TAKEN, taken[them]);
    happens(ATTACKED_MORE, more);
    happens(GUARDED_MORE, guarded);
    happens(IS_LOST, taken[us]);
    for (Bitboard& b : row.where) b = turned(b, black);

    const int phase = std::min(start.game_phase(), 24), stage = phase >= 20 ? 0 : phase >= 14 ? 1 : phase >= 7 ? 2 : 3;
    for (int s = 0; s < 64; ++s) {
        const Piece p = start.piece_on(Square(black ? s ^ 56 : s));
        const int what = p == NO_PIECE ? 12 : (color_of(p) == us ? 0 : 6) + int(type_of(p));
        const int f = s & 7;
        row.square[s] = std::uint16_t(((what * 4 + stage) * 8 + (s >> 3)) * 4 + std::min(f, 7 - f));
    }
    const int heavy = std::min(3, std::popcount(start.pieces(us, ROOK) | start.pieces(us, QUEEN)));
    for (int f = 0; f < 8; ++f) row.fileGroup[f] = std::uint8_t((stage * 4 + heavy) * 4 + std::min(f, 7 - f));
    int lead = 0;
    static const int VALUE[] = {1, 3, 3, 5, 9};
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) lead += VALUE[t] * (std::popcount(start.pieces(us, t)) - std::popcount(start.pieces(them, t)));
    const bool queens = start.pieces(us, QUEEN) && start.pieces(them, QUEEN);
    row.boardGroup = std::uint8_t(((phase / 4 + (phase == 24 ? 0 : 1)) * 3 + (lead > 0 ? 2 : lead < 0 ? 0 : 1)) * 2 + queens);
    return row;
}

struct Position { Board start; std::vector<Move> line; };
inline std::vector<Position> read(const std::string& file) {
    std::ifstream in(file);
    std::vector<Position> all;
    std::string text, word;
    Board b;
    while (std::getline(in, text)) {
        if (text.rfind("P ", 0) == 0) { b.set_fen(text.substr(text.find(' ', 2) + 1)); continue; }
        if (text.rfind("L ref ", 0) != 0) continue;
        std::istringstream words(text);
        Position p{b, {}};
        words >> word >> word >> word;
        Board at = b;
        while (words >> word) {
            const Move m = parse_uci(at, word);
            if (m.is_null()) break;
            p.line.push_back(m);
            at.make_move(m);
        }
        if (!p.line.empty()) all.push_back(std::move(p));
    }
    return all;
}

template <class F>
void in_parallel(int threads, std::size_t count, F work) {
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (std::size_t k; (k = next++) < count;) work(k); });
    for (std::thread& t : pool) t.join();
}

struct Data {
    std::vector<Row> rows;
    std::vector<std::vector<Bitboard>> causes;  // [cause][position]
};
inline Data load(const std::string& file, int threads) {
    const std::vector<Cause>& causes = all_causes();
    const std::vector<Position> positions = read(file);
    Data d;
    d.rows.resize(positions.size());
    d.causes.assign(causes.size(), std::vector<Bitboard>(positions.size()));
    in_parallel(threads, positions.size(), [&](std::size_t p) {
        const Board& b = positions[p].start;
        d.rows[p] = make_row(b, positions[p].line);
        const Scene scene(b);
        for (std::size_t c = 0; c < causes.size(); ++c) d.causes[c][p] = turned(causes[c].find(scene), b.side_to_move() == BLACK);
    });
    return d;
}
