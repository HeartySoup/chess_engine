// "What on the board points to the best move?" (src/clues.h): does Stockfish
// see it like that, too?
//
//   clue_check games.txt [--skip n] [--seconds n] [--threads n] [--show]
//
//   turns   without the thing, the best move is worse than one of the others
//   strong  ... and the answer that is named is one of the best there
//   fails   (protects, keeps out) but on the real board it's worse than others
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "clues.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"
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
    constexpr const char* NAMES[] = {"protects", "keeps out", "shuts a line", "own piece in the way", "has gone past", "is the target", "their king is there", "(not told)"};
    int looked = 0, ahead = 0, told = 0, of[8] = {}, turns[8] = {}, strong[8] = {}, fails[8] = {}, right[8] = {};
    int late = 0, lateRight = 0;
    double spent = 0;
    const auto began = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; std::chrono::steady_clock::now() - began < std::chrono::seconds(seconds) && (g = next++) < games.size();) {
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            Board b;
            std::mt19937 r(unsigned(g) * 11 + 5);
            const int at = 12 + int(r() % 40);
            for (int i = 0; i < at && i < int(moves.size()); ++i) {
                const Move m = parse_san(b, moves[i], error);
                if (m.is_null()) break;
                b.make_move(m);
            }
            if (is_over(b)) continue;
            tt.clear();
            const auto lines = plan_lines(look(b, 4000000, 5, tt));
            if (lines.size() < 2 || lines[0].score.mateIn || std::abs(lines[0].score.cp) > 600) continue;
            std::vector<Move> best;
            for (const PlanLine& l : lines) best.push_back(l.moves[0]);
            ClueFinder f(b, best);
            double nodes = 0;
            while (!f.done()) nodes += f.nodes(), f.answer(plan_lines(look(f.position(), f.nodes(), 1, tt)));
            std::string out = "\n" + b.fen() + "  " + std::to_string(g) + "  " + to_san(b, best[0]) + "\n";
            struct Seen { int how; bool turns, strong, fails, later; };
            std::vector<Seen> seen;
            int n = 0;
            for (const Clue& c : f.result()) {
                if (c.how == Clue::NONE && !show) continue;
                sf.forget();
                const auto value = [&](const Board& x, Move m) { const Board a = played(x, {m}); return is_over(a) ? a.in_check() ? 1.0 : 0.5 : 1 - points(sf.look(a, 500000)[0].score); };
                const double other = value(c.changed, c.rival);
                Board there = played(c.changed, {best[0]}), changed = c.changed; const Board here = played(b, {best[0]});
                const double most = points(sf.look(there, 500000)[0].score);
                Seen x{int(c.how), 1 - most < other - 0.02, value(there, c.answer) >= most - 0.04, true, c.replies.size() > 1};
                if (c.how == Clue::GUARDS || c.how == Clue::COVERS || x.later) x.fails = value(here, c.answer) <= points(sf.look(here, 500000)[0].score) - 0.02;
                if (c.how == Clue::TARGET || c.how == Clue::PAST) x.strong = true;  // (nothing is said about it)
                seen.push_back(x);
                n += c.how != Clue::NONE;
                char line[900];
                std::snprintf(line, sizeof line, "  %s%.3f %.3f %s: %s\n", x.turns && x.strong && x.fails ? "" : x.turns ? "WRONG ANSWER " : "WRONG ", c.lead, c.sure, (std::string(NAMES[c.how]) + (x.later ? " later" : "")).c_str(),
                              c.how == Clue::NONE ? (piece_on_text(b, c.at) + ", answer " + to_san(there, c.answer) + ", then rather " + to_san(changed, c.rival)).c_str() : c.text.c_str());
                out += line;
            }
            std::lock_guard lock(print);
            last = std::max<std::size_t>(last, g);
            ++looked, ahead += f.lead() >= ClueFinder::AHEAD, told += n > 0, spent += nodes;
            for (const Seen& x : seen) if (x.later) ++late, lateRight += x.turns && x.strong && x.fails;
            for (const Seen& x : seen) ++of[x.how], turns[x.how] += x.turns, strong[x.how] += x.strong, fails[x.how] += x.fails, right[x.how] += x.turns && x.strong && x.fails;
            if (show && !seen.empty()) std::fputs(out.c_str(), stdout);
        }
    });
    for (auto& t : pool) t.join();
    std::printf("\ngames %d to %d: %d positions, the best move stands out in %d, a clue in %d; %.1fM nodes each\n", int(skip), int(last), looked, ahead, told, spent / 1e6 / std::max(1, looked));
    int all = 0, good = 0;
    for (int i = 0; i < 8; ++i) if (of[i]) {
        std::printf("  %-22s right %d of %d  (turns %d, strong %d, fails %d)\n", NAMES[i], right[i], of[i], turns[i], strong[i], fails[i]);
        if (i != Clue::NONE) all += of[i], good += right[i];
    }
    std::printf("  (a move later)         right %d of %d\n", lateRight, late);
    std::printf("  told                   right %d of %d\n", good, all);
}
