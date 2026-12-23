// Do the causes of an idea work together? Each reason of the cards
// (src/reasons.h) was tested by itself, with everything else left as it was.
// Here two are taken that are there for the same idea, and the position is
// played out in four versions:
//
//   both      the causes are still there
//   first     only the first is, the second is gone
//   second    ... the other way round
//   neither   both are gone
//
// A changed board always plays a little differently, so each version gets the
// same amount of change: two small ones (board_change.h). In "both" these are
// changes that leave the two causes alone, in "first" one of them is, and so
// on. What the four shares of games with the idea look like tells how the
// causes work together:
//
//   each adds a bit       both > first, second > neither, in like steps
//   both are needed       first and second are as low as neither
//   either is enough      first and second are as high as both
//
//   cause_together POSITIONS [--positions N] [--skip N] [--nodes N] [--threads N] [--wanted N] [--idea NAME] [--out FILE]
//                 --idea only looks at ideas of this kind ("Trade the guard")
//   cause_together POSITIONS --count
//                 only counts: how often an idea happens in positions with
//                 none, one, two ... of its reasons
//
// POSITIONS was written by "plan_lines --only-ref".

#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>

#include "board_change.h"
#include "cause_data.h"
#include "play_out.h"

namespace {

bool holds(const Match& m, const Scene& s) {
    const Bitboard there = m.cause->find(s);
    return m.at == NO_SQUARE ? there != 0 : there >> m.at & 1;
}

struct Tally {
    int positions = 0;
    std::array<double, 4> sum{};  // both, first, second, neither
    double joint = 0, jointSquares = 0;  // both - first - second + neither
    double least = 0, leastSquares = 0;  // both - neither
    void add(const std::array<int, 4>& idea) {
        ++positions;
        for (int k = 0; k < 4; ++k) sum[k] += idea[k];
        const double j = idea[0] - idea[1] - idea[2] + idea[3], l = idea[0] - idea[3];
        joint += j; jointSquares += j * j;
        least += l; leastSquares += l * l;
    }
};
double error(double sum, double squares, int n) { return n < 2 ? 1 : std::sqrt(std::max(squares / n - sum / n * sum / n, 0.0) / (n - 1)); }

void count(const std::vector<Position>& positions, int threads) {
    // Which causes a kind of idea has, by group.
    constexpr int MOST = 6;
    std::vector<std::array<int, MOST>> n(IDEA_NB), with(IDEA_NB);
    std::map<std::string, const Cause*> byKey;
    for (const Cause& c : all_causes()) byKey[c.key] = &c;
    std::mutex counting;
    in_parallel(threads, positions.size(), [&](std::size_t p) {
        const Board& b = positions[p].start;
        const Color us = b.side_to_move();
        const Scene scene(b);
        std::array<std::vector<int>, IDEA_NB> groups;
        for (const ReasonRule& r : reason_rules()) {
            auto& g = groups[int(r.idea)];
            if (std::find(g.begin(), g.end(), r.group) != g.end()) continue;
            Bitboard kinds = r.about & ANYWHERE ? ~Bitboard{0} : 0;
            if (r.about & OURS) kinds |= b.pieces(us) & ~b.pieces(us, PAWN);
            if (r.about & OUR_PAWNS) kinds |= b.pieces(us, PAWN);
            if (r.about & THEIRS) kinds |= b.pieces(opposite(us));
            if (r.about & EMPTY) kinds |= ~b.occupied();
            if (byKey[r.cause]->find(scene) & kinds) g.push_back(r.group);
        }
        std::array<bool, IDEA_NB> happens{};
        for (const Idea& i : find_ideas(b, to_quiet_end(b, positions[p].line))) happens[int(i.kind)] = true;
        const std::lock_guard<std::mutex> lock(counting);
        for (int k = 0; k < IDEA_NB; ++k) {
            const int g = std::min(int(groups[k].size()), MOST - 1);
            ++n[k][g];
            with[k][g] += happens[k];
        }
    });
    std::printf("%-24s", "reasons there:");
    for (int g = 0; g < MOST; ++g) std::printf("%14d", g);
    std::printf("\n");
    for (int k = 0; k < IDEA_NB; ++k) {
        std::printf("%-24s", idea_name(IdeaKind(k)));
        for (int g = 0; g < MOST; ++g) if (n[k][g] >= 30) std::printf(" %5.1f%% (%5d)", 100.0 * with[k][g] / n[k][g], n[k][g]); else std::printf("%14s", "");
        std::printf("\n");
    }
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file, outFile = "data/cause_together.tsv", only;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3), wanted = 200;
    std::size_t most = 6000, skip = 0;
    std::uint64_t nodes = 100000;
    bool counted = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--nodes" && i + 1 < argc) nodes = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--wanted" && i + 1 < argc) wanted = std::atoi(argv[++i]);
        else if (a == "--idea" && i + 1 < argc) only = argv[++i];
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--count") counted = true;
        else file = a;
    }
    const std::vector<Position> positions = read(file);
    if (positions.empty()) { std::printf("cause_together POSITIONS [--positions N] [--skip N] [--nodes N] [--threads N] [--wanted N] [--idea NAME] [--out FILE] | --count\n"); return 1; }
    if (counted) { count(positions, threads); return 0; }

    using Pair = std::array<std::string, 3>;  // the idea and its two causes
    std::map<Pair, Tally> tally;
    std::mutex counting;
    most = std::min(skip + most, positions.size());
    in_parallel(threads, most > skip ? most - skip : 0, [&](std::size_t at) {
        const std::size_t p = skip + at;
        const Board& b = positions[p].start;
        // Each pair of reasons of each idea; the one that was tested least.
        struct Choice { Idea idea; Match first, second; Pair name; };
        std::vector<Choice> choices;
        for (const Idea& idea : find_ideas(b, to_quiet_end(b, positions[p].line))) {
            if (!only.empty() && only != idea_name(idea.kind)) continue;
            const std::vector<Match> found = match_rules(b, idea);
            for (std::size_t i = 0; i < found.size(); ++i)
                for (std::size_t j = i + 1; j < found.size(); ++j) {
                    Match x = found[i], y = found[j];
                    if (std::string(x.rule->cause) > y.rule->cause) std::swap(x, y);
                    choices.push_back({idea, x, y, {idea_name(idea.kind), x.rule->cause, y.rule->cause}});
                }
        }
        if (choices.empty()) return;
        std::mt19937 random(unsigned(p) * 7919 + 17);
        std::shuffle(choices.begin(), choices.end(), random);
        {
            const std::lock_guard<std::mutex> lock(counting);
            std::stable_sort(choices.begin(), choices.end(), [&](const Choice& x, const Choice& y) { return tally[x.name].positions < tally[y.name].positions; });
            std::erase_if(choices, [&](const Choice& c) { return tally[c.name].positions >= wanted; });
        }
        thread_local TranspositionTable tt(32);
        tt.clear();
        const SearchReport before = look(b, 30000, 1, tt);
        if (is_mate_score(before.score)) return;

        std::vector<Change> all = changes(b, NO_SQUARE);
        std::shuffle(all.begin(), all.end(), random);
        for (const Choice& c : choices) {
            auto touches = [&](const Change& x) { return (c.first.at != NO_SQUARE && (x.from == c.first.at || x.to == c.first.at)) || (c.second.at != NO_SQUARE && (x.from == c.second.at || x.to == c.second.at)); };
            // What one change does: 0 leaves both causes, 1 takes the second
            // away (only the first is left), 2 takes the first, 3 takes both.
            auto kind = [&](const Board& x) { const Scene s(x); return (holds(c.second, s) ? 0 : 1) + (holds(c.first, s) ? 0 : 2); };
            std::array<std::vector<Change>, 3> does;
            Board one;
            for (const Change& x : all) {
                if (touches(x) || !one.set_fen(apply(b, x)) || one.in_check() != b.in_check()) continue;
                const int k = kind(one);
                if (k < 3 && does[k].size() < 12) does[k].push_back(x);
            }
            if (does[0].size() < 2 || does[1].empty() || does[2].empty()) continue;

            // Two changes for each version, that leave the game about as good.
            std::array<Board, 4> version;
            const std::array<std::pair<int, int>, 4> FROM = {{{0, 0}, {0, 1}, {0, 2}, {1, 2}}};
            bool good = true;
            for (int v = 0; v < 4 && good; ++v) {
                good = false;
                int tries = 0;
                for (std::size_t n = 0; n < 40 && tries < 5 && !good; ++n) {
                    const auto &x = does[FROM[v].first], &y = does[FROM[v].second];
                    const Change f = x[random() % x.size()], s = y[random() % y.size()];
                    if (f.from == s.from && f.to == s.to) continue;
                    if ((f.from != NO_SQUARE && (f.from == s.from || f.from == s.to)) || (f.to != NO_SQUARE && (f.to == s.to || f.to == s.from))) continue;
                    Board& w = version[v];
                    if (!one.set_fen(apply(b, f)) || !w.set_fen(apply(one, s)) || w.in_check() != b.in_check() || kind(w) != v || over(w)) continue;
                    ++tries;
                    tt.clear();
                    const SearchReport r = look(w, 30000, 1, tt);
                    good = !r.pv.empty() && !is_mate_score(r.score) && std::abs(r.score - before.score) <= 100;
                }
            }
            if (!good) continue;
            std::array<int, 4> there{};
            for (int v = 0; v < 4; ++v) {
                tt.clear();
                const std::vector<Move> line = play_out(version[v], {}, nodes, tt);
                for (const Idea& i : find_ideas(version[v], to_quiet_end(version[v], line))) if (same_idea(i, c.idea)) there[v] = 1;
            }
            const std::lock_guard<std::mutex> lock(counting);
            tally[c.name].add(there);
            break;  // one pair of each position, so that they're independent
        }
        if (p % 1000 == 0) { std::printf("%zu of %zu\n", p, most); std::fflush(stdout); }
    });

    std::ofstream out(outFile, std::ios::binary);
    out << "idea\tfirst\tsecond\tpositions\tboth\tonly_first\tonly_second\tneither\tjoint\tjoint_error\tdrop\tdrop_error\n";
    int used = 0;
    for (const auto& [name, t] : tally) {
        if (t.positions < 2) continue;
        used += t.positions;
        char line[400];
        const int n = t.positions;
        std::snprintf(line, sizeof line, "%s\t%s\t%s\t%d\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\n", name[0].c_str(), name[1].c_str(), name[2].c_str(), n, t.sum[0] / n, t.sum[1] / n, t.sum[2] / n, t.sum[3] / n,
                      t.joint / n, error(t.joint, t.jointSquares, n), t.least / n, error(t.least, t.leastSquares, n));
        out << line;
    }
    std::printf("%zu pairs, %d positions\n", tally.size(), used);
    return 0;
}
