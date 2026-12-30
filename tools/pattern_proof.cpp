// Is a pattern the reason for a kind of move, or do they only go together?
// (pattern_study finds what goes together.) Here the pattern is taken off the
// board, and Stockfish looks again: does it still pick such moves as often? The
// same is done with another change of the same size that leaves the pattern alone.
// What both do to the choice comes from changing the board at all; only the
// difference comes from the pattern.
//
//   pattern_proof POSITIONS CASES [FROM-GAME] [CHANGE]
//   pattern_proof POSITIONS CASES FROM-GAME uses       for each thing that src/patterns.cpp says a move does about a
//                                                      pattern: without the pattern, is it still the best move?
//   pattern_proof POSITIONS CASES FROM-GAME scores     how much is one thing worth, with and without another:
//                                                      it's changed on the board, and the score compared
//
// POSITIONS as in pattern_study. CASES: how many positions for each change.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "pattern_data.h"
#include "patterns.h"
#include "setup.h"
#include "stockfish.h"

using namespace patterns;

namespace {
constexpr int NODES = 150000;
using Boards = std::vector<Board>;
struct Edit { std::vector<std::pair<Square, Square>> moved; };  // from, to (NO_SQUARE: off the board)

void add(Boards& all, const Board& b, const std::vector<std::pair<Square, Square>>& moved, const std::vector<std::pair<Square, Piece>>& put = {}) {
    Setup s = setup_of(b);
    std::vector<Piece> who;
    for (auto [a, z] : moved) who.push_back(s.squares[a]), s.squares[a] = NO_PIECE;
    for (std::size_t i = 0; i < moved.size(); ++i) if (moved[i].second != NO_SQUARE) { if (s.squares[moved[i].second] != NO_PIECE) return; s.squares[moved[i].second] = who[i]; }
    for (auto [a, p] : put) { if (s.squares[a] != NO_PIECE) return; s.squares[a] = p; }
    s.castling &= castling_possible(s), s.epSquare = NO_SQUARE;
    Board x;
    if (!setup_problem(s).empty() || !x.set_fen(setup_fen(s)) || x.in_check() || is_over(x) || loose_pieces(x, WHITE) || loose_pieces(x, BLACK)) return;
    all.push_back(x);
}
Square step(Square s, int file, int rank) { const int f = file_of(s) + file, r = rank_of(s) + rank; return f < 0 || f > 7 || r < 0 || r > 7 ? NO_SQUARE : Square(r * 8 + f); }
template <class F> void each(Bitboard b, F f) { while (b) f(pop_lsb(b)); }

struct Change { const char* name; std::function<void(const Board&, Color, Boards& without, Boards& control)> make; };
const std::vector<Change> CHANGES = {
    {"the center isn't locked any more (a locked pair of pawns off; control: another pair of one file)", [](const Board& b, Color, Boards& r, Boards& c) {
        const Bitboard w = b.pieces(WHITE, PAWN), k = b.pieces(BLACK, PAWN), rams = (w << 8) & k;
        each(rams & files(3, 4), [&](Square s) { add(r, b, {{s, NO_SQUARE}, {Square(s - 8), NO_SQUARE}}); });
        if (r.empty()) return;
        each(w & ~(rams >> 8), [&](Square s) { each(k & file_bb(file_of(s)) & ~rams, [&](Square t) { add(c, b, {{s, NO_SQUARE}, {t, NO_SQUARE}}); }); });
    }},
    {"the only bishop is on the other color (control: a square along its diagonal)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Bitboard x = b.pieces(us, BISHOP);
        if (n(x) != 1) return;
        for (int f = -1; f <= 1; ++f) for (int k = -1; k <= 1; ++k) if (f || k) if (const Square to = step(lsb(x), f, k); to != NO_SQUARE && b.piece_on(to) == NO_PIECE) add((f + k) % 2 ? r : c, b, {{lsb(x), to}});
    }},
    {"their only bishop is on the other color (control: a square along its diagonal)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Bitboard x = b.pieces(opposite(us), BISHOP);
        if (n(x) != 1) return;
        for (int f = -1; f <= 1; ++f) for (int k = -1; k <= 1; ++k) if (f || k) if (const Square to = step(lsb(x), f, k); to != NO_SQUARE && b.piece_on(to) == NO_PIECE) add((f + k) % 2 ? r : c, b, {{lsb(x), to}});
    }},
    {"no space on the queenside (own pawn there back; control: own pawn elsewhere back)", [](const Board& b, Color us, Boards& r, Boards& c) {
        each(b.pieces(us, PAWN) & ranks(us, 3, 5), [&](Square s) { const Square to = step(s, 0, us == WHITE ? -1 : 1), two = step(s, 0, us == WHITE ? -2 : 2); if (b.piece_on(to) != NO_PIECE) return; add(wing_of(s) == 0 ? r : c, b, {{s, relative_rank(us, s) == 3 && b.piece_on(two) == NO_PIECE ? two : to}}); });
    }},
    {"no space on the kingside (own pawn there back; control: own pawn elsewhere back)", [](const Board& b, Color us, Boards& r, Boards& c) {
        each(b.pieces(us, PAWN) & ranks(us, 3, 5), [&](Square s) { const Square to = step(s, 0, us == WHITE ? -1 : 1), two = step(s, 0, us == WHITE ? -2 : 2); if (b.piece_on(to) != NO_PIECE) return; add(wing_of(s) == 2 ? r : c, b, {{s, relative_rank(us, s) == 3 && b.piece_on(two) == NO_PIECE ? two : to}}); });
    }},
    {"no queens (control: a rook less each)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Bitboard q = b.pieces(us, QUEEN), p = b.pieces(opposite(us), QUEEN);
        if (n(q) != 1 || n(p) != 1) return;
        add(r, b, {{lsb(q), NO_SQUARE}, {lsb(p), NO_SQUARE}});
        each(b.pieces(us, ROOK), [&](Square s) { each(b.pieces(opposite(us), ROOK), [&](Square t) { add(c, b, {{s, NO_SQUARE}, {t, NO_SQUARE}}); }); });
    }},
    {"the locked pawns of the center are on the other color (a pair a rank up or down; control: another pawn a rank up or down)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Bitboard w = b.pieces(WHITE, PAWN), k = b.pieces(BLACK, PAWN), rams = (w << 8) & k;
        each(rams & files(3, 4), [&](Square s) { for (int d : {-1, 1}) add(r, b, {{s, step(s, 0, d)}, {Square(s - 8), step(Square(s - 8), 0, d)}}); });
        if (r.empty()) return;
        each(b.pieces(us, PAWN) & ~(us == WHITE ? rams >> 8 : rams), [&](Square s) { for (int d : {-1, 1}) if (const Square to = step(s, 0, d); rank_of(to) > 0 && rank_of(to) < 7) add(c, b, {{s, to}}); });
    }},
    {"they have the bishop of their weak color (instead of a knight; control: a bishop of the other color)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Color t = opposite(us);
        const Bitboard bare = never_guarded(b, t) & ranks(us, 4, 5), x = b.pieces(t, BISHOP), weak = n(bare & LIGHT) > n(bare & DARK) ? LIGHT : DARK;
        if (std::abs(n(bare & LIGHT) - n(bare & DARK)) < 2 || (x & weak)) return;
        each(b.pieces(t, KNIGHT), [&](Square s) { for (int f = -1; f <= 1; ++f) for (int k = -1; k <= 1; ++k) if (const Square to = step(s, f, k); to != NO_SQUARE && (to == s || b.piece_on(to) == NO_PIECE)) add(square_bb(to) & weak ? r : c, b, {{s, NO_SQUARE}}, {{to, make_piece(t, BISHOP)}}); });
    }},
    {"a piece of ours that looks at their king's wing is elsewhere (control: another piece moved)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const int w = wing_of(b.king_square(opposite(us)));
        if (w == 1) return;
        const Bitboard zone = wing(w) & ranks(us, 4, 7);
        each(b.pieces(us) & ~b.pieces(PAWN) & ~b.pieces(KING), [&](Square s) {
            const bool looks = n(hits(b, s) & zone) >= 2;
            for (int k = 0; k < 64; ++k) { const Square to = Square(k); if (b.piece_on(to) != NO_PIECE || relative_rank(us, to) > 3 || (type_of(b.piece_on(s)) == BISHOP && bool(square_bb(s) & LIGHT) != bool(square_bb(to) & LIGHT))) continue;
                const Bitboard h = piece_attacks(b.piece_on(s), to, b.occupied() ^ square_bb(s));
                if (n(h & zone) == 0 && n(h) >= 3) add(looks ? r : c, b, {{s, to}}); }
        });
    }},
    {"a piece of theirs that guards their king's wing is elsewhere (control: another piece moved)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Color t = opposite(us);
        const int w = wing_of(b.king_square(t));
        if (w == 1) return;
        const Bitboard zone = wing(w) & ranks(us, 4, 7);
        each(b.pieces(t) & ~b.pieces(PAWN) & ~b.pieces(KING), [&](Square s) {
            const bool looks = n(hits(b, s) & zone) >= 3;
            for (int k = 0; k < 64; ++k) { const Square to = Square(k); if (b.piece_on(to) != NO_PIECE || relative_rank(t, to) > 3 || (type_of(b.piece_on(s)) == BISHOP && bool(square_bb(s) & LIGHT) != bool(square_bb(to) & LIGHT))) continue;
                const Bitboard h = piece_attacks(b.piece_on(s), to, b.occupied() ^ square_bb(s));
                if (n(h & zone) <= 1 && n(h) >= 3) add(looks ? r : c, b, {{s, to}}); }
        });
    }},
    {"no majority on the queenside (own pawn from there to the kingside; control: own pawn from there to the center)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Bitboard own = b.pieces(us, PAWN), foe = b.pieces(opposite(us), PAWN);
        if (n(own & wing(0)) <= n(foe & wing(0))) return;
        each(own & wing(0), [&](Square s) { for (int f = 3; f < 8; ++f) if (!(own & file_bb(f))) add(f >= 5 ? r : c, b, {{s, step(s, f - file_of(s), 0)}}); });
    }},
    {"their king is a wing further (control: a square aside)", [](const Board& b, Color us, Boards& r, Boards& c) {
        const Square k = b.king_square(opposite(us));
        if (wing_of(k) != 2) return;
        for (int f = 0; f < 8; ++f) if (f != file_of(k)) if (f <= 2 || std::abs(f - file_of(k)) == 1) add(f <= 2 ? r : c, b, {{k, step(k, f - file_of(k), 0)}});
    }},
};

struct Pick { std::vector<double> picked, share; };
bool pick(const Board& b, Move best, Pick& out) {
    if (best.is_null() || best.is_capture() || best.is_promotion()) return false;
    const MoveScene scene(b);
    MoveList legal;
    generate_legal_moves(b, legal);
    double count = 0;
    out = {};
    for (const Move x : legal) {
        if (x.is_capture() || x.is_promotion()) continue;
        if (x != best) { Board after = b; after.make_move(x); if (loose_pieces(after, b.side_to_move())) continue; }
        std::vector<double> v = kinds(scene, x).values;
        // The colors of the squares themselves too, as "the bishop's color" changes with the bishop.
        const bool pawn = type_of(b.piece_on(x.from())) == PAWN, light = square_bb(x.to()) & LIGHT, shifts = bool(square_bb(x.from()) & LIGHT) != light;
        v.push_back(pawn && shifts && light), v.push_back(pawn && shifts && !light), v.push_back(!pawn && light), v.push_back(!pawn && !light);
        if (out.share.empty()) out.share.resize(v.size());
        for (std::size_t j = 0; j < v.size(); ++j) out.share[j] += v[j];
        ++count;
        if (x == best) out.picked = v;
    }
    for (double& v : out.share) v /= count;
    return count >= 4 && !out.picked.empty();
}

// How much is it worth to change one thing (centipawns for the side it's about)?
// The same thing in positions of two or three groups: only where they differ
// does the group matter.
struct Test { const char* name; std::vector<const char*> groups; std::function<int(const Board&, Color)> group; std::function<void(const Board&, Color, Boards&)> make; };
int cover_of(const Board& b, Color c) {  // files at the king with an own pawn close in front of it
    const Square k = b.king_square(c);
    int have = 0;
    for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f) have += (file_bb(f) & b.pieces(c, PAWN) & ranks(c, relative_rank(c, k), std::min(7, relative_rank(c, k) + 2))) != 0;
    return have;
}
int center_locked(const Board& b) { return n((b.pieces(WHITE, PAWN) << 8) & b.pieces(BLACK, PAWN) & files(2, 5)); }
extern const std::vector<Test> TESTS;
const std::vector<Test> TESTS = {
    {"a sleeping knight or bishop gets out", {"open (12 pawns or fewer, center not locked)", "in between", "closed (15 pawns or more, or center locked twice)"},
     [](const Board& b, Color) { if (b.game_phase() < 18) return -1; const int p = n(b.pieces(PAWN)), l = center_locked(b); return p <= 12 && !l ? 0 : p >= 15 || l >= 2 ? 2 : 1; },
     [](const Board& b, Color c, Boards& out) {
         each(asleep(b, c) & (b.pieces(KNIGHT) | b.pieces(BISHOP)) & ranks(c, 0, 0), [&](Square s) {
             const Bitboard to = type_of(b.piece_on(s)) == KNIGHT ? knight_attacks(s) & ranks(c, 1, 2) & files(2, 5) : (((square_bb(s) & LIGHT) ? LIGHT : DARK) & files(1, 6) & ranks(c, 1, 3));
             each(to & ~b.occupied(), [&](Square t) { if (!loose_pieces(b, WHITE) && n(piece_attacks(b.piece_on(s), t, b.occupied()) & ~b.pieces(c)) >= 3) add(out, b, {{s, t}}); });
         });
     }},
    {"a piece that attacks the squares at their king goes elsewhere", {"cover broken (one pawn or none in front of the king)", "two pawns", "all three"},
     [](const Board& b, Color c) { const Square k = b.king_square(opposite(c)); return b.game_phase() < 18 || wing_of(k) == 1 ? -1 : std::min(2, std::max(0, cover_of(b, opposite(c)) - 1)); },
     [](const Board& b, Color c, Boards& out) {
         const Bitboard ring = king_attacks(b.king_square(opposite(c)));
         each(b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING), [&](Square s) {
             if (!(hits(b, s) & ring)) return;
             const int room = n(hits(b, s));
             for (int k = 0; k < 64; ++k) { const Square t = Square(k); if (b.piece_on(t) != NO_PIECE || relative_rank(c, t) > 4 || (type_of(b.piece_on(s)) == BISHOP && bool(square_bb(s) & LIGHT) != bool(square_bb(t) & LIGHT))) continue; const Bitboard h = piece_attacks(b.piece_on(s), t, b.occupied() ^ square_bb(s)); if (!(h & ring) && std::abs(n(h) - room) <= 1) add(out, b, {{s, t}}); }
         });
     }},
    {"one of their sleeping knights or bishops gets out", {"own king has one pawn or none in front of it", "two", "three"},
     [](const Board& b, Color c) { return b.game_phase() < 18 || wing_of(b.king_square(c)) == 1 ? -1 : std::min(2, std::max(0, cover_of(b, c) - 1)); },
     [](const Board& b, Color c, Boards& out) { TESTS[0].make(b, opposite(c), out); }},
    {"a pawn in front of the king is gone (and one of theirs at the edge, so nobody has more)", {"they have two attackers or more", "one", "none"},
     [](const Board& b, Color c) { const Square k = b.king_square(c); if (b.game_phase() < 18 || wing_of(k) == 1) return -1; const Bitboard ring = king_attacks(k); int a = 0; each(b.pieces(opposite(c)) & ~b.pieces(PAWN) & ~b.pieces(KING), [&](Square s) { a += (hits(b, s) & ring) != 0; }); return a >= 2 ? 0 : 2 - a; },
     [](const Board& b, Color c, Boards& out) { const Square k = b.king_square(c); each(b.pieces(c, PAWN) & king_attacks(k), [&](Square s) { each(b.pieces(opposite(c), PAWN) & (file_bb(0) | file_bb(1) | file_bb(7) | file_bb(6)) & ~king_attacks(b.king_square(opposite(c))) & ~file_bb(file_of(s)), [&](Square t) { add(out, b, {{s, NO_SQUARE}, {t, NO_SQUARE}}); }); }); }},
};
void scores(const std::vector<std::string>& lines, int most) {
    for (const Test& test : TESTS) {
        struct Sum { std::vector<double> d; };
        std::vector<Sum> sums(test.groups.size());
        std::vector<std::atomic<int>> count(test.groups.size());
        std::atomic<std::size_t> next{0};
        std::mutex mutex;
        std::vector<std::thread> pool;
        for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
            Stockfish sf;
            for (std::size_t i; (i = next++) < lines.size();) {
                std::stringstream s(lines[i]);
                std::string g, cp, fen;
                std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t');
                Board b;
                b.set_fen(fen);
                std::mt19937 r(unsigned(i) * 5 + 3);
                const Color c = r() % 2 ? WHITE : BLACK;
                const int group = test.group(b, c);
                if (group < 0 || count[std::size_t(group)] >= most) continue;
                Boards all;
                test.make(b, c, all);
                if (all.empty()) continue;
                sf.forget();
                const auto l = sf.look(all[r() % all.size()], NODES);
                if (l.empty() || l[0].score.mateIn) continue;
                const double now = (c == b.side_to_move() ? 1 : -1) * std::clamp(l[0].score.cp, -600, 600), was = (c == WHITE ? 1 : -1) * std::atoi(cp.c_str());
                const std::lock_guard k(mutex);
                sums[std::size_t(group)].d.push_back(now - was), ++count[std::size_t(group)];
            }
        });
        for (auto& t : pool) t.join();
        std::printf("\n%s\n", test.name);
        for (std::size_t g = 0; g < sums.size(); ++g) {
            std::vector<double>& d = sums[g].d;
            if (d.empty()) continue;
            double sum = 0, square = 0;
            for (double v : d) sum += v, square += v * v;
            std::sort(d.begin(), d.end());
            const double n = double(d.size()), mean = sum / n;
            std::printf("  %-52s %+6.1f (+-%.1f), middle %+4.0f, %4zu positions\n", test.groups[g], mean, std::sqrt((square / n - mean * mean) / n), d[d.size() / 2], d.size());
        }
        std::fflush(stdout);
    }
}

// The changes that take a pattern off the board, for what a move does about it.
void remove(const Board& b, const Pattern& p, PatternUse::How how, Boards& r, Boards& c) {
    const Color us = b.side_to_move(), them = opposite(us);
    switch (how) {
        case PatternUse::WING_PAWN: case PatternUse::BREAK: return CHANGES[0].make(b, us, r, c);
        case PatternUse::FREES: case PatternUse::LEAVES: case PatternUse::OUTSIDE: return CHANGES[1].make(b, us, r, c);
        case PatternUse::SHUTS: case PatternUse::OUT_OF_REACH: case PatternUse::IN_ITS_WAY: return CHANGES[2].make(b, us, r, c);
        case PatternUse::ENTERS: case PatternUse::AIMS: return CHANGES[7].make(b, us, r, c);
        case PatternUse::OPENS: return CHANGES[p.wing == 0 ? 3 : 4].make(b, us, r, c);
        case PatternUse::HITS:
            each(b.pieces(them, PAWN) & ranks(them, 3, 5), [&](Square s) { if (const Square to = step(s, 0, them == WHITE ? -1 : 1); b.piece_on(to) == NO_PIECE) add(square_bb(s) & p.squares ? r : c, b, {{s, to}}); });
            return;
        case PatternUse::TO_CENTER:
            for (int f = 0; f < 8; ++f) if (!(b.pieces(PAWN) & file_bb(f)))
                for (int w = 2; w <= 3; ++w) add(f == 3 || f == 4 ? r : c, b, {}, {{Square(w * 8 + f), make_piece(WHITE, PAWN)}, {Square((w + 1) * 8 + f), make_piece(BLACK, PAWN)}});
            return;
        default: return;
    }
}
void uses(const std::vector<std::string>& lines, int most) {
    constexpr int H = PatternUse::COUNT;
    std::array<std::atomic<int>, H> count{}, same{}, sameControl{}, fine{}, fineControl{}, seen{};
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t i; (i = next++) < lines.size();) {
            std::stringstream s(lines[i]);
            std::string g, cp, fen, w;
            std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t'), s >> w;
            Board b;
            b.set_fen(fen);
            const Move best = parse_uci(b, w);
            if (best.is_null()) continue;
            for (const Pattern& p : patterns_of(b)) {
                const auto use = use_of(b, {best}, p);
                if (!use) continue;
                ++seen[use->how];
                if (count[use->how] >= most) continue;
                Boards r, c;
                remove(b, p, use->how, r, c);
                if (r.empty() || c.empty()) continue;
                std::mt19937 rng(unsigned(i) * 3 + 1);
                // Is it still the best one, or as good as that (0.03 points)?
                const auto ask = [&](const Boards& all, bool& first, bool& good) {
                    const Board& x = all[rng() % all.size()];
                    if (!is_legal(x, best)) return false;
                    sf.forget();
                    const auto l = sf.look(x, NODES);
                    if (l.empty() || l[0].score.mateIn || std::abs(l[0].score.cp) > 500 || l[0].moves.empty()) return false;
                    first = l[0].moves[0] == best;
                    const Board after = played(x, {best});
                    if (is_over(after)) return false;
                    const auto a = sf.look(after, NODES);
                    good = first || points(l[0].score) - (1 - points(a[0].score)) < 0.03;
                    return true;
                };
                bool f1, g1, f2, g2;
                if (!ask(r, f1, g1) || !ask(c, f2, g2)) continue;
                ++count[use->how], same[use->how] += f1, fine[use->how] += g1, sameControl[use->how] += f2, fineControl[use->how] += g2;
            }
        }
    });
    for (auto& t : pool) t.join();
    std::printf("%zu positions. Without the pattern, is the move still the best one? (or as good as that)\n", lines.size());
    for (int h = 0; h < H; ++h) {
        const double n = std::max(1, int(count[h])), a = same[h] / n, z = sameControl[h] / n;
        std::printf("  %-14s told in %5.2f%%   %4d tested   still best %3.0f%%, control %3.0f%% (t %+.1f)   still good %3.0f%%, control %3.0f%%\n", use_name(PatternUse::How(h)), 100.0 * seen[h] / double(lines.size()), int(count[h]), 100 * a, 100 * z, (a - z) / std::sqrt((a * (1 - a) + z * (1 - z)) / n + 1e-9), 100 * fine[h] / n, 100 * fineControl[h] / n);
    }
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 3) return std::printf("pattern_proof POSITIONS CASES [FROM-GAME] [CHANGE]\n"), 1;
    const int most = std::atoi(argv[2]), from = argc > 3 ? std::atoi(argv[3]) : 0, only = argc > 4 ? std::atoi(argv[4]) : -1;
    std::vector<std::string> lines, names;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) if (std::atoi(l.c_str()) >= from) lines.push_back(l);
    if (argc > 4 && std::string(argv[4]) == "uses") return uses(lines, most), 0;
    if (argc > 4 && std::string(argv[4]) == "scores") return scores(lines, most), 0;
    { Board b; names = kinds(MoveScene(b), Move(Square(12), Square(28))).names; for (const char* s : {"pawn.to.light", "pawn.to.dark", "piece.on.light", "piece.on.dark"}) names.push_back(s); }
    for (std::size_t q = 0; q < CHANGES.size(); ++q) {
        if (only >= 0 && int(q) != only) continue;
        std::atomic<std::size_t> next{0};
        std::atomic<int> count{0};
        std::mutex mutex;
        struct Row { Pick real, without, control; bool light; };
        std::vector<Row> rows;
        std::vector<std::thread> pool;
        for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
            Stockfish sf;
            for (std::size_t i; count < most && (i = next++) < lines.size();) {
                std::stringstream s(lines[i]);
                std::string g, cp, fen, w;
                std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t'), s >> w;
                Board b;
                b.set_fen(fen);
                Row row;
                Boards without, control;
                CHANGES[q].make(b, b.side_to_move(), without, control);
                if (without.empty() || control.empty() || !pick(b, parse_uci(b, w), row.real)) continue;
                std::mt19937 r(unsigned(i) * 7 + 1);
                const auto look = [&](const Boards& all, Pick& out) { const Board& x = all[r() % all.size()]; sf.forget(); const auto l = sf.look(x, NODES); return !l.empty() && !l[0].score.mateIn && std::abs(l[0].score.cp) < 500 && !l[0].moves.empty() && pick(x, l[0].moves[0], out); };
                if (!look(without, row.without) || !look(control, row.control)) continue;
                const Bitboard x = b.pieces(q == 2 ? opposite(b.side_to_move()) : b.side_to_move(), BISHOP);
                row.light = x & LIGHT;
                // For the bishop's color: "light" means its color before, whatever that was.
                if ((q == 1 || q == 2) && !row.light) for (Pick* p : {&row.real, &row.without, &row.control}) for (auto* v : {&p->picked, &p->share}) std::swap((*v)[v->size() - 4], (*v)[v->size() - 3]), std::swap((*v)[v->size() - 2], (*v)[v->size() - 1]);
                const std::lock_guard k(mutex);
                rows.push_back(row), ++count;
            }
        });
        for (auto& t : pool) t.join();
        std::printf("\n%zu. %s: %zu positions\n", q, CHANGES[q].name, rows.size());
        struct Line { double t; std::string text; };
        std::vector<Line> out;
        for (std::size_t j = 0; j < names.size(); ++j) {
            double sum = 0, square = 0, v[6] = {};
            for (const Row& r : rows) {
                const double d = (r.without.picked[j] - r.without.share[j]) - (r.control.picked[j] - r.control.share[j]);
                sum += d, square += d * d;
                v[0] += r.real.picked[j], v[1] += r.real.share[j], v[2] += r.without.picked[j], v[3] += r.without.share[j], v[4] += r.control.picked[j], v[5] += r.control.share[j];
            }
            const double n = double(rows.size()), mean = sum / n, error = std::sqrt((square / n - mean * mean) / n + 1e-12), t = mean / error;
            if (std::abs(t) < 2.5) continue;
            char text[300];
            std::snprintf(text, sizeof text, "  %-28s t %+5.1f   before %2.0f%% (chance %2.0f%%)   without %2.0f%% (%2.0f%%)   control %2.0f%% (%2.0f%%)", names[j].c_str(), t, 100 * v[0] / n, 100 * v[1] / n, 100 * v[2] / n, 100 * v[3] / n, 100 * v[4] / n, 100 * v[5] / n);
            out.push_back({std::abs(t), text});
        }
        std::sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.t > b.t; });
        for (const Line& l : out) std::printf("%s\n", l.text.c_str());
        std::fflush(stdout);
    }
}
