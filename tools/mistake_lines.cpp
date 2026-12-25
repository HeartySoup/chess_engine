// Saves what both engines, ours and Stockfish, make of mistakes that people
// really made: how the game goes on after the best move, after the mistake,
// and if the player had simply passed. This is the slow part. mistake_check
// then judges the explanations from the file, in seconds.
//
//   mistake_lines GAMES OUT [--games N] [--skip N] [--threads N]
//
// GAMES is from human_games.py. One mistake per game, that costs 0.1 points or
// more. The file, for each mistake:
//
//   M id lost fen          before the mistake; what it cost, by our engine
//   played move
//   last move fen          the move before it, and the position before that
//   tactic after|instead moves    a clear win: in the answer to the mistake, or missed
//   my / their moves       our plans: the best move played out, and the answer to the mistake
//   best / bad moves       ... the second opinion, both from before the mistake
//   pass moves             ... and if the player had passed
//   sf_best / sf_bad / sf_pass moves    the same by Stockfish
//   sf_points before after pass         what Stockfish expects for the player, 0 to 1
//   told kind text         what the card says now
//   idea missed kind worth sf_worth     the reason, if it's an idea
//   passing kind move after passed best    what the pass test says (PassTest::Kind),
//                          and what Stockfish expects for the player: when the
//                          answer is played after the mistake, and after a
//                          pass (-1 if it can't be), and after a pass at best
//   sf_best2 / sf_bad2 moves    Stockfish once more: it doesn't always agree with itself
//   end

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "stockfish.h"
#include "play_out.h"
#include "quiet.h"
#include "real_mistakes.h"
#include "why_lost.h"

namespace {
constexpr int SF_NODES = 150000, SF_AGAIN = 250000;  // per move

std::vector<Move> sf_play_out(const Board& start, std::vector<Move> moves, Stockfish& sf, int nodes = SF_NODES) {
    Board b = start;
    for (Move m : moves) b.make_move(m);
    while (int(moves.size()) < PLIES && !over(b)) {
        const auto lines = sf.look(b, nodes);
        if (lines.empty()) break;
        moves.push_back(lines[0].moves[0]);
        b.make_move(moves.back());
    }
    return moves;
}
// What the side to move can expect.
double sf_points(const Board& b, Stockfish& sf) {
    if (over(b)) return b.in_check() ? 0 : 0.5;
    const auto lines = sf.look(b, 500000);
    return lines.empty() ? 0.5 : points(lines[0].score);
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file, outFile;
    int threads = 14;
    std::size_t most = 1000000, skip = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--games" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else (file.empty() ? file : outFile) = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) games.push_back(line);
    const std::size_t end = std::min(games.size(), skip + most);
    std::ofstream out(outFile, std::ios::binary);
    std::mutex writing;
    std::atomic<std::size_t> next{skip};
    std::atomic<int> count{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            Stockfish sf;
            for (std::size_t k; (k = next++) < end;) {
                tt.clear();
                std::mt19937 random(unsigned(k) + 1);
                const std::optional<Mistake> mistake = human_mistake(games[k], random, tt, QuietMistake::LEAST_LOST);
                if (!mistake) continue;
                sf.forget();
                const Board& b = mistake->before;
                const Move m = mistake->played;
                Board after = b, passed;
                after.make_move(m);
                std::string text = "M " + mistake->id + " " + std::to_string(mistake->lost) + " " + b.fen() + "\nplayed " + m.to_uci() + "\n";
                if (mistake->earlier) text += "last " + mistake->last.to_uci() + " " + mistake->earlier->fen() + "\n";
                std::vector<Move> tactic = tactic_after(b, m, tt);
                if (!tactic.empty()) text += "tactic after" + moves_text(tactic) + "\n";
                else if (mistake->earlier && !(tactic = tactic_after(*mistake->earlier, mistake->last, tt)).empty()) text += "tactic instead" + moves_text(tactic) + "\n";
                else {
                    QuietMistake q(b, m, mistake->lost);
                    while (!q.done()) q.answer(plan_lines(look(q.position(), q.nodes(), q.line_count(), tt)));
                    for (const auto& line : q.best_plan().played) text += "my" + moves_text(line) + "\n";
                    for (const auto& line : q.answer_plan().played) text += "their" + moves_text(line) + "\n";
                    const QuietMistake::Told told = q.told();
                    text += "told " + std::to_string(int(told.kind)) + " " + told.text + "\n";
                    text += "best" + moves_text(!q.second_best().empty() ? q.second_best() : play_out(b, {}, QuietMistake::SECOND_OPINION, tt)) + "\n";
                    text += "bad" + moves_text(!q.second_played().empty() ? q.second_played() : play_out(b, {m}, QuietMistake::SECOND_OPINION, tt)) + "\n";
                    if (told.kind == QuietMistake::Told::PASSING) {
                        const PassTest::Result& r = q.passing();
                        // What the answer leaves the player, there.
                        const auto with = [&](Board at) {
                            const Move same = parse_uci(at, r.answer.to_uci());
                            if (same.is_null()) return -1.0;
                            at.make_move(same);
                            return sf_points(at, sf);
                        };
                        const Board p = passed_position(b);
                        text += "passing " + std::to_string(int(r.kind)) + " " + r.answer.to_uci() + " " + std::to_string(with(after)) + " " + std::to_string(with(p)) + " " + std::to_string(1 - sf_points(p, sf)) + "\n";
                    }
                    text += "sf_best2" + moves_text(sf_play_out(b, {}, sf, SF_AGAIN)) + "\nsf_bad2" + moves_text(sf_play_out(b, {m}, sf, SF_AGAIN)) + "\n";
                    if (told.kind == QuietMistake::Told::REASON) {
                        const QuietReason r = *q.reason();
                        WithoutIdea w(r.missed ? b : after, r.idea);
                        while (!w.done()) w.answer(sf.look(w.position(), SF_NODES, w.line_count()));
                        text += "idea " + std::to_string(r.missed) + " " + std::to_string(int(r.idea.kind)) + " " + std::to_string(r.always ? mistake->lost : r.worth) + " " + std::to_string(w.unavoidable() ? std::max(mistake->lost, w.worth()) : w.worth()) + "\n";
                    }
                }
                double pass = -1;
                if (!b.in_check()) {
                    Board quiet = b;
                    quiet.make_null_move();
                    passed.set_fen(quiet.fen());
                    if (!over(passed)) {
                        for (int n : {100000, QuietMistake::SECOND_OPINION}) text += "pass" + moves_text(play_out(passed, {}, n, tt)) + "\n";
                        text += "sf_pass" + moves_text(sf_play_out(passed, {}, sf)) + "\n";
                        pass = 1 - sf_points(passed, sf);
                    }
                }
                text += "sf_best" + moves_text(sf_play_out(b, {}, sf)) + "\nsf_bad" + moves_text(sf_play_out(b, {m}, sf)) + "\n";
                text += "sf_points " + std::to_string(sf_points(b, sf)) + " " + std::to_string(1 - sf_points(after, sf)) + " " + std::to_string(pass) + "\nend\n";
                const std::lock_guard lock(writing);
                out << text << std::flush;
                ++count;
            }
        });
    for (std::thread& t : pool) t.join();
    std::printf("%zu games, %d mistakes\n", end - std::min(end, skip), count.load());
}
