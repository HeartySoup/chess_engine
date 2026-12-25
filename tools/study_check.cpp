// Judges what the game study (src/game_study.h) says about mistakes: does
// Stockfish agree? Its lines are in the files of mistake_lines.
//
//   study_check FILE [--skip N] [--mistakes N] [--threads N] [--show]
//
// Each mistake is studied as a game of two moves: the opponent's before it,
// and the mistake. The rules are those of mistake_check. A threat that was
// there before the move must win something for Stockfish, too, if the player
// passes.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "game_study.h"
#include "habits.h"
#include "mistake_cases.h"
#include "play_out.h"

namespace {
struct Count {
    int all = 0, right = 0;
    void add(bool ok) { ++all; right += ok; }
    void print(const std::string& name) const { std::printf("  %-28s %d of %d = %.0f%%\n", name.c_str(), right, all, all ? 100.0 * right / all : 0); }
};
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3);
    std::size_t skip = 0, most = 1000000;
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--mistakes" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--show") show = true;
        else file = a;
    }
    const std::vector<MistakeCase> cases = read_mistakes(file);
    const std::size_t end = std::min(cases.size(), skip + most);
    std::vector<std::optional<StudiedGame>> studied(cases.size());
    std::atomic<std::size_t> next{skip};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t k; (k = next++) < end;) {
                const MistakeCase& c = cases[k];
                if (!c.earlier) continue;
                Game game(*c.earlier);
                game.add_move(game.add_move(Game::ROOT, c.last), c.played);
                GameStudy study(game, c.before.side_to_move() == WHITE);
                while (!study.done()) {
                    if (study.fresh()) tt.clear();
                    study.answer(plan_lines(look(study.position(), study.nodes(), study.line_count(), tt)));
                }
                studied[k] = study.result();
            }
        });
    for (std::thread& t : pool) t.join();

    Count real, allowed, missed, loses, leaves, cause, urgent, threat, noThreat, kinds[MISTAKE_KINDS];
    for (std::size_t k = skip; k < end; ++k) {
        if (!studied[k] || studied[k]->mistakes.empty()) continue;  // too small for the review
        const MistakeCase& c = cases[k];
        const StudiedMistake& m = studied[k]->mistakes[0];
        const bool agrees = c.sfBefore - c.sfAfter >= 0.05;
        real.add(agrees);
        const int cost = material_cost(c.before, c.sfBest, c.sfBad);
        const Board p = c.before.in_check() ? c.before : passed_position(c.before);
        const std::vector<Move> passEnd = c.before.in_check() ? std::vector<Move>() : to_quiet_end(p, c.sfPass);
        bool ok = agrees;
        if (m.allowed || m.missed) {
            ok = agrees && (cost >= 100 || (m.allowed && c.sfAfter <= 0.02) || (m.missed && c.sfBefore >= 0.98));
            (m.allowed ? allowed : missed).add(ok);
            // Does Stockfish win something after a pass, too, and the same thing?
            const std::vector<Move>& l = m.line;
            std::vector<Move> whole = {c.played};
            whole.insert(whole.end(), l.begin(), l.end());
            const Square lost = m.allowed ? lost_piece(c.before, whole, 1) : NO_SQUARE, was = lost == c.played.to() ? c.played.from() : lost;
            const bool then = m.allowed && !passEnd.empty() && (material_won(p, passEnd, 0) >= 100 || c.sfPassPoints <= 0.02) &&
                              ((passEnd[0].from() == l[0].from() && passEnd[0].to() == l[0].to()) || is_taken(p, passEnd, was));
            if (m.allowed && !c.before.in_check()) (m.wasThreat ? threat : noThreat).add(then == m.wasThreat);
            if (m.wasThreat) ok = ok && then;
        } else if (m.loses || m.leaves) {
            ok = cost >= 100;
            (m.loses ? loses : leaves).add(ok);
            if (m.cause) {
                std::vector<Move> whole = {c.played};
                whole.insert(whole.end(), m.line.begin(), m.line.end());
                const Square piece = lost_piece(c.before, whole, 1);
                const std::vector<Move> answer = c.sfBad.empty() ? c.sfBad : to_quiet_end(c.after, {c.sfBad.begin() + 1, c.sfBad.end()});
                ok = ok && is_taken(c.after, answer, piece);
                if (*m.cause != LossCause::TOOK_GUARDED && *m.cause != LossCause::CAN_BE_TAKEN) {
                    const Square was = piece == c.played.to() ? c.played.from() : piece;
                    const bool anyway = material_won(p, passEnd, 0) >= 100 && is_taken(p, passEnd, was);
                    ok = ok && anyway == (*m.cause == LossCause::IGNORED || *m.cause == LossCause::STILL_LOST);
                }
                cause.add(ok);
            }
        } else if (m.urgent) {
            ok = c.sfBefore - c.sfPassPoints >= 0.05 && c.sfPassPoints - c.sfAfter <= 0.03;
            urgent.add(ok);
        }
        kinds[int(kind_of(m))].add(ok);
        if (show) std::printf("%-14s %s %s | %s | %s\n", kind_name(kind_of(m)), ok ? "ok " : "BAD", c.before.fen().c_str(), line_to_san(c.before, {c.played}).c_str(), m.text.c_str());
    }
    std::printf("What the study says, and how often Stockfish agrees:\n");
    real.print("a mistake");
    allowed.print("allows a tactic");
    missed.print("misses a tactic");
    threat.print("  it was a threat before");
    noThreat.print("  it wasn't");
    loses.print("loses something");
    leaves.print("doesn't win something");
    cause.print("  why");
    urgent.print("something was urgent");
    std::printf("By kind (habits.h):\n");
    for (int i = 0; i < MISTAKE_KINDS; ++i) kinds[i].print(kind_name(MistakeKind(i)));
}
