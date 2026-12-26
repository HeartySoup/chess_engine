// Is it true what the explanation of a position says (src/commentary.h)?
// Takes positions from games between people, one of each, and asks Stockfish
// about every reason that the explanation gives.
//
//   commentary_check GAMES [--skip N] [--positions N] [--threads N] [--show] [--wrong]
//
// GAMES is from tools/human_games.py. --show prints every explanation, and
// --wrong what Stockfish doesn't agree with.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "commentary.h"
#include "play_out.h"
#include "quiet.h"
#include "review.h"
#include "stockfish.h"
#include "words.h"

namespace {
constexpr int SF_NODES = 500000;
double points(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1.0 : 0.0) : points_for_score(s.cp); }

// What the side to move at `b` can expect after these moves (a null move is a pass).
double after(const Board& b, const std::vector<Move>& moves, Stockfish& sf) {
    Board at = b;
    for (Move m : moves) {
        if (!m.is_null()) { at.make_move(m); continue; }
        at.make_null_move();
        Board fresh;
        fresh.set_fen(at.fen());
        at = fresh;
    }
    double p = 0.5;
    if (over(at)) p = at.in_check() ? 0 : 0.5;
    else if (const auto lines = sf.look(at, SF_NODES); !lines.empty()) p = points(lines[0].score);
    return at.side_to_move() == b.side_to_move() ? p : 1 - p;
}

struct Count { int all = 0, right = 0, answers = 0; };
constexpr const char* NAMES[] = {"another move is worse", "threatens", "the other side wants", "too early", "about as good", "loses or misses material", "wins material in the end"};
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 100;
    int threads = 12;
    bool show = false, wrong = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else if (a == "--wrong") wrong = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip};
    const std::size_t end = std::min(games.size(), skip + most);
    std::mutex writing;
    Count counts[Claim::COUNT];
    int positions = 0, silent = 0, looks = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            Stockfish sf;
            for (std::size_t k; (k = next++) < end;) {
                std::istringstream words(games[k]);
                std::string w;
                std::vector<std::string> moves;
                for (int i = 0; words >> w; ++i) if (i >= 3) moves.push_back(w);
                if (moves.size() < 30) continue;
                std::mt19937 random(unsigned(k) + 1);
                const std::size_t ply = std::min<std::size_t>(12 + random() % 50, moves.size() - 5);
                Board b;
                std::string error;
                bool ok = true;
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    if (m.is_null()) ok = false; else b.make_move(m);
                }
                if (!ok || over(b)) continue;
                tt.clear();
                sf.forget();
                const SearchReport first = look(b, PlanBuilder::LOOK, 5, tt);
                Commentator c(b, play_out(b, {first.pv[0]}, PlanBuilder::PLAY[0], tt));
                int n = 0;
                while (!c.done()) { c.answer(plan_lines(look(c.position(), c.nodes(), c.line_count(), tt))); ++n; }
                const Commentary& r = c.result();
                std::string text = "\n### " + b.fen() + "\n", notes;
                for (const auto* parts : {&r.position, &r.reasons, &r.instead, &r.plans, &r.outcome}) { for (const auto& p : *parts) text += "  - " + p.text + "\n"; text += "\n"; }
                for (const auto& s : r.steps) text += "  " + s.name + " " + s.does + "\n";
                Count here[Claim::COUNT];
                for (const Claim& claim : c.claims()) {
                    const double best = after(b, claim.other, sf);
                    bool right = false, answer = true;
                    std::string numbers;
                    const std::vector<Move> without(claim.moves.begin(), claim.moves.end() - 1);
                    if (claim.kind == Claim::LOSES || claim.kind == Claim::WINS) {
                        // How Stockfish plays it: does the material change hands?
                        const auto played = [&](Move m) {
                            Board at = b;
                            at.make_move(m);
                            std::vector<Move> line{m};
                            if (over(at)) return line;
                            const auto lines = sf.look(at, SF_NODES);
                            if (!lines.empty()) line.insert(line.end(), lines[0].moves.begin(), lines[0].moves.end());
                            return line;
                        };
                        const std::vector<Move> good = played(claim.other[0]);
                        int amount = 0;
                        if (claim.kind == Claim::LOSES) amount = material_cost(b, good, played(claim.moves[0]));
                        right = claim.kind == Claim::LOSES ? amount >= 90 : !tell(b, to_quiet_end(b, good), 0).empty();
                        numbers = std::to_string(amount);
                    } else if (claim.kind == Claim::EQUAL) {
                        const double other = after(b, claim.moves, sf);
                        right = other >= best - 0.04;
                        numbers = std::to_string(best) + " " + std::to_string(other);
                    } else {
                        const double made = after(b, claim.moves, sf), free = after(b, without, sf);
                        numbers = std::to_string(best) + " " + std::to_string(free) + " " + std::to_string(made);
                        answer = made <= free + 0.03;  // it's a good answer
                        if (claim.kind == Claim::THREAT) { right = made >= best + 0.06; answer = true; }
                        else right = free <= best - 0.02;
                    }
                    ++here[claim.kind].all;
                    here[claim.kind].right += right;
                    here[claim.kind].answers += answer;
                    if (!right || !answer) {
                        notes += std::string("  ") + (right ? "ANSWER " : "WRONG ") + NAMES[claim.kind] + ":";
                        for (Move m : claim.moves) notes += " " + m.to_uci();
                        notes += "  " + numbers + "\n";
                    }
                }
                const std::lock_guard lock(writing);
                ++positions;
                looks += n;
                silent += r.reasons.empty();
                for (int i = 0; i < Claim::COUNT; ++i) { counts[i].all += here[i].all; counts[i].right += here[i].right; counts[i].answers += here[i].answers; }
                if (show || (wrong && !notes.empty())) std::printf("%s\n%s", text.c_str(), notes.c_str());
            }
        });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %.1f looks each, %d without a reason\n", positions, double(looks) / std::max(1, positions), silent);
    for (int i = 0; i < Claim::COUNT; ++i)
        if (counts[i].all) std::printf("  %-28s %3d of %3d = %.0f%%   the answer to it is good: %.0f%%\n", NAMES[i], counts[i].right, counts[i].all, 100.0 * counts[i].right / counts[i].all, 100.0 * counts[i].answers / counts[i].all);
}
