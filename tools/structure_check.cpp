// What strong play does in each pawn structure (structures.h).
//
//   structure_check GAMES collect FROM TO NODES     positions with such a structure, with Stockfish's line
//   structure_check FILE learn OTHERS [OUT]         what is usual in each: found in one half of the games of FILE
//                                                   (collected positions), confirmed in the other half, and shown
//                                                   once more for OTHERS (any positions); OUT: structure_moves.inc
//   structure_check FILE claims OTHERS              what books say about them, one by one
//   structure_check FILE judge COUNT NODES          our own engine looks at COUNT positions: if its line does what is
//                                                   usual, does Stockfish's, too? And what the other side usually wants?
//
// GAMES: as tools/human_games.py writes them. One position of each game, or two
// far apart. Written: "game <tab> score for White <tab> fen <tab> moves".
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "move_facts.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"
#include "structures.h"
#include "tt.h"

namespace {

std::string uci(Move m) {
    std::string s = square_to_string(m.from()) + square_to_string(m.to());
    if (m.is_promotion()) s += "nbrq"[int(m.promotion_type()) - int(KNIGHT)];
    return s;
}

void collect(const char* file, std::size_t from, std::size_t to, std::uint64_t nodes) {
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    to = std::min(to, games.size());
    std::atomic<std::size_t> next{from};
    std::mutex lock;
    std::vector<std::thread> pool;
    for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t g; (g = next++) < to;) {
            std::istringstream words(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; words >> w; ++i) if (i >= 3) moves.push_back(w);
            std::mt19937 rng(unsigned(g) * 97 + 11);
            // All calm moments with a structure, then one of them, and another one if it's far away.
            std::vector<std::pair<int, Board>> moments;
            Board b;
            for (int ply = 0; ply < int(moves.size()) && ply < 80; ++ply) {
                const Move m = parse_san(b, moves[ply], error);
                if (m.is_null()) break;
                b.make_move(m);
                if (ply < 11 || b.in_check() || over(b) || b.game_phase() < 12 || loose_pieces(b, WHITE) || loose_pieces(b, BLACK)) continue;
                const auto s = structure_of(b);
                // The common ones: not all of them are needed.
                if (s.empty() || ((s[0].kind == Structure::ITALIAN || s[0].kind == Structure::QUEENS || s[0].kind == Structure::CENTER) && g % 3)) continue;
                moments.push_back({ply, b});
            }
            if (moments.empty()) continue;
            const auto one = moments[rng() % moments.size()], two = moments[rng() % moments.size()];
            std::vector<Board> picked{one.second};
            if (std::abs(one.first - two.first) >= 14) picked.push_back(two.second);
            std::string out;
            for (const Board& p : picked) {
                sf.forget();
                const auto l = sf.look(p, nodes);
                if (l.empty() || l[0].score.mateIn || l[0].moves.empty() || std::abs(l[0].score.cp) > 300) continue;
                out += std::to_string(g) + "\t" + std::to_string(p.side_to_move() == WHITE ? l[0].score.cp : -l[0].score.cp) + "\t" + p.fen() + "\t";
                for (std::size_t i = 0; i < l[0].moves.size() && i < 12; ++i) out += (i ? " " : "") + uci(l[0].moves[i]);
                out += "\n";
            }
            const std::lock_guard hold(lock);
            std::fputs(out.c_str(), stdout);
        }
    });
    for (auto& t : pool) t.join();
}

// A move of a line, seen from the side that plays it: "Pc4", "Nd5", or "trade N".
// How often does it come within the next six own moves, next to other positions
// where it's just as possible: a pawn as far away that would attack as many
// pawns there, or as many such pieces with the square free or taken, at about the
// same stage of the game?
constexpr const char* LETTERS[] = {"P", "N", "B", "R", "Q", "K"};
struct Place { int part = 0; std::vector<int> in; std::map<std::string, int> can; std::set<std::string> did; };  // in: 3 * structure + (0 owner, 1 other, 2 both alike)
Bitboard turn(Bitboard b, Color c) {
    if (c == WHITE) return b;
    Bitboard r = 0;
    for (int i = 0; i < 8; ++i) r |= ((b >> (8 * i)) & 0xFF) << (8 * (7 - i));
    return r;
}
std::vector<Place> places(std::initializer_list<const char*> files) {
    std::vector<Place> all;
    int number = 0;
    for (const char* file : files) {
        std::ifstream in(file);
        for (std::string l, g, cp, fen, w; std::getline(in, l);) {
            std::istringstream words(l);
            std::getline(words, g, '\t'), std::getline(words, cp, '\t'), std::getline(words, fen, '\t');
            Board b;
            if (std::abs(std::atoi(cp.c_str())) > 300 || !b.set_fen(fen) || b.game_phase() < 10) continue;
            Board at = b;
            std::vector<Move> line;
            while (words >> w) { const Move m = parse_uci(at, w); if (m.is_null()) break; line.push_back(m), at.make_move(m); }
            if (line.size() < 9) continue;
            Place p;
            p.part = number ? 2 : std::atoi(g.c_str()) & 1;
            const Color us = b.side_to_move(), them = opposite(us);
            for (const Structure& s : structure_of(b)) p.in.push_back(3 * int(s.kind) + (s.same ? 2 : s.owner == us ? 0 : 1));
            const Bitboard own = turn(b.pieces(us, PAWN), us), foe = turn(b.pieces(them, PAWN), us), men = turn(b.pieces(us), us), occupied = turn(b.occupied(), us);
            const int stage = b.game_phase() >= 20 ? 2 : b.game_phase() >= 14 ? 1 : 0;
            for (int s = 16; s < 56; ++s) {
                if (((own | foe) >> s & 1) || !(own & ((1ULL << (s - 8)) | (s >= 24 ? 1ULL << (s - 16) : 0)))) continue;
                const int steps = own >> (s - 8) & 1 ? 1 : 2;
                if (steps == 2 && (foe >> (s - 8) & 1)) continue;
                p.can["P" + square_to_string(Square(s))] = 100 * stage + 10 * steps + std::popcount(pawn_attacks(WHITE, Square(s)) & foe) + 3 * int(occupied >> s & 1);
            }
            for (const PieceType t : {KNIGHT, BISHOP, ROOK, QUEEN}) {
                const Bitboard own_ = turn(b.pieces(us, t), us);
                if (!own_) continue;
                if (b.pieces(them, t)) p.can[std::string("trade ") + LETTERS[t]] = stage;
                for (int s = 0; s < 64; ++s) {
                    if (own_ >> s & 1) continue;
                    constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
                    const Bitboard color = LIGHT >> s & 1 ? LIGHT : ~LIGHT;
                    if (t == BISHOP && !(own_ & color)) continue;
                    p.can[LETTERS[t] + square_to_string(Square(s))] = 100 * int((occupied & ~men) >> s & 1) + 10 * stage + std::min(2, std::popcount(own_));
                }
            }
            at = b;
            for (std::size_t i = 0; i < line.size(); ++i) {
                const Move m = line[i];
                const PieceType t = type_of(at.piece_on(m.from()));
                if (i % 2 == 0 && t != KING && !(t == PAWN && m.is_capture())) p.did.insert(LETTERS[t] + square_to_string(us == WHITE ? m.to() : Square(int(m.to()) ^ 56)));
                if (i + 1 < line.size() && line[i + 1].to() == m.to() && at.piece_on(m.to()) != NO_PIECE && type_of(at.piece_on(m.to())) == t) p.did.insert(std::string("trade ") + LETTERS[t]);
                at.make_move(m);
            }
            all.push_back(std::move(p));
        }
        ++number;
    }
    return all;
}
struct Count { double n = 0, is = 0, usual = 0, spread = 0; double sure() const { return (is - usual) / std::sqrt(spread + 0.5); } };
using Table = std::map<std::string, std::array<Count, 3>>;
std::vector<Table> count(const std::vector<Place>& all) {
    struct Cell { double n = 0, is = 0; };
    std::map<std::string, std::map<int, Cell>> base;
    for (const Place& p : all) for (const auto& [e, how] : p.can) { Cell& c = base[e][how]; ++c.n, c.is += double(p.did.count(e)); }
    std::vector<Table> tables(3 * Structure::COUNT);
    // (Next to the positions without this structure.)
    std::vector<std::map<std::string, std::map<int, Cell>>> own(3 * Structure::COUNT);
    for (const Place& p : all) for (int i : p.in) for (const auto& [e, how] : p.can) { Cell& c = own[i][e][how]; ++c.n, c.is += double(p.did.count(e)); }
    for (const Place& p : all) for (int i : p.in) for (const auto& [e, how] : p.can) {
        const Cell &a = base[e][how], &o = own[i][e][how];
        if (a.n - o.n < 30) continue;
        const double usual = (a.is - o.is) / (a.n - o.n);
        Count& c = tables[i][e][p.part];
        ++c.n, c.is += double(p.did.count(e)), c.usual += usual, c.spread += usual * (1 - usual);
    }
    return tables;
}
constexpr const char* SIDE[] = {"owner", "other", "both"};

void learn(const char* one, const char* two, const char* out) {
    const std::vector<Place> all = places({one, two});
    const std::vector<Table> tables = count(all);
    std::vector<int> n(tables.size());
    for (const Place& p : all) for (int i : p.in) ++n[i];
    std::ofstream file;
    if (out) file.open(out), file << "// Written by tools/structure_check (learn): structure, side, piece, square as that side\n// sees it, how often it comes within six moves (percent), and how often elsewhere.\n";
    int tried = 0, stood = 0, again = 0, third = 0, thirdOf = 0;
    for (std::size_t i = 0; i < tables.size(); ++i) {
        if (!n[i]) continue;
        std::printf("%s, %s: %d positions\n", structure_name(Structure::Kind(i / 3)), SIDE[i % 3], n[i]);
        struct Row { double share, usual; std::string name, text; };
        std::vector<Row> rows;
        for (const auto& [e, c] : tables[i]) {
            const double share = (c[0].is + c[1].is) / (c[0].n + c[1].n), usual = (c[0].usual + c[1].usual) / (c[0].n + c[1].n);
            if (c[0].n < 30 || c[1].n < 30) continue;
            ++tried;
            if (c[0].sure() < 3 || c[0].is / c[0].n < 1.4 * c[0].usual / c[0].n || c[0].is / c[0].n < 0.12) continue;
            ++stood;
            const bool holds = c[1].sure() >= 2 && c[1].is >= 1.3 * c[1].usual;
            again += holds;
            if (holds && c[2].n >= 40) ++thirdOf, third += c[2].sure() > 1;
            char t[200];
            std::snprintf(t, sizeof t, "    %-8s %3.0f%% / %3.0f%%   others %3.0f%% / %3.0f%%  old %3.0f%% / %3.0f%%  (%.0f + %.0f + %.0f)%s", e.c_str(), 100 * c[0].is / c[0].n, 100 * c[0].usual / c[0].n, 100 * c[1].is / c[1].n, 100 * c[1].usual / c[1].n, 100 * c[2].is / std::max(1.0, c[2].n), 100 * c[2].usual / std::max(1.0, c[2].n), c[0].n, c[1].n, c[2].n, holds ? "" : "   not again");
            rows.push_back({share, usual, holds ? e : "", t});
        }
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.share > b.share; });
        for (const Row& r : rows) {
            std::puts(r.text.c_str());
            if (!out || r.name.empty()) continue;
            const bool trade = r.name[0] == 't';
            file << "{" << i / 3 << ", " << i % 3 << ", '" << (trade ? r.name[6] : r.name[0]) << "', " << (trade ? -1 : (r.name[1] - 'a') + 8 * (r.name[2] - '1')) << ", " << int(100 * r.share + 0.5) << ", " << int(100 * r.usual + 0.5) << "},  // " << structure_name(Structure::Kind(i / 3)) << ", " << SIDE[i % 3] << ": " << r.name << "\n";
        }
    }
    std::printf("%zu positions, %d tried, %d stand out in one half of the games, %d of these also in the other half. Of those with 40 older positions %d of %d hold there, too\n", all.size(), tried, stood, again, third, thirdOf);
}

void claims(const char* one, const char* two) {
    struct Claim { Structure::Kind k; int side; const char* what; const char* says; };
    using S = Structure;
    const Claim list[] = {
        {S::ISOLANI, 0, "Pd5", "push the isolated pawn"}, {S::ISOLANI, 0, "Ne5", "knight to e5"}, {S::ISOLANI, 0, "Re1", "rook to the open file"},
        {S::ISOLANI, 1, "Nd4", "knight in front of it"}, {S::ISOLANI, 1, "Bd4", "bishop in front of it"}, {S::ISOLANI, 1, "trade N", "trade knights"}, {S::ISOLANI, 1, "trade B", "trade bishops"}, {S::ISOLANI, 0, "trade N", "(its owner trades knights)"}, {S::ISOLANI, 0, "trade Q", "(its owner trades queens)"}, {S::ISOLANI, 1, "trade Q", "trade queens"},
        {S::CARLSBAD, 0, "Pb4", "minority attack: b4"}, {S::CARLSBAD, 0, "Pb5", "minority attack: b5"}, {S::CARLSBAD, 0, "Pe4", "break in the center"}, {S::CARLSBAD, 0, "Ne5", "knight to e5"}, {S::CARLSBAD, 1, "Ne5", "knight to e4"}, {S::CARLSBAD, 1, "Re1", "rook to the half-open file"},
        {S::FRENCH, 0, "Pf4", "f4"}, {S::FRENCH, 0, "Pf5", "break on f5"}, {S::FRENCH, 0, "Ph4", "h4"}, {S::FRENCH, 0, "Pg4", "g4"}, {S::FRENCH, 0, "Pb4", "(b4, the wrong side)"}, {S::FRENCH, 0, "Pa4", "(a4, the wrong side)"}, {S::FRENCH, 1, "Pc4", "break with c5"}, {S::FRENCH, 1, "Pf3", "break with f6"}, {S::FRENCH, 1, "trade B", "trade bishops"}, {S::FRENCH, 1, "Pg4", "(g5, the wrong side)"},
        {S::INDIAN, 0, "Pc5", "break with c5"}, {S::INDIAN, 0, "Pb4", "b4"}, {S::INDIAN, 0, "Pf4", "break with f4"}, {S::INDIAN, 0, "Pg4", "g4 (against f5)"}, {S::INDIAN, 1, "Pf4", "break with f5"}, {S::INDIAN, 1, "Pg4", "g5"}, {S::INDIAN, 1, "Pc3", "break with c6"}, {S::INDIAN, 1, "Pa4", "a5"},
        {S::MAROCZY, 0, "Nd5", "knight to d5"}, {S::MAROCZY, 0, "Pc5", "c5"}, {S::MAROCZY, 0, "Pe5", "e5"}, {S::MAROCZY, 1, "Pb4", "break with b5"}, {S::MAROCZY, 1, "Pf4", "break with f5"}, {S::MAROCZY, 1, "Pd4", "break with d5"},
        {S::SMALL, 0, "Pf4", "f4"}, {S::SMALL, 0, "Pg4", "g4"}, {S::SMALL, 0, "Pe5", "break with e5"}, {S::SMALL, 1, "Pd4", "break with d5"}, {S::SMALL, 1, "Pb4", "b5"}, {S::SMALL, 1, "Rc1", "rook to c8"},
        {S::HOLE, 0, "Nd5", "knight to d5"}, {S::HOLE, 0, "Bd5", "bishop to d5"}, {S::HOLE, 0, "Bg5", "bishop to g5"}, {S::HOLE, 0, "Pf4", "f4"}, {S::HOLE, 1, "Pd4", "break with d5"}, {S::HOLE, 1, "Rc1", "rook to c8"}, {S::HOLE, 1, "Be3", "bishop to e6"},
        {S::DRAGON, 0, "Nd5", "knight to d5"}, {S::DRAGON, 0, "Ph4", "h4"}, {S::DRAGON, 1, "Pd4", "break with d5"}, {S::DRAGON, 1, "Rc1", "rook to c8"},
        {S::BENONI, 0, "Pe5", "break with e5"}, {S::BENONI, 0, "Nc4", "knight to c4"}, {S::BENONI, 0, "Pa4", "a4 against b5"}, {S::BENONI, 1, "Pb4", "break with b5"}, {S::BENONI, 1, "Re1", "rook to e8"}, {S::BENONI, 1, "Ne4", "knight to e5"},
        {S::STONEWALL, 0, "Ne5", "knight to e5"}, {S::STONEWALL, 1, "Ne5", "knight to e4"}, {S::STONEWALL, 1, "Pc4", "break with c5"}, {S::STONEWALL, 1, "Pf3", "f6 against e5"}, {S::STONEWALL, 0, "trade B", "trade bishops"},
        {S::CARO, 0, "Ne5", "knight to e5"}, {S::CARO, 0, "Pc4", "c4"}, {S::CARO, 0, "Pd5", "break with d5"}, {S::CARO, 1, "Pc4", "break with c5"}, {S::CARO, 1, "Pe4", "break with e5"}, {S::CARO, 1, "Nd4", "knight to d5"},
        {S::OPEN_E, 2, "Re1", "rook to the open file"}, {S::OPEN_D, 2, "Rd1", "rook to the open file"}, {S::OPEN_C, 2, "Rc1", "rook to the open file"}, {S::OPEN_E, 2, "trade R", "rooks get traded"}, {S::OPEN_D, 2, "trade Q", "queens get traded"},
        {S::HALF_OPEN, 0, "Pf4", "f4"}, {S::HALF_OPEN, 0, "Pe5", "break with e5"}, {S::HALF_OPEN, 1, "Pd4", "break with d5"}, {S::HALF_OPEN, 1, "Re1", "rook to e8"}, {S::HALF_OPEN, 1, "Pf4", "break with f5"},
        {S::ITALIAN, 2, "Pd4", "break with d4"}, {S::ITALIAN, 2, "Pf4", "break with f4"}, {S::ITALIAN, 2, "Nf5", "knight to f5"}, {S::ITALIAN, 2, "Nd5", "knight to d5"}, {S::ITALIAN, 2, "Pa4", "a4"},
        {S::QUEENS, 2, "Pe4", "break with e4"}, {S::QUEENS, 2, "Pc4", "break with c4"}, {S::QUEENS, 2, "Ne5", "knight to e5"},
        {S::CENTER, 0, "Pe5", "e5"}, {S::CENTER, 0, "Pd5", "d5"}, {S::CENTER, 1, "Pc4", "strike with c5"}, {S::CENTER, 1, "Pe4", "strike with e5"}, {S::CENTER, 1, "Pd4", "strike with d5"},
    };
    const std::vector<Table> tables = count(places({one, two}));
    for (const Claim& c : list) {
        const Table& t = tables[3 * int(c.k) + c.side];
        const auto it = t.find(c.what);
        if (it == t.end()) { std::printf("%-10s %-6s %-32s never possible\n", structure_name(c.k), SIDE[c.side], c.says); continue; }
        const Count &a = it->second[0], &b = it->second[1], &o = it->second[2];
        std::printf("%-10s %-6s %-32s %3.0f%% / %3.0f%%  others %3.0f%% / %3.0f%%  old %3.0f%% / %3.0f%%  (%.0f + %.0f + %.0f)  %+.1f %+.1f %+.1f\n", structure_name(c.k), SIDE[c.side], c.says, 100 * a.is / std::max(1.0, a.n), 100 * a.usual / std::max(1.0, a.n), 100 * b.is / std::max(1.0, b.n), 100 * b.usual / std::max(1.0, b.n), 100 * o.is / std::max(1.0, o.n), 100 * o.usual / std::max(1.0, o.n), a.n, b.n, o.n, a.sure(), b.sure(), o.sure());
    }
}

// What the app says, against Stockfish's lines.
void judge(const char* file, std::size_t most, std::uint64_t nodes) {
    struct Case { Board b; std::vector<Move> line; };
    std::vector<Case> all;
    std::ifstream in(file);
    for (std::string l, g, cp, fen, w; std::getline(in, l);) {
        std::istringstream words(l);
        std::getline(words, g, '\t'), std::getline(words, cp, '\t'), std::getline(words, fen, '\t');
        Case c;
        if (!c.b.set_fen(fen) || c.b.game_phase() < 10) continue;
        Board at = c.b;
        while (words >> w) { const Move m = parse_uci(at, w); if (m.is_null()) break; c.line.push_back(m), at.make_move(m); }
        if (c.line.size() >= 11) all.push_back(std::move(c));
    }
    std::shuffle(all.begin(), all.end(), std::mt19937(23));
    if (all.size() > most) all.resize(most);
    std::atomic<std::size_t> next{0};
    std::mutex lock;
    std::vector<std::thread> pool;
    // [typical enough to tell][what our line does with it: at once, later, not at all]: how many, and in Stockfish's line, and as its first move
    double n[2][3] = {}, is[2][3] = {}, first[2][3] = {}, theirs[2][2] = {}, shares[6][2] = {}, all_first = 0, with = 0, does = 0, starts = 0, named = 0;
    for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
        TranspositionTable tt(32);
        for (std::size_t i; (i = next++) < all.size();) {
            const Case& c = all[i];
            tt.clear();
            const auto ours = plan_lines(look(c.b, nodes, 1, tt));
            if (ours.empty()) continue;
            const Structure s = structure_of(c.b)[0];
            const Color us = c.b.side_to_move();
            const auto when = [&](const std::vector<UsualMove>& usual, const UsualMove& u, const std::vector<Move>& line, int side) {
                Board at = c.b;
                for (std::size_t k = 0; k < line.size() && k < 11; ++k) { if (int(k % 2) == side) if (const UsualMove* x = usual_move(usual, at, line[k]); x && x->to == u.to && x->piece == u.piece) return int(k); at.make_move(line[k]); }
                return -1;
            };
            const auto mine = usual_moves(c.b, s, us), other = usual_moves(c.b, s, opposite(us));
            const std::lock_guard hold(lock);
            ++named;
            bool any = false, first_ = false;
            for (const UsualMove& u : mine) {
                const int told = !u.why.empty() && u.times() >= 1.6, a = when(mine, u, ours[0].moves, 0), b = when(mine, u, c.line, 0), k = a == 0 ? 0 : a > 0 ? 1 : 2;
                ++n[told][k], is[told][k] += b >= 0, first[told][k] += b == 0;
                any |= told && a >= 0, first_ |= told && a == 0;
            }
            does += any, starts += first_, with += !mine.empty();
            all_first += ours[0].moves[0] == c.line[0];
            for (const UsualMove& u : other) if (!u.why.empty() && u.times() >= 1.6) { double* x = shares[std::min(5, u.share / 10)]; ++x[0], x[1] += when(other, u, c.line, 1) >= 0; }
            // The one that is told about the other side: from our line, or else the most typical.
            const UsualMove* pick = nullptr;
            bool from_line = false;
            for (const UsualMove& u : other) if (!u.why.empty() && u.times() >= 1.6 && !pick && when(other, u, ours[0].moves, 1) >= 0) pick = &u, from_line = true;
            for (const UsualMove& u : other) if (!pick && !u.why.empty() && u.times() >= 1.6 && u.share >= 20) pick = &u;
            if (pick) ++theirs[from_line][0], theirs[from_line][1] += when(other, *pick, c.line, 1) >= 0;
        }
    });
    for (auto& t : pool) t.join();
    std::printf("%.0f positions, in %.0f something usual is still to come; our line does something told in %.0f, at once in %.0f\n", named, with, does, starts);
    for (int t : {1, 0}) for (int k = 0; k < 3; ++k) std::printf("%-10s our line %-10s %5.0f: in Stockfish's line %4.1f%%, as its first move %4.1f%%\n", t ? "told" : "not told", k == 0 ? "at once" : k == 1 ? "later" : "not", n[t][k], 100 * is[t][k] / std::max(1.0, n[t][k]), 100 * first[t][k] / std::max(1.0, n[t][k]));
    std::printf("any best move of ours is Stockfish's first move in %.1f%%\n", 100 * all_first / named);
    for (int k = 0; k < 6; ++k) std::printf("the other side, usual in %d0%% or more: %.0f, in Stockfish's line %.1f%%\n", k, shares[k][0], 100 * shares[k][1] / std::max(1.0, shares[k][0]));
    std::printf("the other side: from our line %.0f, in Stockfish's %.1f%%; only typical %.0f, in Stockfish's %.1f%%\n", theirs[1][0], 100 * theirs[1][1] / std::max(1.0, theirs[1][0]), theirs[0][0], 100 * theirs[0][1] / std::max(1.0, theirs[0][0]));
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc > 5 && !std::strcmp(argv[2], "collect")) return collect(argv[1], std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5])), 0;
    if (argc > 3 && !std::strcmp(argv[2], "learn")) return learn(argv[1], argv[3], argc > 4 ? argv[4] : nullptr), 0;
    if (argc > 3 && !std::strcmp(argv[2], "claims")) return claims(argv[1], argv[3]), 0;
    if (argc > 4 && !std::strcmp(argv[2], "judge")) return judge(argv[1], std::atoi(argv[3]), std::atoi(argv[4])), 0;
    std::printf("structure_check GAMES collect FROM TO NODES | FILE learn FILE2 [OUT] | FILE claims FILE2 | FILE judge COUNT NODES\n");
    return 1;
}
