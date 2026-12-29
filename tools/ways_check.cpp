// "Why this way?" (src/ways.h): is the other move really worse, and does what is
// said to come later come in Stockfish's lines, too?
//
//   ways_check games.txt [--skip n] [--seconds n] [--threads n] [--show]
//
//   worse   the other move is worse by Stockfish as well (0.02 points or more)
//   later   a few moves later, the same imbalance speaks more for the side
//           after the best move than after the other one, in Stockfish's lines
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"
#include "ways.h"
#include "words.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0;
    int seconds = 60, threads = 11;
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--seconds") seconds = std::atoi(argv[++i]);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip}, last{skip};
    std::mutex print;
    int looked[3] = {}, told[3] = {}, reasons[9] = {}, worse[9] = {}, later = 0;
    const auto began = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(128);
        for (std::size_t g; std::chrono::steady_clock::now() - began < std::chrono::seconds(seconds) && (g = next++) < games.size();) {
            last = std::max<std::size_t>(last, g);
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            Board b;
            std::mt19937 r(unsigned(g) * 7 + 3);
            const int early = 10 + int(r() % 25);
            // The first position from there on where something has to be done.
            for (std::size_t i = 0; i < moves.size(); ++i) {
                const Move m = parse_san(b, moves[i], error);
                if (m.is_null()) break;
                b.make_move(m);
                if (int(i) < early || is_over(b)) continue;
                tt.clear();
                Way::Job job = Way::THREAT;
                Move threat;
                if (b.in_check()) job = Way::CHECK;
                else if (!m.is_capture()) {
                    if (i % 3) continue;
                    const auto now = plan_lines(look(b, 200000, 1, tt)), pass = plan_lines(look(pass_from(b), 200000, 1, tt));
                    if (now.empty() || pass.empty() || points(now[0].score) + points(pass[0].score) - 1 < 0.1) continue;
                    threat = pass[0].moves[0];
                }
                const auto best = plan_lines(look(b, 1500000, 1, tt));
                if (best.empty() || best[0].moves.empty() || best[0].score.mateIn) break;
                if (threat.is_null() && job != Way::CHECK) {
                    if (best[0].moves[0].to() != m.to()) continue;
                    job = Way::TAKE_BACK;
                }
                WayFinder f(b, best[0].moves, threat);
                while (!f.done()) f.answer(plan_lines(look(f.position(), f.nodes(), 1, tt)));
                std::string out;
                bool bad = false, comes = true;
                if (const auto& way = f.result()) {
                    sf.forget();
                    const auto after = [&](Move x) { const Board at = played(b, {x}); return is_over(at) ? PlanLine{} : sf.look(at, 700000)[0]; };
                    const PlanLine a = after(way->best), z = after(way->other);
                    const double loss = points(z.score) - points(a.score);
                    bad = loss >= 0.02;
                    if (way->reasons[0] == Way::LATER) {
                        const auto sum = [&](Move first, const PlanLine& l) {
                            std::vector<Move> line = joined(first, l.moves);
                            if (int(line.size()) > WayFinder::SOON) line.resize(WayFinder::SOON);
                            double all = 0;
                            for (const Imbalance& x : balance_of(played(b, to_quiet_end(b, line))).all) if (x.kind == way->what.kind) all += x.good == b.side_to_move() ? x.worth : -x.worth;
                            return all;
                        };
                        comes = sum(way->best, a) - sum(way->other, z) >= 8;
                    }
                    if (show) out = "\n" + b.fen() + "  after " + moves[i] + (bad ? "" : "  NOT WORSE") + (way->reasons[0] == Way::LATER ? std::string("  LATER ") + imbalance_name(way->what.kind) + (way->have ? " mine" : " theirs") + " holds " + std::to_string(int(way->holds)) : "") + (comes ? "" : "  NEVER COMES") + " (" + std::to_string(way->loss).substr(0, 5) + ", Stockfish " + std::to_string(loss).substr(0, 5) + ")\n  " + move_text(b, way->best) + ": " + way->text + "\n";
                }
                std::lock_guard lock(print);
                ++looked[job];
                if (const auto& way = f.result()) {
                    ++told[job];
                    for (const Way::Reason x : way->reasons) ++reasons[x], worse[x] += bad;
                    if (way->reasons[0] == Way::LATER) later += comes;
                }
                std::printf("%s", out.c_str());
                break;
            }
        }
    });
    for (auto& t : pool) t.join();
    constexpr const char* JOBS[] = {"taking back", "a check", "a threat"};
    constexpr const char* REASONS[] = {"doubled", "alone", "cover", "file", "center", "pinned", "takes", "pair", "later"};
    std::printf("\ngames up to %zu\n", std::size_t(last));
    for (int j = 0; j < 3; ++j) std::printf("%-12s told in %d of %d\n", JOBS[j], told[j], looked[j]);
    for (int k = 0; k < 9; ++k) if (reasons[k]) std::printf("  %-8s worse in %d of %d%s\n", REASONS[k], worse[k], reasons[k], k == Way::LATER ? (", comes in " + std::to_string(later)).c_str() : "");
}
