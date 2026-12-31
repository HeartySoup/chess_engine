// Do the questions of src/finder.h find good moves, and is what it says about
// the other candidates right?
//
//   finder_check POSITIONS fit LEARN FRESH [FOLDER]      how much each question counts, and which facts make it
//                                                        count for more: learned on games before LEARN, tried on
//                                                        the others and on the positions in FRESH. With FOLDER:
//                                                        writes finder_weights.inc and finder_links.inc there
//   finder_check POSITIONS judge FROM UNTIL COUNT        our engine compares the candidates, and Stockfish
//                                                        judges what it says about them
// POSITIONS: see tools/pattern_study.cpp.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "finder.h"
#include "line_words.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"
#include "tt.h"

namespace {
struct Row { int game = 0; Board b; std::vector<Move> line; };
std::vector<Row> load(const char* file, int from, int until) {
    std::vector<Row> all;
    std::ifstream in(file);
    for (std::string l, g, cp, fen, w; std::getline(in, l);) {
        std::stringstream s(l);
        std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t');
        Row r;
        r.game = std::atoi(g.c_str());
        if (r.game < from || r.game >= until || !r.b.set_fen(fen)) continue;
        Board at = r.b;
        while (s >> w) { const Move m = parse_uci(at, w); if (m.is_null()) break; r.line.push_back(m), at.make_move(m); }
        if (!r.line.empty() && !r.line[0].is_capture() && !r.line[0].is_promotion() && !r.b.in_check()) all.push_back(std::move(r));
    }
    return all;
}
template <class F> void parallel(std::size_t n, int threads, F f) {
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&, t] { for (std::size_t i; (i = next++) < n;) f(i, t); });
    for (auto& t : pool) t.join();
}

// Each move of a position with its questions and facts, and which one was the best.
struct Case { int game = 0, best = -1; struct Option { std::vector<int> kinds; std::uint64_t facts; std::vector<int> terms; }; std::vector<Option> moves; };
std::vector<Case> cases_of(const std::vector<Row>& rows, int add) {
    std::vector<Case> all(rows.size());
    parallel(rows.size(), 9, [&](std::size_t i, int) {
        all[i].game = rows[i].game + add;
        for (const Candidate& c : candidates(rows[i].b)) {
            if (c.move == rows[i].line[0]) all[i].best = int(all[i].moves.size());
            all[i].moves.push_back({std::vector<int>(c.kinds.begin(), c.kinds.end()), c.facts, {}});
        }
    });
    std::erase_if(all, [](const Case& c) { return c.best < 0 || c.moves.size() < 4; });
    return all;
}
// How likely each move is the best one: a weight for each question, and one for
// each pair of a question and a fact that is in `pairs`.
struct Model {
    std::vector<int> pairs = std::vector<int>(std::size_t(Hint::COUNT) * Fact::COUNT, -1);
    std::vector<double> w = std::vector<double>(Hint::COUNT);
    static std::size_t pair(int kind, int fact) { return std::size_t(kind) * Fact::COUNT + std::size_t(fact); }
    void set_terms(std::vector<Case>& cases) const {
        parallel(cases.size(), 9, [&](std::size_t i, int) {
            for (auto& m : cases[i].moves) {
                m.terms = m.kinds;
                for (int k : m.kinds) for (int f = 0; f < Fact::COUNT; ++f) if ((m.facts >> f & 1) && pairs[pair(k, f)] >= 0) m.terms.push_back(pairs[pair(k, f)]);
            }
        });
    }
    std::vector<double> chances(const Case& c) const {
        std::vector<double> p;
        double z = 0;
        for (const auto& m : c.moves) { double s = 0; for (int k : m.terms) s += w[k]; p.push_back(std::exp(s)), z += p.back(); }
        for (double& x : p) x /= z;
        return p;
    }
    void fit(const std::vector<Case>& cases, int learn) {
        const std::size_t K = w.size(), T = 9;
        std::fill(w.begin(), w.end(), 0.0);
        std::vector<double> m1(K), m2(K);
        for (int it = 1; it <= 250; ++it) {
            std::vector<std::vector<double>> g(T, std::vector<double>(K));
            std::vector<double> n(T);
            parallel(T, int(T), [&](std::size_t t, int) {
                for (std::size_t i = t; i < cases.size(); i += T) {
                    if (cases[i].game >= learn) continue;
                    const std::vector<double> p = chances(cases[i]);
                    for (std::size_t a = 0; a < p.size(); ++a) for (int k : cases[i].moves[a].terms) g[t][k] += (int(a) == cases[i].best) - p[a];
                    ++n[t];
                }
            });
            double all = 0;
            for (double x : n) all += x;
            for (std::size_t k = 0; k < K; ++k) {
                double s = 0;
                for (const auto& x : g) s += x[k];
                s = s / all - 0.0005 * w[k];
                m1[k] = 0.9 * m1[k] + 0.1 * s, m2[k] = 0.99 * m2[k] + 0.01 * s * s;
                w[k] += 0.06 * (m1[k] / (1 - std::pow(0.9, it))) / (std::sqrt(m2[k] / (1 - std::pow(0.99, it))) + 1e-8);
            }
        }
    }
    void report(const std::vector<Case>& cases, int from, int until, const char* what) const {
        double n = 0, one = 0, three = 0, chance = 0, chance3 = 0;
        for (const Case& c : cases) {
            if (c.game < from || c.game >= until) continue;
            const std::vector<double> p = chances(c);
            double above = 0, same = 0;
            for (std::size_t a = 0; a < p.size(); ++a) if (int(a) != c.best) above += p[a] > p[c.best] * (1 + 1e-9), same += std::abs(p[a] - p[c.best]) <= 1e-9 * p[a];
            ++n, one += above == 0 ? 1 / (1 + same) : 0, three += above >= 3 ? 0 : std::min(1.0, (3 - above) / (1 + same)), chance += 1.0 / double(p.size()), chance3 += 3.0 / double(p.size());
        }
        std::printf("%-46s %6.0f choices: the best move first %.1f%% (chance %.1f), among three %.1f%% (%.1f)\n", what, n, 100 * one / n, 100 * chance / n, 100 * three / n, 100 * chance3 / n);
    }
};
constexpr int FRESH = 1000000;

void fit(const char* file, int learn, const char* fresh, const char* out) {
    std::vector<Case> cases = cases_of(load(file, 0, FRESH), 0);
    for (Case& c : cases_of(load(fresh, 0, FRESH), FRESH)) cases.push_back(std::move(c));
    Model simple;
    simple.set_terms(cases);
    simple.fit(cases, learn);
    simple.report(cases, learn, FRESH, "questions only, other games:"), simple.report(cases, FRESH, 2 * FRESH, "questions only, fresh games:");
    constexpr int K = Hint::COUNT;
    std::vector<double> can(K), has(K), usual(K);
    for (const Case& c : cases) {
        std::vector<double> share(K);
        for (const auto& m : c.moves) for (int k : m.kinds) share[k] += 1.0 / double(c.moves.size());
        for (int k = 0; k < K; ++k) if (share[k] > 0 && share[k] < 1) ++can[k], usual[k] += share[k], has[k] += std::count(c.moves[c.best].kinds.begin(), c.moves[c.best].kinds.end(), k) > 0;
    }
    std::vector<int> order(K);
    for (int k = 0; k < K; ++k) order[k] = k;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return simple.w[a] > simple.w[b]; });
    for (int k : order) std::printf("  %-18s weight %+.2f   the best move %4.1f%%, chance %4.1f%% (x%.1f), possible in %4.1f%%\n", hint_name(Hint::Kind(k)), simple.w[k], 100 * has[k] / can[k], 100 * usual[k] / can[k], has[k] / usual[k], 100 * can[k] / double(cases.size()));

    // A connection: with that fact, the best move is of this kind more often than
    // the questions alone would say. In three sets of games.
    struct Seen { double is = 0, expected = 0, spread = 0; double times() const { return is / std::max(1e-9, expected); } double sure() const { return (is - expected) / std::sqrt(spread + 1e-9); } };
    std::vector<Seen> seen[3];
    for (auto& s : seen) s.resize(simple.pairs.size());
    for (const Case& c : cases) {
        const std::vector<double> p = simple.chances(c);
        std::map<std::size_t, std::pair<double, int>> sum;
        for (std::size_t a = 0; a < p.size(); ++a) for (int k : c.moves[a].kinds) for (int f = 0; f < Fact::COUNT; ++f) if (c.moves[a].facts >> f & 1) { auto& x = sum[Model::pair(k, f)]; x.first += p[a], x.second += int(a) == c.best; }
        for (const auto& [id, x] : sum) { Seen& s = seen[c.game < learn ? 0 : c.game < FRESH ? 1 : 2][id]; s.is += x.second, s.expected += x.first, s.spread += x.first * (1 - x.first); }
    }
    Model full;
    std::vector<std::size_t> told;
    int again[2] = {}, tried = 0;
    for (std::size_t id = 0; id < full.pairs.size(); ++id) {
        tried += seen[0][id].expected >= 40;
        if (seen[0][id].expected < 40 || std::abs(seen[0][id].sure()) < 3) continue;
        full.pairs[id] = int(full.w.size()), full.w.push_back(0), told.push_back(id);
        for (int s : {1, 2}) again[s - 1] += seen[s][id].sure() * seen[0][id].sure() > 0;
    }
    full.set_terms(cases);
    full.fit(cases, learn);
    full.report(cases, learn, FRESH, "with the facts, other games:"), full.report(cases, FRESH, 2 * FRESH, "with the facts, fresh games:");
    std::printf("%d connections tried, %zu stand out where it learned; of these point the same way in other games %d, in fresh ones %d\n", tried, told.size(), again[0], again[1]);
    std::sort(told.begin(), told.end(), [&](std::size_t a, std::size_t b) { return seen[0][a].sure() > seen[0][b].sure(); });
    for (std::size_t id : told) {
        std::printf("  %-16s if %-40s", hint_name(Hint::Kind(id / Fact::COUNT)), fact_name(int(id % Fact::COUNT)));
        for (const auto& s : seen) std::printf("  x%.2f (%4.0f, %+5.1f)", s[id].times(), s[id].is, s[id].sure());
        std::printf("  weight %+.2f\n", full.w[full.pairs[id]]);
    }
    if (!out) return;
    std::ofstream a(std::string(out) + "/finder_weights.inc"), b(std::string(out) + "/finder_links.inc");
    char t[160];
    a << "// Learned by tools/finder_check (fit), in the order of Hint::Kind.\n";
    for (int k = 0; k < K; ++k) { std::snprintf(t, sizeof t, "%.2f,  // %s\n", full.w[k], hint_name(Hint::Kind(k))); a << t; }
    b << "// Learned by tools/finder_check (fit): a question, a fact, and what the question counts for more or less then.\n";
    for (std::size_t id : told) { std::snprintf(t, sizeof t, "{%zu, %zu, %.2f},  // %s, %s\n", id / Fact::COUNT, id % Fact::COUNT, full.w[full.pairs[id]], hint_name(Hint::Kind(id / Fact::COUNT)), fact_name(int(id % Fact::COUNT))); b << t; }
}

void judge(const char* file, int from, int until, int most) {
    std::vector<Row> rows = load(file, from, until);
    std::shuffle(rows.begin(), rows.end(), std::mt19937(11));
    if (int(rows.size()) > most) rows.resize(most);
    std::mutex lock;
    int n = 0, inList = 0, told[4] = {}, right[4] = {}, later = 0, laterGood = 0;
    double loss[4] = {};
    parallel(rows.size(), 11, [&](std::size_t i, int) {
        static thread_local TranspositionTable tt(64);
        static thread_local Stockfish sf;
        const Row& r = rows[i];
        Finder f(r.b, r.line);
        tt.clear();
        while (!f.done()) f.answer(plan_lines(look(f.position(), f.nodes(), 1, tt)));
        if (!f.result()) return;
        sf.forget();
        const auto worth = [&](Move m) { const auto l = sf.look(played(r.b, {m}), 700000); return l.empty() ? 0.5 : 1 - points(l[0].score); };
        const double best = worth(r.line[0]);
        std::vector<double> cost;
        for (const Rival& x : f.result()->rivals) cost.push_back(best - worth(x.idea.move));
        std::lock_guard<std::mutex> hold(lock);
        ++n, inList += f.result()->rank < Finder::LOOKED_AT;
        for (std::size_t k = 0; k < cost.size(); ++k) {
            const Rival& x = f.result()->rivals[k];
            const bool ok = x.verdict == Rival::AS_GOOD ? cost[k] < 0.05 : x.verdict == Rival::LESS ? cost[k] > -0.02 && cost[k] < 0.1 : cost[k] >= 0.025;
            ++told[x.verdict], right[x.verdict] += ok, loss[x.verdict] += cost[k];
            later += x.comesLater, laterGood += x.comesLater && x.verdict == Rival::AS_GOOD;
            if (!ok) std::printf("%s  best %s, %s called %d (cost %.3f, lost %d), Stockfish: cost %.3f\n", r.b.fen().c_str(), line_to_san(r.b, {r.line[0]}).c_str(), line_to_san(r.b, {x.idea.move}).c_str(), x.verdict, x.cost, x.lost, cost[k]);
        }
    });
    std::printf("%d positions, the best move among the first three in %.0f%%\n", n, 100.0 * inList / n);
    const char* names[] = {"about as good", "a bit less", "loses something", "clearly worse"};
    for (int v = 0; v < 4; ++v) std::printf("  called %-16s %4d times, Stockfish agrees %3.0f%%, it costs %.3f points on average\n", names[v], told[v], 100.0 * right[v] / std::max(1, told[v]), loss[v] / std::max(1, told[v]));
    std::printf("  %d of the rivals come later in the best line, %d of them as good at once\n", later, laterGood);
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    const std::string mode = argc > 2 ? argv[2] : "";
    if (mode == "fit" && argc > 4) return fit(argv[1], std::atoi(argv[3]), argv[4], argc > 5 ? argv[5] : nullptr), 0;
    if (mode == "judge" && argc > 5) return judge(argv[1], std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5])), 0;
    std::printf("finder_check POSITIONS fit LEARN FRESH [FOLDER] | judge FROM UNTIL COUNT\n");
    return 1;
}
