// The positions that the engine played out, as cause_study and cause_model see
// them: what happened in each, and where on the board. See cause_study.cpp.
#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <bitset>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "causes.h"
#include "events.h"
#include "movegen.h"
#include "notation.h"
#include "plan.h"
#include "tactics.h"

// Everything a cause may lead to: the plan's ideas (plan.h), the same ideas
// carried out by the other side after our first move ("they: ..."), the events
// (events.h), and the tactics (tactics.h) in lines that win something.
constexpr Motif TACTICS[] = {Motif::FORK, Motif::PIN, Motif::SKEWER, Motif::DISCOVERED_ATTACK, Motif::HANGING_PIECE, Motif::TRAPPED_PIECE, Motif::SACRIFICE,
    Motif::DEFLECTION, Motif::ATTRACTION, Motif::CAPTURING_DEFENDER, Motif::CLEARANCE, Motif::X_RAY, Motif::INTERMEZZO, Motif::QUIET_MOVE, Motif::EXPOSED_KING,
    Motif::ADVANCED_PAWN, Motif::BACK_RANK_MATE, Motif::ATTACKING_F2_F7};
constexpr int THEIR_IDEAS = IDEA_NB, EVENTS = THEIR_IDEAS + IDEA_NB, TACTICS_FROM = EVENTS + EVENT_NB, EFFECT_NB = TACTICS_FROM + int(std::size(TACTICS));
using Effects = std::bitset<EFFECT_NB>;
inline std::string effect_name(int e) {
    if (e < THEIR_IDEAS) return idea_name(IdeaKind(e));
    if (e < EVENTS) return std::string("they: ") + idea_name(IdeaKind(e - THEIR_IDEAS));
    if (e < TACTICS_FROM) return std::string("[") + event_name(EventKind(e - EVENTS)) + "]";
    return std::string("tactic: ") + motif_name(TACTICS[e - TACTICS_FROM]);
}

// How things are grouped to compare like with like: squares by what stands
// there, how many pieces are left, rank and kind of file; whole files and
// boards in a similar way.
constexpr int SQUARE_GROUPS = 13 * 4 * 8 * 4, FILE_GROUPS = 4 * 4 * 4, BOARD_GROUPS = 8 * 3 * 2;

struct Row {
    Bitboard where[EFFECT_NB] = {};      // on which squares, or with which of our pieces, each effect happens
    std::uint8_t files[EFFECT_NB] = {};  // ... or on which files
    Effects any;                         // ... or at all: a bit for each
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
    const Trace trace(start, line);

    // An idea is about the pieces that carry it out, for the side that does,
    // and for everything else about the squares it aims at or goes to.
    auto put_ideas = [&](Color side, const Board& from, std::size_t skip, int first) {
        const Bitboard pieces = start.pieces(side) & ~start.pieces(side, PAWN), pawns = start.pieces(side, PAWN);
        const std::vector<Move> rest(line.begin() + skip, line.end());
        for (const Idea& idea : find_ideas(from, to_quiet_end(from, rest))) {
            Bitboard starts = 0, to = 0;
            std::size_t k = skip;
            for (Move m : idea.moves) {
                while (k < line.size() && !(line[k] == m)) ++k;
                if (k == line.size()) break;
                if (trace.origin[k] != NO_SQUARE) starts |= square_bb(trace.origin[k]);
                to |= square_bb(m.to());
            }
            const int e = first + int(idea.kind);
            row.where[e] |= (starts & pieces) | ((starts | idea.about) & pawns) | ((idea.about | idea.squares | to) & ~pieces & ~pawns);
            row.files[e] |= files_in(idea.about ? idea.about : to);
            row.any.set(e);
        }
    };
    put_ideas(us, start, 0, 0);
    if (line.size() >= 3) put_ideas(them, trace.at[1], 1, THEIR_IDEAS);
    auto happens = [&](int e, Bitboard where) {
        row.where[e] |= where;
        row.files[e] |= files_in(where);
        row.any.set(e);
    };
    for (const Event& event : find_events(start, line)) happens(EVENTS + int(event.kind), event.where);
    if (row.any[EVENTS + int(EventKind::WINS_PAWN)] || row.any[EVENTS + int(EventKind::WINS_PIECE)] || row.any[EVENTS + int(EventKind::MATES)])
        for (const Tactic& t : find_tactics(start, line, 0))
            for (int i = 0; i < int(std::size(TACTICS)); ++i) {
                if (TACTICS[i] != t.motif) continue;
                // Its targets, and the piece that does it, where they stood at the start.
                Bitboard where = t.targets & start.pieces(them);
                if (t.ply >= 0 && t.ply < int(line.size()) && trace.origin[t.ply] != NO_SQUARE) where |= square_bb(trace.origin[t.ply]);
                happens(TACTICS_FROM + i, where);
            }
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
