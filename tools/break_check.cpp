// Is it true what the longer plan says a pawn break wins ("you take on c4 and
// win a pawn", "Bxd3 wins the queen": see plan_why.h)? Takes positions from
// games between people, every sensible pawn break in them, and asks Stockfish.
//
//   break_check GAMES [--skip N] [--games N] [--threads N]
//
// A claim is right if the material is really won in Stockfish's own line, and
// the position is no worse than right after the break. Whether the break is the
// right plan is another question: recap_check --plan.
//
// 900 games (human_games5, 400 to 1300): a pawn 150 of 171, a piece 13 of 15.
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
#include "words.h"

namespace {

constexpr int AS_GOOD = 60, PER_GAME = 3, PER_POSITION = 2;

int number(const PlanLine& l) { return l.score.mateIn > 0 ? 3000 : l.score.mateIn < 0 ? -3000 : std::clamp(l.score.cp, -3000, 3000); }

int material(const Board& b, Color us) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900};
    int d = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) d += VALUE[int(t)] * (std::popcount(b.pieces(us, t)) - std::popcount(b.pieces(opposite(us), t)));
    return d;
}

// What has been won, compared to `start`, once the captures are over.
int won_in(const Board& start, Board at, const std::vector<Move>& line, Color us) {
    int won = 0;
    for (std::size_t k = 0; k < line.size() && k < 9; ++k) {
        if (!is_legal(at, line[k])) break;
        at.make_move(line[k]);
        won = material(at, us) - material(start, us);
        if (k >= 2 && !line[k].is_capture() && (k + 1 >= line.size() || !line[k + 1].is_capture())) break;
    }
    return won;
}

PlanWhy told_about(const Board& b, Move m) {
    GamePlan plan;
    plan.start = b, plan.side = b.side_to_move(), plan.line = {m}, plan.purpose = 0;
    Idea idea;
    idea.kind = IdeaKind::PAWN_BREAK, idea.moves = {m};
    plan.ideas = {idea};
    PlanStory story;
    story.about = PlanStory::IDEA;
    return why_plan(plan, story, plan.line);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("break_check GAMES [--skip N] [--games N] [--threads N]\n"); return 1; }
    std::size_t skip = 0, most = 400;
    int threads = 10;
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        (a == "--skip" ? skip : most) = a == "--threads" ? most : std::size_t(std::atoi(argv[i + 1]));
        if (a == "--threads") threads = std::atoi(argv[i + 1]);
    }
    init_attack_tables();
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);

    std::atomic<std::size_t> next{skip};
    std::mutex mutex;
    int breaks = 0, said = 0, all[2] = {}, right[2] = {};  // a pawn, a piece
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
            for (int again = 0; again < PER_GAME; ++again) {
                Board b;
                bool ok = true;
                const std::size_t ply = 12 + r() % std::min<std::size_t>(45, moves.size() - 20);
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    ok = !m.is_null();
                    if (ok) b.make_move(m);
                }
                if (!ok || is_over(b) || b.in_check()) continue;
                const Color us = b.side_to_move();
                std::vector<Move> tries;
                MoveList legal;
                generate_legal_moves(b, legal);
                for (Move m : legal)
                    if (type_of(b.piece_on(m.from())) == PAWN && !m.is_capture() && !m.is_promotion() && (pawn_attacks(us, m.to()) & b.pieces(opposite(us), PAWN))) tries.push_back(m);
                if (tries.empty()) continue;
                sf.forget();
                const int best = number(sf.look(b, 60000)[0]);
                if (std::abs(best) > 500) continue;
                int used = 0;
                for (Move m : tries) {
                    const Board after = played(b, {m});
                    if (is_over(after) || after.in_check()) continue;
                    const PlanWhy why = told_about(b, m);
                    const int base = -number(sf.look(after, 60000)[0]);
                    if (base < best - AS_GOOD) continue;  // nobody would plan that
                    { std::lock_guard<std::mutex> lock(mutex); ++breaks, said += !why.wins.empty(); }
                    if (why.wins.empty()) continue;
                    if (++used > PER_POSITION) break;
                    for (const std::vector<Move>& win : why.wins) {
                        Board at = b;
                        for (std::size_t k = 0; k + 1 < win.size(); ++k) at = win[k].is_null() ? pass_from(at) : played(at, {win[k]});
                        const int kind = win[win.size() - 2].is_null() ? 0 : 1;
                        const Board end = played(at, {win.back()});
                        int now = 3000, won = 9999;
                        if (!is_over(end)) {
                            const PlanLine l = sf.look(end, 100000)[0];
                            now = -number(l);
                            won = won_in(b, at, joined(win.back(), l.moves), us);
                        }
                        const bool fine = won >= (kind ? 180 : 80) && now >= base - 30;
                        std::lock_guard<std::mutex> lock(mutex);
                        ++all[kind], right[kind] += fine;
                        if (!fine) std::printf("%s  %s: %d before, then %d, won %d | %s\n", b.fen().c_str(), line_to_san(b, {m}).c_str(), base, now, won, why.gain.c_str());
                    }
                }
            }
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d pawn breaks, something is won in %d\n  a pawn   %d of %d\n  a piece  %d of %d\n", breaks, said, right[0], all[0], right[1], all[1]);
}
