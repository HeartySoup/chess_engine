// "Now the bishop on c8 covers b7: after 17. Rb7 it could take the rook." Is
// that why it isn't played at once? Measured in Stockfish's lines: what does
// the later move cost if it's played now, when build_up.h names a reason, and
// when it doesn't?
//
//   build_check POSITIONS [HOW_MANY [EXAMPLES]]
//   build_check POSITIONS pawns [HOW_MANY]   plans against a weak pawn
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "board_labels.h"
#include "build_up.h"
#include "explain.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "search.h"
#include "sights.h"
#include "squares.h"
#include "stockfish.h"
#include "tt.h"
#include "words.h"

// "Attack the weak pawn on c7": our engine's line goes at it with this many
// moves. Does Stockfish's, too?
int pawns(const char* file, std::size_t most) {
    init_attack_tables();
    struct Case { Board b; std::vector<Move> line; Square pawn; };
    std::vector<Case> all;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) {
        std::istringstream words(l);
        std::string game, cp, fen, m;
        std::getline(words, game, '\t'), std::getline(words, cp, '\t'), std::getline(words, fen, '\t');
        Case c;
        if (std::abs(std::atoi(cp.c_str())) > 400 || !c.b.set_fen(fen) || c.b.in_check()) continue;
        Board at = c.b;
        while (words >> m) { const Move x = parse_uci(at, m); if (x.is_null()) break; c.line.push_back(x), at.make_move(x); }
        if (c.line.size() < 9) continue;
        c.line.resize(9);
        for (const Sight& s : sights_of(c.b, c.b.side_to_move()))
            if (s.kind == Sight::WEAK_PAWN && s.good == c.b.side_to_move()) c.pawn = Square(std::countr_zero(s.about)), all.push_back(c);
    }
    std::shuffle(all.begin(), all.end(), std::mt19937(3));
    if (all.size() > most) all.resize(most);
    int count[4][4] = {};
    std::atomic<std::size_t> next{0};
    std::mutex lock;
    std::vector<std::thread> threads;
    for (int t = 0; t < 11; ++t) threads.emplace_back([&] {
        TranspositionTable tt(16);
        for (std::size_t i; (i = next++) < all.size();) {
            const Case& c = all[i];
            tt.clear();
            SearchLimits limits;
            limits.nodes = 1000000;
            std::atomic<bool> stop{false};
            SearchReport r{};
            search(c.b, limits, SearchOptions{}, tt, stop, [&](const SearchReport& x) { r = x; });
            std::vector<Move> ours = r.pv;
            if (ours.size() > 9) ours.resize(9);
            const auto n = [&](const std::vector<Move>& line) { return std::min<int>(3, int(pressure_on(c.b, line, c.pawn).moves.size())); };
            const std::lock_guard guard(lock);
            ++count[n(ours)][n(c.line)];
            // For a closer look: what sets the good ones apart?
            if (n(ours) >= 1 && std::getenv("ROWS")) {
                const BuildUp u = pressure_on(c.b, ours, c.pawn);
                const Board then = played(c.b, ours);
                std::fprintf(stderr, "%d\t%d\t%d\t%d\t%d\t%d\t%d\n", n(ours), n(c.line), u.moves[0] == ours[0], u.count.empty(), count_attackers(c.b, c.pawn, c.b.side_to_move()) - count_attackers(c.b, c.pawn, opposite(c.b.side_to_move())),
                    count_attackers(then, c.pawn, c.b.side_to_move()) - count_attackers(then, c.pawn, opposite(c.b.side_to_move())), ours[0] == c.line[0]);
            }
        }
    });
    for (std::thread& t : threads) t.join();
    std::printf("%zu weak pawns. Moves against it in our line, and in Stockfish's:\n        none   one   two  more\n", all.size());
    for (int k = 0; k < 4; ++k) {
        int sum = 0;
        for (const int n : count[k]) sum += n;
        std::printf("  %d:", k);
        for (const int n : count[k]) std::printf(" %5.0f%%", 100.0 * n / std::max(1, sum));
        std::printf("  of %d\n", sum);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[2]) == "pawns") return pawns(argv[1], argc > 3 ? std::atoi(argv[3]) : 1000);
    if (argc < 2) { std::printf("build_check POSITIONS [HOW_MANY [EXAMPLES]]\n"); return 1; }
    init_attack_tables();
    const std::size_t most = argc > 2 ? std::atoi(argv[2]) : 600;
    int examples = argc > 3 ? std::atoi(argv[3]) : 20;
    struct Case { Board b; std::vector<Move> line; std::size_t goal; BuildUp up; Move now; };
    std::vector<Case> all, with, without;
    std::ifstream in(argv[1]);
    int lines = 0, steps = 0, waits = 0, goals = 0;
    for (std::string l; std::getline(in, l);) {
        std::istringstream words(l);
        std::string game, cp, fen, m;
        std::getline(words, game, '\t'), std::getline(words, cp, '\t'), std::getline(words, fen, '\t');
        Case c;
        if (std::abs(std::atoi(cp.c_str())) > 400 || !c.b.set_fen(fen) || c.b.in_check()) continue;
        Board at = c.b;
        while (words >> m) { const Move x = parse_uci(at, m); if (x.is_null()) break; c.line.push_back(x), at.make_move(x); }
        if (c.line.size() < 9) continue;
        ++lines;
        // The moves a plan is about: a piece or pawn that goes forward, and takes nothing.
        for (std::size_t g = 4; g <= 8; g += 2) {
            const Board then = played(c.b, {c.line.begin(), c.line.begin() + std::ptrdiff_t(g)});
            const Color us = c.b.side_to_move();
            if (c.line[g].is_capture() || type_of(then.piece_on(c.line[g].from())) == KING || relative_rank(us, c.line[g].to()) < 3 || relative_rank(us, c.line[g].to()) <= relative_rank(us, c.line[g].from())) continue;
            Case k = c;
            k.goal = g, k.up = build_up(c.b, c.line, g);
            ++goals, steps += !k.up.steps.empty(), waits += !k.up.wait.empty();
            MoveList legal;
            generate_legal_moves(c.b, legal);
            for (const Move x : legal) if (x.from() == c.line[g].from() && x.to() == c.line[g].to()) k.now = x;
            if (!k.now.is_null()) (k.up.wait.empty() ? without : with).push_back(k);
            all.push_back(k);
            break;
        }
    }
    std::printf("%d lines, %d with such a move later on: told what leads up to it in %.0f%%, why not at once in %.0f%%\n", lines, goals, 100.0 * steps / goals, 100.0 * waits / goals);
    std::mt19937 random(5);
    std::shuffle(all.begin(), all.end(), random), std::shuffle(with.begin(), with.end(), random), std::shuffle(without.begin(), without.end(), random);
    for (const Case& c : all) if (examples > 0 && (!c.up.wait.empty() || !c.up.steps.empty())) {
        --examples;
        std::printf("\n%s\n  ", c.b.fen().c_str());
        Board at = c.b;
        for (std::size_t i = 0; i <= c.goal; ++i) std::printf("%s ", move_text(at, c.line[i]).c_str()), at.make_move(c.line[i]);
        std::printf("\n  wait:  %s\n  steps: %s\n", c.up.wait.c_str(), c.up.steps.c_str());
    }
    for (const auto& [name, cases] : {std::pair{"with a reason named", &with}, std::pair{"without one", &without}}) {
        std::atomic<std::size_t> next{0};
        std::mutex lock;
        double lost = 0;
        int n = 0, bad = 0, fine = 0;
        std::vector<std::thread> threads;
        for (int t = 0; t < 10; ++t) threads.emplace_back([&, cases = cases] {
            Stockfish sf;
            for (std::size_t i; (i = next++) < std::min(most, cases->size());) {
                const Case& c = (*cases)[i];
                sf.forget();
                const auto best = sf.look(c.b, 200000), now = sf.look(played(c.b, {c.now}), 200000);
                if (best.empty() || now.empty()) continue;
                LineScore back = now[0].score;
                back.cp = -back.cp, back.mateIn = -back.mateIn;
                const double loss = win_chances(best[0].score) - win_chances(back);
                const std::lock_guard guard(lock);
                ++n, lost += loss, bad += loss >= 0.08, fine += loss < 0.03;
            }
        });
        for (std::thread& t : threads) t.join();
        std::printf("%-20s %4d: played at once it costs %.3f points; at least 0.08 in %.0f%%, next to nothing in %.0f%%\n", name, n, lost / n, 100.0 * bad / n, 100.0 * fine / n);
    }
}
