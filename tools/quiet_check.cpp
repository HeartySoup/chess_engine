// Measures the explanations of quiet mistakes (src/quiet.h).
//
//   quiet_check FILE [--positions N] [--skip N] [--threads N] [--strong N] [--out FILE]
//
// FILE has positions from real games (plan_lines). In each, a mistake is made
// up the way our weaker computer opponents make them (levels.h): one of the
// ten best moves, by scores with a random error, that costs 0.05 to 0.3
// points. Those that lose to a tactic, or where the best move is one, are
// left out: explain.h tells about them.
//
//   quiet_check FILE --human ...
//
// FILE has whole games between people (human_games.py). From each game one
// mistake is taken that was really played, any that costs 0.05 points or more.
//
// Is the reason right? It's checked by an engine that thinks --strong times as
// long and starts from nothing: does the best line there still have the idea
// and the line after the mistake not, and is doing without it still worth
// as much?

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "levels.h"
#include "notation.h"
#include "plan_cases.h"
#include "play_out.h"
#include "quiet.h"
#include "reasons.h"

namespace {
double points(LineScore s) { return (win_chances(s) + 1) / 2; }

// Is there a clear win in the line after `m`, as the review card tells it?
bool is_tactic(const Board& b, Move m, TranspositionTable& tt) {
    WinningLine w(b, {m});
    while (!w.done()) {
        const auto lines = plan_lines(look(w.position(), 200000, 2, tt));
        if (lines.empty()) break;
        w.answer(lines[0].moves, lines[0].score, lines.size() > 1 ? std::optional(lines[1].score) : std::nullopt);
    }
    return !tell(b, w.line(), 1).empty();
}

struct Mistake {
    std::string id;
    Board before;
    Move played;
    double lost = 0;
    std::optional<Board> earlier = std::nullopt;  // before the opponent's last move ...
    Move last = Move();                           // ... which was this one
};

// By how many points the side to move can expect less after `m`.
double cost(const Board& b, Move m, std::uint64_t nodes, TranspositionTable& tt) {
    const auto best = plan_lines(look(b, nodes, 1, tt));
    if (best.empty() || best[0].moves[0] == m) return 0;
    Board after = b;
    after.make_move(m);
    if (over(after)) return 0;
    const auto answer = plan_lines(look(after, nodes, 1, tt));
    return answer.empty() ? 0 : points(best[0].score) - (1 - points(answer[0].score));
}

// One mistake of a game from human_games.py, picked at random from those that
// a quick look finds and a longer one confirms.
std::optional<Mistake> human_mistake(const std::string& game, std::mt19937& random, TranspositionTable& tt) {
    if (game.empty()) return std::nullopt;  // (left out, to look at the others again)
    std::istringstream words(game);
    std::string number, white, black, san;
    words >> number >> white >> black;
    Board b;
    std::vector<Mistake> maybe;
    Board earlier;
    Move last;
    for (int ply = 0; words >> san; ++ply) {
        std::string error;
        const Move m = parse_san(b, san, error);
        if (m.is_null()) { std::printf("game %s: can't read %s\n", number.c_str(), san.c_str()); return std::nullopt; }
        if (ply >= 12 && cost(b, m, 30000, tt) >= 0.04) maybe.push_back({number + "_" + (b.side_to_move() == WHITE ? white : black), b, m, 0, earlier, last});
        earlier = b;
        last = m;
        b.make_move(m);
    }
    std::shuffle(maybe.begin(), maybe.end(), random);
    for (Mistake& x : maybe) {
        tt.clear();
        x.lost = cost(x.before, x.played, 1000000, tt);
        if (x.lost >= 0.05) return x;
    }
    return std::nullopt;
}

// ... or one that is made up.
std::optional<Mistake> made_up_mistake(const Case& c, std::mt19937& random, TranspositionTable& tt) {
    const auto lines = plan_lines(look(c.start, 1000000, 10, tt));
    if (lines.size() < 2) return std::nullopt;
    std::vector<int> scores;
    for (const PlanLine& l : lines) scores.push_back(l.score.mateIn ? (l.score.mateIn > 0 ? 5000 : -5000) : l.score.cp);
    for (int tries = 0; tries < 60; ++tries) {
        const int i = choose(scores, 80, random);
        const double lost = points(lines[0].score) - points(lines[i].score);
        if (lost >= 0.05 && lost <= 0.3) return Mistake{c.id, c.start, lines[i].moves[0], lost};
    }
    return std::nullopt;
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file, outFile = "data/quiet.tsv";
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3), strong = 5;
    std::size_t most = 1000000, skip = 0;
    bool human = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--strong" && i + 1 < argc) strong = std::atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--human") human = true;
        else file = a;
    }
    const std::vector<Case> cases = human ? std::vector<Case>() : read_cases(file);
    std::vector<std::string> games;
    if (human) {
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);) games.push_back(line);
    }
    const std::size_t count = human ? games.size() : cases.size(), end = std::min(count, skip + most);
    std::vector<std::string> text(count);
    std::atomic<std::size_t> next{skip};
    std::atomic<int> mistakes{0}, tactical{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t k; (k = next++) < end;) {
                tt.clear();
                std::mt19937 random(unsigned(k) + 1);
                const std::optional<Mistake> mistake = human ? human_mistake(games[k], random, tt) : made_up_mistake(cases[k], random, tt);
                if (!mistake) continue;
                ++mistakes;
                const std::string& id = mistake->id;
                const Board& b = mistake->before;
                const Move m = mistake->played;
                const double lost = mistake->lost;
                // The review card tells what the mistake allows, or what the
                // best move would have won, if that's clear.
                const auto by_tactic = [&](const char* how) {
                    ++tactical;
                    text[k] = id + "\t" + b.fen() + "\t" + line_to_san(b, {m}) + "\t" + std::to_string(lost) + "\ttactic\t" + how + std::string(11, '\t') + "\n";
                };
                if (is_tactic(b, m, tt)) { by_tactic("after"); continue; }
                if (mistake->earlier && is_tactic(*mistake->earlier, mistake->last, tt)) { by_tactic("instead"); continue; }
                QuietMistake q(b, m, lost);
                while (!q.done()) q.answer(plan_lines(look(q.position(), q.nodes(), q.line_count(), tt)));
                const auto reason = q.reason();
                const QuietMistake::Told told = q.told();
                char out[1500];
                if (told.kind == QuietMistake::Told::NOTHING) {
                    std::snprintf(out, sizeof out, "%s\t%s\t%s\t%.3f\t-\t\t\t\t\t\t\t\t\t\t\t\t\n", id.c_str(), b.fen().c_str(), line_to_san(b, {m}).c_str(), lost);
                    text[k] = out;
                    continue;
                }
                // The check, by a stronger player.
                tt.clear();
                Board after = b;
                after.make_move(m);
                const std::uint64_t more = std::uint64_t(WithoutIdea::NODES) * strong;
                const std::vector<Move> best = play_out(b, {}, more, tt), bad = play_out(b, {m}, more, tt);
                if (best.empty() || bad.empty()) continue;
                Board good = b;
                good.make_move(best[0]);
                // What it loses, or the tactic in the plans: does it lose it here
                // too? In `has`: just what was told. In `gone`: a pawn or more.
                if (told.kind == QuietMistake::Told::LOSS || told.kind == QuietMistake::Told::TACTIC) {
                    const std::optional<PlainLoss> again = plain_loss(b, best, bad);
                    // (If it only claims "a pawn or more": is it as much?)
                    const bool same = q.loss() && again && again->missed == q.loss()->missed && (q.loss()->exact ? again->won == q.loss()->won : again->amount >= q.loss()->amount);
                    const double sure = cost(b, m, 2 * more, tt);
                    std::snprintf(out, sizeof out, "%s\t%s\t%s\t%.3f\t%s\t%s\t%s\t%d\t%d\t%d\t%.3f\t\t\t\t\t\t\n", id.c_str(), b.fen().c_str(), line_to_san(b, {m}).c_str(), lost,
                                  told.kind != QuietMistake::Told::LOSS ? "plan tactic" : q.loss()->exact ? "loss" : "loss or more", told.missed ? "missed" : "allowed", told.text.c_str(), int(told.line.size()), same, material_cost(b, best, bad) >= 100, sure);
                    text[k] += out;
                }
                if (!reason) continue;
                for (const QuietReason& r : {*reason}) {
                    const bool has = r.missed ? among(find_ideas(b, to_quiet_end(b, best)), r.idea)
                                              : among(find_ideas(after, to_quiet_end(after, {bad.begin() + 1, bad.end()})), r.idea);
                    // (Not just the taking back of something: see material_cost.)
                    const bool real = r.idea.kind != IdeaKind::WIN_MATERIAL || material_cost(b, best, bad) >= 100;
                    const bool gone = !real ? false : r.missed ? !among(find_ideas(b, to_quiet_end(b, bad)), r.idea)
                                               : !among(find_ideas(good, to_quiet_end(good, {best.begin() + 1, best.end()})), r.idea);
                    auto worth = [&](std::uint64_t nodes) {
                        WithoutIdea w(r.missed ? b : after, r.idea);
                        while (!w.done()) w.answer(plan_lines(look(w.position(), nodes, w.line_count(), tt)));
                        return w.unavoidable() ? std::max(lost, w.worth()) : w.worth();  // (as QuietReason::always)
                    };
                    const double again = r.worth, sure = worth(more);
                    // When the idea starts: 0 is the side's next move.
                    const std::vector<Move>& line = r.missed ? q.best_line() : q.answer_line();
                    int ply = 12;
                    for (int p = 0; p < int(line.size()) && ply == 12; p += 2)
                        if (std::find(r.idea.moves.begin(), r.idea.moves.end(), line[p]) != r.idea.moves.end()) ply = p;
                    const std::vector<Reason> why = find_reasons(r.missed ? b : after, r.idea);
                    std::snprintf(out, sizeof out, "%s\t%s\t%s\t%.3f\t%s\t%s\t%s\t%.3f\t%d\t%d\t%.3f\t%s\t%s\t%.3f\t%.3f\t%.3f\t%d\n", id.c_str(), b.fen().c_str(), line_to_san(b, {m}).c_str(), lost,
                                  reason && reason->missed == r.missed && same_idea(reason->idea, r.idea) ? "told" : "weak", r.missed ? "missed" : "allowed", r.idea.goal.c_str(), r.worth, has, gone, sure, why.empty() ? "" : why[0].text.c_str(),
                                  idea_name(r.idea.kind), r.idea.weight, r.always ? 9.0 : r.worth, again, ply);
                    text[k] += out;
                }
            }
        });
    for (std::thread& t : pool) t.join();
    std::ofstream out(outFile, std::ios::binary);
    out << "position\tfen\tmove\tlost\tverdict\tkind\tidea\tworth\thas\tgone\tstrong\tbecause\tname\tweight\tonce\tagain\tply\n";
    int quiet = 0;
    for (const std::string& t : text) { out << t; quiet += !t.empty(); }
    quiet -= tactical;
    std::printf("%zu positions, %d mistakes, %d of them tactics, %d quiet\n", end - std::min(end, skip), mistakes.load(), tactical.load(), quiet);
}
