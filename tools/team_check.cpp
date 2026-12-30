// Who takes part in the plan, and how long does it last (src/teamwork.h)? Stockfish
// is asked the same.
//
//   team_check games.txt [--skip n] [--seconds n] [--threads n] [--seed n] [--play] [--show]
//   team_check --fen "FEN"
//
//   asleep   with the sleeping pieces awake, that side really is better off, by
//            0.3 pawns or more
//   --play   what the engine's own games bring every time (Aim), and whether they
//            go at the king: do 2 of 3 of Stockfish's games, too? (Slower)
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
#include "plan.h"
#include "plan_why.h"
#include "squares.h"
#include "words.h"
#include "play_out.h"
#include "stockfish.h"
#include "teamwork.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file, fen;
    std::size_t skip = 0;
    int seconds = 60, threads = 11, seed = 5;
    bool king = false, show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--seconds") seconds = std::atoi(argv[++i]);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--seed") seed = std::atoi(argv[++i]);
        else if (a == "--fen") fen = argv[++i];
        else if (a == "--play") king = true;
        else if (a == "--show") show = true;
        else file = a;
    }
    const auto run = [](auto& q, TranspositionTable& tt) { while (!q.done()) q.answer(plan_lines(look(q.position(), q.nodes(), q.line_count(), tt))); };
    if (!fen.empty()) {
        Board b;
        if (!b.set_fen(fen)) return std::printf("not a position\n"), 1;
        TranspositionTable tt(128);
        const int cp = plan_lines(look(b, 3000000, 1, tt))[0].score.cp;
        Waker w(b);
        run(w, tt);
        for (const auto* s : {&w.theirs(), &w.ours()}) if (*s) std::printf("%s\n", sleepers_text(b, **s, b.side_to_move(), cp).c_str());
        PlanBuilder p(b, b.side_to_move());
        run(p, tt);
        for (const Aim& a : find_aims(b, p.plan().played)) std::printf("aim %d: %s, soonest %d, %s\n", a.kind, piece_on_text(b, a.at).c_str(), a.soonest, a.team ? whats_on(b, a.team).c_str() : "-");
        if (const auto plan = team_plan(b, p.plan().line, find_aims(b, p.plan().played))) std::printf("%s\n  %s\n  %s\n", plan->goal.c_str(), plan->why.c_str(), plan->together.c_str());
        std::printf("line %s\n", line_to_san(b, p.plan().line).c_str());
        std::printf("at the king: %.0f%% of the moves\n", 100 * king_share(b, p.plan().played));
        for (const auto& l : p.plan().played) std::printf("  %s\n", line_to_san(b, l).c_str());
        return 0;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip};
    std::mutex print;
    int positions = 0, told[2] = {}, right[2] = {}, attacks = 0, also = 0, aims[Aim::COUNT] = {}, brought[Aim::COUNT] = {}, some = 0, plans = 0, rightPlans = 0, plansIf = 0, rightIf = 0;
    constexpr const char* AIMS[] = {"wins a piece", "drives off", "wins a pawn"};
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
            if (moves.size() < 30) continue;
            Board b;
            std::mt19937 r(unsigned(g) * 13 + unsigned(seed));
            const std::size_t ply = std::min<std::size_t>(12 + r() % 40, moves.size() - 8);
            for (std::size_t i = 0; i < ply; ++i) {
                const Move m = parse_san(b, moves[i], error);
                if (m.is_null()) break;
                b.make_move(m);
            }
            if (is_over(b) || b.in_check()) continue;
            tt.clear();
            sf.forget();
            std::ostringstream out;
            if (king) {
                PlanBuilder p(b, b.side_to_move());
                run(p, tt);
                const std::vector<Aim> found = find_aims(b, p.plan().played);
                // The line that is told comes from a longer look, as in the program.
                const std::vector<PlanLine> longer = found.empty() ? std::vector<PlanLine>() : plan_lines(look(b, 6000000, 1, tt));
                const std::vector<Move> line = longer.empty() ? p.plan().line : longer[0].moves;
                // And against each of the other side's best answers?
                std::vector<std::vector<Move>> answers;
                if (!found.empty() && !line.empty() && !is_over(played(b, {line[0]}))) answers = good_answers({line[0]}, plan_lines(look(played(b, {line[0]}), ANSWER_NODES, ANSWERS, tt)));
                const std::vector<Aim> sure = holding(b, found, answers);
                const double share = king_share(b, p.plan().played);
                const bool said = share >= KING_SHARE;
                bool too = false;
                std::vector<bool> ok;
                if (said || !found.empty()) {
                    std::vector<std::vector<Move>> theirs;
                    for (int game = 0; game < 3; ++game) {
                        Board x = b;
                        std::vector<Move> told;
                        while (told.size() < 12 && !is_over(x)) {
                            const auto a = sf.look(x, game == 1 ? 200000 : 400000);
                            if (a.empty()) break;
                            told.push_back(told.empty() && game && !line.empty() ? line[0] : a[0].moves[0]);
                            x.make_move(told.back());
                        }
                        theirs.push_back(told);
                    }
                    if (said) {
                        const double other = king_share(b, theirs);
                        too = other >= 0.4;
                        out << (too ? "  " : "  WRONG ") << "at the king: " << int(100 * share) << "%, Stockfish " << int(100 * other) << "%\n";
                    }
                    for (const Aim& a : found) {
                        int n = 0;
                        for (const auto& l : theirs) n += brings(b, l, a);
                        ok.push_back(n >= 2);
                        out << (n >= 2 ? "  " : "  WRONG ") << AIMS[a.kind] << " " << piece_on_text(b, a.at) << ", share " << int(100 * a.share) << ", soonest " << a.soonest << (brings(b, line, a) ? ", in the line" : ", not in it") << ", answers " << std::count_if(answers.begin(), answers.end(), [&](const auto& l) { return brings(b, l, a); }) << "/" << answers.size() << ": " << n << " of 3\n";
                    }
                }
                // The plan that is told: is all of it right?
                bool whole = false, holds = true;
                if (const auto plan = team_plan(b, line, sure)) {
                    whole = true;
                    for (const Aim& a : plan->aims) for (std::size_t i = 0; i < found.size(); ++i) if (found[i].at == a.at && found[i].kind == a.kind) holds &= ok[i];
                    out << (holds ? "  told: " : "  WRONG told: ") << plan->goal << " " << plan->why << " " << plan->together << "\n";
                }
                // Only against the best answer: then Stockfish plays from there on.
                bool ifSo = false, ifRight = true;
                if (!whole && !found.empty() && line.size() >= 3) {
                    const std::vector<Move> before(line.begin(), line.begin() + 3);
                    const Board there = played(b, before);
                    if (!is_over(there)) if (const auto plan = team_plan(b, line, holding(b, found, good_answers(before, plan_lines(look(there, ANSWER_NODES, ANSWERS, tt)))))) {
                        ifSo = true;
                        std::vector<int> times(plan->aims.size(), 0);
                        for (int nodes : {400000, 200000, 300000}) {
                            Board x = there;
                            std::vector<Move> told = before;
                            // (Our second move is Stockfish's own in one of the games.)
                            if (nodes == 300000) told.resize(2), x = played(b, told);
                            while (told.size() < 12 && !is_over(x)) {
                                const auto a = sf.look(x, nodes);
                                if (a.empty()) break;
                                told.push_back(a[0].moves[0]);
                                x.make_move(told.back());
                            }
                            for (std::size_t i = 0; i < times.size(); ++i) times[i] += brings(b, told, plan->aims[i]);
                        }
                        for (int n : times) ifRight &= n >= 2;
                        out << (ifRight ? "  told if: " : "  WRONG told if: ") << plan->goal << " " << plan->why << " " << plan->together << "\n";
                    }
                }
                const std::lock_guard lock(print);
                plansIf += ifSo, rightIf += ifSo && ifRight;
                plans += whole, rightPlans += whole && holds;
                ++positions, attacks += said, also += too, some += said || !found.empty();
                for (std::size_t i = 0; i < found.size(); ++i) ++aims[found[i].kind], brought[found[i].kind] += ok[i];
                if (show && !out.str().empty()) std::printf("%s\n%s", b.fen().c_str(), out.str().c_str()), std::fflush(stdout);
                continue;
            }
            Waker w2(b);
            run(w2, tt);
            int n[2] = {}, ok[2] = {};
            for (int side : {0, 1}) {
                const auto& x = side ? w2.ours() : w2.theirs();
                if (!x) continue;
                const auto score = [&](const Board& at) { const auto a = sf.look(at, 1000000); return a.empty() ? 0 : a[0].score.mateIn ? (a[0].score.mateIn > 0 ? 3000 : -3000) : a[0].score.cp; };
                const int more = (side ? 1 : -1) * (score(awake(b, *x)) - score(b));
                ++n[side], ok[side] += more >= 30;
                out << (more >= 30 ? "  " : "  WRONG ") << x->gain << " / " << more << "  " << sleepers_text(b, *x, b.side_to_move(), 0) << "\n";
            }
            const std::lock_guard lock(print);
            ++positions;
            for (int side : {0, 1}) told[side] += n[side], right[side] += ok[side];
            if (show && !out.str().empty()) std::printf("%s\n%s", b.fen().c_str(), out.str().c_str());
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("games %d to %d: %d positions\n", int(skip), int(next.load()), positions);
    if (king) {
        std::printf("  something to say in %d\n  attack on the king   right %d of %d\n", some, also, attacks);
        std::printf("  plans told           right %d of %d\n", rightPlans, plans);
        std::printf("  if they answer that  right %d of %d\n", rightIf, plansIf);
        for (int k = 0; k < Aim::COUNT; ++k) std::printf("  %-20s right %d of %d\n", AIMS[k], brought[k], aims[k]);
    }
    else std::printf("  theirs asleep        right %d of %d\n  own asleep           right %d of %d\n", right[0], told[0], right[1], told[1]);
}
