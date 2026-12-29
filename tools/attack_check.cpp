// Is it true what the longer plan says an attack on the king threatens ("then
// the threat is Qxg2#", "... which wins the rook on d8": see plan_why.h)? Takes
// positions from games between people where the king can be attacked, and asks
// Stockfish for the line, and then about the threat.
//
//   attack_check GAMES [--skip N] [--games N] [--threads N] [--show]
//
// The threat is played while the other side does nothing. It's right if that
// really mates, or the piece is really won once the captures are over. Whether
// the attack is the right plan is another question: recap_check --plan.
//
// 3200 games (human_games6, 7 and 8): mate 13 of 13, a piece 47 of 48.
#include <algorithm>
#include <atomic>
#include <bit>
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
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "plan_why.h"
#include "squares.h"
#include "stockfish.h"
#include "theme.h"
#include "words.h"

namespace {

int material(const Board& b, Color us) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900};
    int d = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) d += VALUE[int(t)] * (std::popcount(b.pieces(us, t)) - std::popcount(b.pieces(opposite(us), t)));
    return d;
}

// What `line` wins from here, once the captures are over.
int won_by(const Board& start, const std::vector<Move>& line, Color us) {
    Board at = start;
    int won = 0;
    for (std::size_t k = 0; k < line.size() && k < 10; ++k) {
        at.make_move(line[k]);
        won = material(at, us) - material(start, us);
        if (k >= 2 && !line[k].is_capture() && (k + 1 >= line.size() || !line[k + 1].is_capture())) break;
    }
    return won;
}

// The plan, as if the engine's games had all gone for the king with these moves.
PlanWhy told_about(const Board& b, const std::vector<Move>& line) {
    GamePlan plan;
    plan.start = b, plan.side = b.side_to_move(), plan.line = line, plan.purpose = 0;
    Idea idea;
    idea.kind = IdeaKind::ATTACK_KING;
    for (std::size_t k = 0; k < line.size(); k += 2) idea.moves.push_back(line[k]);
    plan.ideas = {idea};
    PlanStory story;
    story.about = PlanStory::IDEA;
    return why_plan(plan, story, line);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("attack_check GAMES [--skip N] [--games N] [--threads N] [--show]\n"); return 1; }
    std::size_t skip = 0, most = 500;
    int threads = 10;
    bool show = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--show") show = true;
        else if (i + 1 < argc) {
            const int n = std::atoi(argv[++i]);
            if (a == "--skip") skip = std::size_t(n);
            else if (a == "--games") most = std::size_t(n);
            else if (a == "--threads") threads = n;
        }
    }
    init_attack_tables();
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);

    std::atomic<std::size_t> next{skip};
    std::mutex mutex;
    int kings = 0, plans = 0, all[2] = {}, right[2] = {};  // mate, a piece
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            if (moves.size() < 30) continue;
            std::mt19937 r(unsigned(g) * 7 + 5);
            Board b;
            bool ok = true;
            const std::size_t ply = 16 + r() % std::min<std::size_t>(40, moves.size() - 24);
            for (std::size_t i = 0; i < ply && ok; ++i) {
                const Move m = parse_san(b, moves[i], error);
                ok = !m.is_null();
                if (ok) b.make_move(m);
            }
            if (!ok || is_over(b) || b.in_check()) continue;
            const Color us = b.side_to_move();
            if (!b.pieces(us, QUEEN)) continue;
            sf.forget();
            const PlanLine best = sf.look(b, 100000)[0];
            if (best.score.mateIn || std::abs(best.score.cp) > 600) continue;
            const std::vector<Move> line(best.moves.begin(), best.moves.begin() + std::ptrdiff_t(std::min<std::size_t>(14, best.moves.size())));
            // Only where the plan could be about the king: something has to be wrong with it.
            const std::vector<Theme> themes = find_themes(b, us, {line});
            if (std::none_of(themes.begin(), themes.end(), [](const Theme& t) { return t.kind == Theme::KING; })) continue;
            const PlanWhy why = told_about(b, line);
            { std::lock_guard<std::mutex> lock(mutex); ++kings, plans += !why.goal.empty(); }
            if (why.goal.empty()) continue;
            bool fine = true;
            if (!why.threat.empty()) {
                Board at = b;
                for (std::size_t k = 0; k + 1 < why.threat.size(); ++k) at = why.threat[k].is_null() ? pass_from(at) : played(at, {why.threat[k]});
                const Board end = played(at, {why.threat.back()});
                if (is_over(end)) fine = end.in_check();
                else {
                    const PlanLine l = sf.look(end, 150000)[0];
                    fine = l.score.mateIn < 0 || (!why.threatMate && won_by(at, joined(why.threat.back(), l.moves), us) >= 180);
                }
                const int kind = why.threatMate ? 0 : 1;
                std::lock_guard<std::mutex> lock(mutex);
                ++all[kind], right[kind] += fine;
            }
            if (!show && fine) continue;
            std::lock_guard<std::mutex> lock(mutex);
            std::printf("%s%s  %s\n  %s %s\n  %s\n  %s\n", fine ? "" : "WRONG ", b.fen().c_str(), line_to_san(b, line).c_str(), why.goal.c_str(), why.how.c_str(), why.why.c_str(), why.gain.c_str());
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d kings that can be attacked, the line does it in %d\n  threatens mate     %d of %d right\n  threatens a piece  %d of %d right\n", kings, plans, right[0], all[0], right[1], all[1]);
}
