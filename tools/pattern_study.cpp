// What are the patterns of tools/pattern_data.h worth, which of them matter
// together, and what does strong play do because of them?
//
//   pattern_study POSITIONS worth        each one, beyond what src/imbalance.h counts already
//   pattern_study POSITIONS pairs        two at a time, beyond both of them
//   pattern_study POSITIONS connect      what one more of a pattern is worth (centipawns) where another one is
//                                        low, in between, and high: how the two are connected
//   pattern_study POSITIONS deeds        each one against what a side does in Stockfish's line
//   pattern_study POSITIONS deed-pairs   the same for two at a time
//   pattern_study POSITIONS choice       better than deeds: which kind of move Stockfish picks, compared
//                                        with the other sensible moves it could have picked
//   pattern_study POSITIONS choice-pairs the same for two patterns at a time
//   pattern_study POSITIONS model        all patterns together: each gives weight to kinds of moves. How
//                                        well does that tell which move Stockfish picks, in other games?
//   [--from GAME --until GAME] the games to confirm with (default 7000 to 9500; before 7000: to learn from)
//
// POSITIONS: one per line, "game <tab> score for White <tab> FEN <tab> moves".
//
// Everything is measured as what is left over: first all that is known is taken
// out of both the score and the pattern, and then it's seen whether the rest of
// the one goes with the rest of the other. Positions of one game are much alike,
// so a game counts as one witness (t, clustered by game). Of thousands of tries
// some look good by luck, so only what shows again in other games is printed.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <thread>

#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "pattern_data.h"

using namespace patterns;

namespace {
int learn_ = 7000, from_ = 7000, until_ = 9500;
struct Case {
    int game; double cp, weight, mid;
    Color mover;
    std::vector<double> known, climate, side[COLOR_NB], deeds[COLOR_NB];
};
std::vector<Case> cases;
std::vector<std::string> climateNames, sideNames, deedNames;

template <class F> void parallel(std::size_t count, F f) {
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 14; ++t) pool.emplace_back([&] { for (std::size_t i; (i = next++) < count;) f(i); });
    for (std::thread& t : pool) t.join();
}
void load(const char* file) {
    std::vector<std::string> lines;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    cases.resize(lines.size());
    { Board b; climateNames = climate(b).names, sideNames = side(b, WHITE).names, deedNames = deeds(b, {}, WHITE).names; }
    parallel(lines.size(), [&](std::size_t i) {
        std::stringstream s(lines[i]);
        std::string g, cp, fen, moves, w;
        std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t'), std::getline(s, moves);
        Case& c = cases[i];
        Board b;
        b.set_fen(fen);
        c.game = std::atoi(g.c_str()), c.cp = std::atoi(cp.c_str()), c.weight = 1 / (1 + std::abs(c.cp) / 150), c.mid = std::min(24, b.game_phase()) / 24.0;
        c.mover = b.side_to_move();
        const Terms white = terms_of(b, WHITE), black = terms_of(b, BLACK);
        for (int t = 0; t < terms::COUNT; ++t) { const double d = white[t] - black[t]; c.known.push_back(d * c.mid), c.known.push_back(d * (1 - c.mid)); }
        c.climate = climate(b).values;
        for (Color x : {WHITE, BLACK}) c.side[x] = side(b, x).values;
        std::vector<Move> line;
        Board at = b;
        for (std::istringstream m(moves); m >> w;) { const Move move = parse_uci(at, w); if (move.is_null()) break; line.push_back(move); at.make_move(move); }
        for (Color x : {WHITE, BLACK}) c.deeds[x] = deeds(b, line, x).values;
    });
}
bool learn(const Case& c) { return c.game < learn_; }
bool test(const Case& c) { return c.game >= from_ && c.game < until_; }

// Takes `known` columns out of anything: least squares on the cases to learn from.
struct Remover {
    std::vector<std::vector<double>> x;  // by case
    std::vector<double> weight;
    std::vector<int> game;
    std::vector<char> learns;
    std::size_t k = 0;
    std::vector<double> inverse;  // k * k
    void ready() {
        k = x[0].size();
        // Each column in units of its spread, or the small ones drown.
        std::vector<double> spread(k, 1e-9);
        for (const auto& r : x) for (std::size_t j = 0; j < k; ++j) spread[j] += r[j] * r[j];
        for (double& v : spread) v = std::sqrt(v / double(x.size()));
        parallel(x.size(), [&](std::size_t i) { for (std::size_t j = 0; j < k; ++j) x[i][j] /= spread[j] < 1e-4 ? 1 : spread[j]; });
        std::vector<double> a(k * 2 * k, 0);
        std::vector<std::vector<double>> part(14, std::vector<double>(k * k, 0));
        parallel(14, [&](std::size_t t) {
            for (std::size_t i = t; i < x.size(); i += 14) if (learns[i]) for (std::size_t p = 0; p < k; ++p) if (const double v = weight[i] * x[i][p]; v != 0) for (std::size_t q = 0; q < k; ++q) part[t][p * k + q] += v * x[i][q];
        });
        for (std::size_t p = 0; p < k; ++p) { for (std::size_t q = 0; q < k; ++q) for (const auto& z : part) a[p * 2 * k + q] += z[p * k + q]; a[p * 2 * k + p] += 5; a[p * 2 * k + k + p] = 1; }
        for (std::size_t i = 0; i < k; ++i) {
            const double d = a[i * 2 * k + i];
            for (std::size_t c = 0; c < 2 * k; ++c) a[i * 2 * k + c] /= d;
            for (std::size_t r = 0; r < k; ++r) if (r != i) if (const double f = a[r * 2 * k + i]; f != 0) for (std::size_t c = 0; c < 2 * k; ++c) a[r * 2 * k + c] -= f * a[i * 2 * k + c];
        }
        inverse.resize(k * k);
        for (std::size_t p = 0; p < k; ++p) for (std::size_t q = 0; q < k; ++q) inverse[p * k + q] = a[p * 2 * k + k + q];
    }
    std::vector<double> rest(const std::vector<double>& y) const {
        std::vector<double> xy(k, 0), w(k, 0), out(y.size());
        for (std::size_t i = 0; i < y.size(); ++i) if (learns[i] && y[i] != 0) for (std::size_t j = 0; j < k; ++j) xy[j] += weight[i] * y[i] * x[i][j];
        for (std::size_t p = 0; p < k; ++p) for (std::size_t q = 0; q < k; ++q) w[p] += inverse[p * k + q] * xy[q];
        for (std::size_t i = 0; i < y.size(); ++i) { double v = 0; for (std::size_t j = 0; j < k; ++j) v += w[j] * x[i][j]; out[i] = y[i] - v; }
        return out;
    }
};
struct Found { double slope = 0, t = 0, spread = 0; };
// Does the rest of z go with the rest of y? On the cases to learn from, or the others.
Found goes(const Remover& m, const std::vector<double>& z, const std::vector<double>& y, bool learning) {
    double zz = 0, zy = 0, w = 0;
    for (std::size_t i = 0; i < z.size(); ++i) if ((m.learns[i] == 1) == learning && m.learns[i] != 2) zz += m.weight[i] * z[i] * z[i], zy += m.weight[i] * z[i] * y[i], w += m.weight[i];
    Found f;
    if (zz < 1e-6) return f;
    f.slope = zy / zz, f.spread = std::sqrt(zz / w);
    double sum = 0, var = 0;
    int game = -1;
    for (std::size_t i = 0; i < z.size(); ++i) {
        if ((m.learns[i] == 1) != learning || m.learns[i] == 2) continue;
        if (m.game[i] != game) var += sum * sum, sum = 0, game = m.game[i];
        sum += m.weight[i] * z[i] * (y[i] - f.slope * z[i]);
    }
    var += sum * sum;
    f.t = zy / std::sqrt(var + 1e-9);
    return f;
}
double explained(const Remover& m, const std::vector<double>& y, const std::vector<double>& rest) {
    double a = 0, b = 0;
    for (std::size_t i = 0; i < y.size(); ++i) if (!m.learns[i]) a += m.weight[i] * y[i] * y[i], b += m.weight[i] * rest[i] * rest[i];
    return 1 - b / a;
}

struct Result { std::string name; Found learned, tested; };
void print(std::vector<Result>& all, double least, double again, std::size_t most, const char* unit) {
    std::sort(all.begin(), all.end(), [](const Result& a, const Result& b) { return std::abs(a.learned.t) > std::abs(b.learned.t); });
    std::size_t strong = 0, held = 0, shown = 0;
    for (const Result& r : all) {
        if (std::abs(r.learned.t) < least) break;
        ++strong;
        if (r.tested.t * r.learned.t <= 0 || std::abs(r.tested.t) < again) continue;
        ++held;
        if (shown++ < most) std::printf("%-58s %+8.2f %s per usual step   t %+6.1f, again %+6.1f (%+.2f)\n", r.name.c_str(), r.learned.slope * r.learned.spread, unit, r.learned.t, r.tested.t, r.tested.slope * r.tested.spread);
    }
    std::printf("%zu tried, %zu stood out, %zu of them again in the other games\n", all.size(), strong, held);
}
Remover remover(bool withPatterns) {
    Remover m;
    for (const Case& c : cases) {
        std::vector<double> x = c.known;
        if (withPatterns) for (std::size_t j = 0; j < sideNames.size(); ++j) { const double d = c.side[WHITE][j] - c.side[BLACK][j]; x.push_back(d * c.mid), x.push_back(d * (1 - c.mid)); }
        m.x.push_back(std::move(x)), m.weight.push_back(c.weight), m.game.push_back(c.game), m.learns.push_back(learn(c) ? 1 : test(c) ? 0 : 2);
    }
    m.ready();
    return m;
}

void worth() {
    std::vector<double> y;
    for (const Case& c : cases) y.push_back(c.cp);
    const Remover m = remover(false);
    const std::vector<double> rest = m.rest(y);
    const Remover all = remover(true);
    std::printf("explained of the score, on other games: %.1f%% as now, %.1f%% with all patterns\n", 100 * explained(m, y, rest), 100 * explained(all, y, all.rest(y)));
    std::vector<Result> results(sideNames.size());
    parallel(sideNames.size(), [&](std::size_t j) {
        std::vector<double> z;
        for (const Case& c : cases) z.push_back(c.side[WHITE][j] - c.side[BLACK][j]);
        z = m.rest(z);
        results[j] = {sideNames[j], goes(m, z, rest, true), goes(m, z, rest, false)};
    });
    print(results, 3, 2, 200, "cp");
}

void pairs() {
    std::vector<double> y;
    for (const Case& c : cases) y.push_back(c.cp);
    const Remover m = remover(true);
    const std::vector<double> rest = m.rest(y);
    struct Pair { int kind; std::size_t a, b; };
    std::vector<Pair> todo;
    const std::size_t C = climateNames.size(), S = sideNames.size();
    // (Each climate and pattern counted from its average.)
    std::vector<double> ca(C, 0), sa(S, 0);
    for (const Case& c : cases) { for (std::size_t j = 0; j < C; ++j) ca[j] += c.climate[j] / double(cases.size()); for (std::size_t j = 0; j < S; ++j) sa[j] += (c.side[WHITE][j] + c.side[BLACK][j]) / 2 / double(cases.size()); }
    for (std::size_t a = 0; a < C; ++a) for (std::size_t b = 0; b < S; ++b) todo.push_back({0, a, b});
    for (std::size_t a = 0; a < S; ++a) for (std::size_t b = a; b < S; ++b) todo.push_back({1, a, b});
    for (std::size_t a = 0; a < S; ++a) for (std::size_t b = a + 1; b < S; ++b) todo.push_back({2, a, b});
    std::vector<Result> results(todo.size());
    parallel(todo.size(), [&](std::size_t i) {
        const Pair p = todo[i];
        std::vector<double> z;
        z.reserve(cases.size());
        for (const Case& c : cases) {
            const auto &w = c.side[WHITE], &k = c.side[BLACK];
            z.push_back(p.kind == 0 ? (c.climate[p.a] - ca[p.a]) * (w[p.b] - k[p.b]) : p.kind == 1 ? (w[p.a] - sa[p.a]) * (w[p.b] - sa[p.b]) - (k[p.a] - sa[p.a]) * (k[p.b] - sa[p.b])
                                                                                                    : (w[p.a] - sa[p.a]) * (k[p.b] - sa[p.b]) - (k[p.a] - sa[p.a]) * (w[p.b] - sa[p.b]));
        }
        z = m.rest(z);
        const std::string name = p.kind == 0 ? climateNames[p.a] + " x " + sideNames[p.b] : p.kind == 1 ? "own " + sideNames[p.a] + " x own " + sideNames[p.b] : "own " + sideNames[p.a] + " x their " + sideNames[p.b];
        results[i] = {name, goes(m, z, rest, true), goes(m, z, rest, false)};
    });
    print(results, 4, 2, 400, "cp");
}

// One more of A for a side, where B is low, in the middle or high. B: of the
// board, or of the same side, or of the other one. All games are used, half for
// each number: so there are two for each, and they should look alike.
void connect() {
    struct Ask { const char *a, *b; char whose; double low, high; };
    const Ask asks[] = {
        {"asleep", "pawns", 'b', 11, 15}, {"asleep", "locked.center", 'b', 0, 2}, {"asleep", "contact", 'b', 1, 5}, {"stuck", "open.files", 'b', 0, 2}, {"open.at.king", "asleep", 't', 0, 3}, {"open.at.king", "attackers", 't', 0, 2}, {"open.at.king", "queens", 'b', 0, 2},
        {"reach.camp", "islands", 't', 1, 3}, {"reach.camp", "outposts.free", 'o', 0, 2}, {"in.their.half", "outposts.free", 'o', 0, 2}, {"reach.camp", "asleep", 'o', 0, 3}, {"unprotected", "open.files", 'b', 0, 3}, {"unprotected", "queens", 'b', 0, 2}, {"islands", "near.their.king", 't', 3, 9}, {"islands", "phase", 'b', 8, 22},
        {"center.wide", "grip", 't', 2, 7}, {"bishop.pair", "locked", 'b', 0, 2}, {"bishop.pair", "open.files", 'b', 0, 2}, {"bishop.own.fixed", "locked", 'b', 1, 3}, {"knight.central", "locked", 'b', 0, 2}, {"knight.on.rim", "locked", 'b', 0, 2}, {"space.kingside", "asleep", 't', 0, 3}, {"storm", "kings.opposite", 'b', 0, 1}, {"majority.queenside", "phase", 'b', 8, 22}, {"passed", "phase", 'b', 8, 22},
        {"reach.kingside", "outposts.free", 'o', 0, 2}, {"weak.color.facing", "queens", 'b', 0, 2}, {"weak.color.no.bishop", "attackers", 't', 0, 2}, {"weak.color.facing", "attackers", 't', 0, 2}, {"rooks.on.files", "entry", 'o', 0, 2}, {"rooks.on.open", "entry", 'o', 0, 2}, {"advanced", "grip", 't', 2, 7}, {"attackers", "shield", 't', 1, 3}, {"attackers", "queens", 'b', 0, 2}, {"attackers", "defenders", 't', 1, 4}, {"safe.checks", "open.at.king", 't', 0, 2}};
    const auto index = [](const std::vector<std::string>& all, const char* name) { return std::size_t(std::find(all.begin(), all.end(), name) - all.begin()); };
    for (const Ask& q : asks) {
        const std::size_t a = index(sideNames, q.a), b = index(q.whose == 'b' ? climateNames : sideNames, q.b);
        std::printf("%-20s", q.a);
        for (int part = 0; part < 3; ++part) {
            double slope[2], error[2];
            int n = 0;
            for (int half = 0; half < 2; ++half) {
                // cp of what the known terms leave = base * tempo + (known) + value * A
                Remover m;
                std::vector<double> y, z;
                for (const Case& c : cases) {
                    if (c.game % 2 != half) continue;
                    for (Color s : {WHITE, BLACK}) {
                        // Both sides have to be looked at apart, as B may belong to one of them.
                        const double v = q.whose == 'b' ? c.climate[b] : c.side[q.whose == 'o' ? s : opposite(s)][b];
                        if (part == 0 ? v > q.low : part == 2 ? v < q.high : v <= q.low || v >= q.high) continue;
                        if (q.whose == 'b' && s == BLACK) continue;
                        const double sign = s == WHITE ? 1 : -1;
                        std::vector<double> x;
                        for (int t : {terms::PAWNS, terms::KNIGHTS, terms::BISHOPS, terms::ROOKS, terms::QUEENS, terms::TO_MOVE, terms::PASSED, terms::PASSED_FAR}) for (int e : {0, 1}) x.push_back(sign * c.known[std::size_t(2 * t + e)]);
                        if (q.whose != 'b') x.push_back(1), x.push_back(c.side[opposite(s)][a]), x.push_back(c.mid);
                        m.x.push_back(x), m.weight.push_back(c.weight), m.game.push_back(c.game), m.learns.push_back(1);
                        y.push_back(sign * c.cp), z.push_back(q.whose == 'b' ? c.side[s][a] - c.side[opposite(s)][a] : c.side[s][a]);
                        ++n;
                    }
                }
                if (y.size() < 200) { slope[half] = error[half] = 0; continue; }
                m.ready();
                const Found f = goes(m, m.rest(z), m.rest(y), true);
                slope[half] = f.slope, error[half] = f.t ? std::abs(f.slope / f.t) : 0;
            }
            std::printf("  %s%s %-8.8s %+6.1f %+6.1f (+-%.1f, %5d)", part == 0 ? "|" : "|", part == 0 ? "low" : part == 1 ? "mid" : "high", q.b, slope[0], slope[1], error[0], n);
        }
        std::printf("   %s\n", q.whose == 'b' ? "" : q.whose == 'o' ? "(own)" : "(theirs)");
    }
}

// For what a side does: the known part is only who moves, how far the game is and
// which pieces there are, so that "has a rook" isn't found as the reason for a rook move.
void deed(bool two) {
    Remover m;
    struct One { std::size_t i; Color c; };
    std::vector<One> who;
    const auto index = [&](const char* name) { return std::size_t(std::find(sideNames.begin(), sideNames.end(), name) - sideNames.begin()); };
    const std::size_t count[] = {index("knights"), index("bishops"), index("rooks.own"), index("queen")};
    for (std::size_t i = 0; i < cases.size(); ++i) for (Color c : {WHITE, BLACK}) {
        const Case& k = cases[i];
        std::vector<double> x{1, k.mover == c ? 1.0 : 0.0, k.mid, k.mid * k.mid, (c == WHITE ? 1 : -1) * k.cp / 100, k.climate[7], double(c)};
        for (std::size_t j : count) for (Color s : {c, opposite(c)}) x.push_back(k.side[s][j]);
        m.x.push_back(std::move(x)), m.weight.push_back(1), m.game.push_back(k.game), m.learns.push_back(learn(k) ? 1 : test(k) ? 0 : 2);
        who.push_back({i, c});
    }
    m.ready();
    const std::size_t C = climateNames.size(), S = sideNames.size(), F = C + 2 * S, D = deedNames.size();
    const auto name = [&](std::size_t f) { return f < C ? climateNames[f] : f < C + S ? "own " + sideNames[f - C] : "their " + sideNames[f - C - S]; };
    const auto value = [&](const One& o, std::size_t f) { const Case& k = cases[o.i]; return f < C ? k.climate[f] : f < C + S ? k.side[o.c][f - C] : k.side[opposite(o.c)][f - C - S]; };
    std::vector<std::vector<double>> raw(F), z(F), y(D), rest(D);
    parallel(F, [&](std::size_t f) { for (const One& o : who) raw[f].push_back(value(o, f)); z[f] = m.rest(raw[f]); });
    parallel(D, [&](std::size_t d) { for (const One& o : who) y[d].push_back(cases[o.i].deeds[o.c][d]); rest[d] = m.rest(y[d]); });
    // How often is it done where the pattern is strongest (a fifth of the cases), and where it's weakest?
    const auto rates = [&](const std::vector<double>& by, const std::vector<double>& does, double out[2]) {
        std::vector<double> sorted;
        for (std::size_t i = 0; i < by.size(); ++i) if (!m.learns[i]) sorted.push_back(by[i]);
        std::sort(sorted.begin(), sorted.end());
        const double low = sorted[sorted.size() / 5], high = sorted[sorted.size() * 4 / 5];
        double n0 = 0, n1 = 0, d0 = 0, d1 = 0;
        for (std::size_t i = 0; i < by.size(); ++i) if (!m.learns[i]) { if (by[i] <= low) ++n0, d0 += does[i]; if (by[i] >= high) ++n1, d1 += does[i]; }
        out[0] = d0 / std::max(1.0, n0), out[1] = d1 / std::max(1.0, n1);
    };
    struct Out { double t; std::string text; };
    std::vector<std::vector<Out>> found(D);
    std::vector<std::vector<std::size_t>> good(D);
    std::atomic<int> tried{0}, strong{0}, held{0};
    parallel(D, [&](std::size_t d) {
        std::vector<std::pair<double, std::size_t>> order;
        for (std::size_t f = 0; f < F; ++f) {
            ++tried;
            const Found l = goes(m, z[f], rest[d], true);
            if (std::abs(l.t) < 4) continue;
            ++strong;
            const Found a = goes(m, z[f], rest[d], false);
            if (a.t * l.t <= 0 || std::abs(a.t) < 2) continue;
            ++held;
            double r[2];
            rates(raw[f], y[d], r);
            char text[300];
            std::snprintf(text, sizeof text, "  %-34s t %+6.1f, again %+6.1f   done in %2.0f%% where low, %2.0f%% where high", name(f).c_str(), l.t, a.t, 100 * r[0], 100 * r[1]);
            found[d].push_back({std::abs(l.t), text});
            order.push_back({-std::abs(l.t), f});
        }
        std::sort(order.begin(), order.end());
        for (std::size_t i = 0; i < order.size() && i < 60; ++i) good[d].push_back(order[i].second);
    });
    if (!two) {
        for (std::size_t d = 0; d < D; ++d) {
            double all = 0, n = 0;
            for (std::size_t i = 0; i < who.size(); ++i) if (!m.learns[i]) all += y[d][i], ++n;
            std::printf("\n%s (%.0f%% of the time)\n", deedNames[d].c_str(), 100 * all / n);
            std::sort(found[d].begin(), found[d].end(), [](const Out& a, const Out& b) { return a.t > b.t; });
            for (std::size_t i = 0; i < found[d].size() && i < 16; ++i) std::printf("%s\n", found[d][i].text.c_str());
        }
        std::printf("\n%d tried, %d stood out, %d of them again in the other games\n", int(tried), int(strong), int(held));
        return;
    }
    // Two at a time: more than both of them alone would do.
    tried = strong = held = 0;
    struct Job { std::size_t d, a, b; };
    std::vector<Job> jobs;
    for (std::size_t d = 0; d < D; ++d) for (std::size_t i = 0; i < good[d].size(); ++i) for (std::size_t j = i + 1; j < good[d].size(); ++j) jobs.push_back({d, good[d][i], good[d][j]});
    std::vector<Out> both(jobs.size());
    parallel(jobs.size(), [&](std::size_t q) {
        const Job job = jobs[q];
        ++tried;
        const std::vector<double>&u = z[job.a], &v = z[job.b];
        std::vector<double> p(u.size());
        for (std::size_t i = 0; i < u.size(); ++i) p[i] = u[i] * v[i];
        // Without what u and v do by themselves.
        Remover small;
        small.weight = m.weight, small.game = m.game, small.learns = m.learns;
        small.x.resize(u.size());
        double g[3][4] = {};
        for (std::size_t i = 0; i < u.size(); ++i) if (m.learns[i] == 1) { const double c[3] = {1, u[i], v[i]}; for (int r = 0; r < 3; ++r) for (int s = 0; s < 3; ++s) g[r][s] += c[r] * c[s]; }
        const auto without = [&](const std::vector<double>& x) {
            double a[3][4];
            std::memcpy(a, g, sizeof a);
            for (int r = 0; r < 3; ++r) a[r][3] = 0, a[r][r] += 1e-6;
            for (std::size_t i = 0; i < x.size(); ++i) if (m.learns[i] == 1) a[0][3] += x[i], a[1][3] += u[i] * x[i], a[2][3] += v[i] * x[i];
            for (int i = 0; i < 3; ++i) for (int r = 0; r < 3; ++r) if (r != i) { const double f = a[r][i] / a[i][i]; for (int s = 0; s < 4; ++s) a[r][s] -= f * a[i][s]; }
            std::vector<double> out(x.size());
            for (std::size_t i = 0; i < x.size(); ++i) out[i] = x[i] - a[0][3] / a[0][0] - a[1][3] / a[1][1] * u[i] - a[2][3] / a[2][2] * v[i];
            return out;
        };
        const std::vector<double> pr = without(p), yr = without(rest[job.d]);
        const Found l = goes(m, pr, yr, true);
        if (std::abs(l.t) < 5) return;
        ++strong;
        const Found a = goes(m, pr, yr, false);
        if (a.t * l.t <= 0 || std::abs(a.t) < 2.5) return;
        ++held;
        // The four corners: neither, one, the other, both (above the middle or not).
        double hit[4] = {}, all[4] = {};
        for (std::size_t i = 0; i < u.size(); ++i) if (!m.learns[i]) { const int k = (u[i] > 0) + 2 * (v[i] > 0); hit[k] += y[job.d][i], ++all[k]; }
        char text[400];
        std::snprintf(text, sizeof text, "%-22s %-30s + %-30s t %+5.1f, again %+5.1f   neither %2.0f%%, first %2.0f%%, second %2.0f%%, both %2.0f%%", deedNames[job.d].c_str(), name(job.a).c_str(), name(job.b).c_str(), l.t, a.t,
                      100 * hit[0] / std::max(1.0, all[0]), 100 * hit[1] / std::max(1.0, all[1]), 100 * hit[2] / std::max(1.0, all[2]), 100 * hit[3] / std::max(1.0, all[3]));
        both[q] = {std::abs(l.t), text};
    });
    std::sort(both.begin(), both.end(), [](const Out& a, const Out& b) { return a.t > b.t; });
    for (std::size_t i = 0; i < both.size() && i < 260 && !both[i].text.empty(); ++i) std::printf("%s\n", both[i].text.c_str());
    std::printf("%d tried, %d stood out, %d of them again in the other games\n", int(tried), int(strong), int(held));
}

// One position in which one side chooses.
struct Choice {
    int game; double cp, mid, pawns;
    std::vector<double> x, picked, share;  // the patterns, the kind of the move, how many of the moves are of each kind
};
std::vector<Choice> choices;
std::vector<std::string> kindNames, factorNames;
void load_choices(const char* file) {
    std::vector<std::string> lines;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    std::vector<std::vector<Choice>> found(lines.size());
    { Board b; kindNames = kinds(MoveScene(b), Move(Square(12), Square(28))).names; for (const auto& n : climate(b).names) factorNames.push_back(n); for (const char* who : {"own ", "their "}) for (const auto& n : side(b, WHITE).names) factorNames.push_back(who + n); }
    parallel(lines.size(), [&](std::size_t i) {
        std::stringstream s(lines[i]);
        std::string g, cp, fen, moves, w;
        std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t'), std::getline(s, moves);
        Board b;
        b.set_fen(fen);
        std::istringstream m(moves);
        // The first two moves of the line: later ones aren't thought through as well.
        for (int ply = 0; ply < 2 && m >> w; ++ply) {
            const Move best = parse_uci(b, w);
            if (best.is_null()) break;
            if (!best.is_capture() && !best.is_promotion() && !b.in_check()) {
                Choice c;
                c.game = std::atoi(g.c_str()), c.mid = std::min(24, b.game_phase()) / 24.0, c.cp = (b.side_to_move() == WHITE ? 1 : -1) * std::atoi(cp.c_str()) / 100.0, c.pawns = n(b.pieces(PAWN));
                const MoveScene scene(b);
                const Color own = b.side_to_move();
                std::vector<double> sum;
                double count = 0;
                MoveList legal;
                generate_legal_moves(b, legal);
                for (const Move x : legal) {
                    if (x.is_capture() || x.is_promotion()) continue;
                    if (x != best) {  // Sensible: it doesn't lose anything at once.
                        Board after = b;
                        after.make_move(x);
                        if (loose_pieces(after, own)) continue;
                    }
                    const std::vector<double> v = kinds(scene, x).values;
                    if (sum.empty()) sum.resize(v.size());
                    for (std::size_t j = 0; j < v.size(); ++j) sum[j] += v[j];
                    ++count;
                    if (x == best) c.picked = v;
                }
                if (count >= 4 && !c.picked.empty()) {
                    for (double& v : sum) v /= count;
                    c.share = sum;
                    c.x = climate(b).values;
                    for (Color y : {own, opposite(own)}) for (double v : side(b, y).values) c.x.push_back(v);
                    found[i].push_back(std::move(c));
                }
            }
            b.make_move(best);
        }
    });
    for (auto& f : found) for (Choice& c : f) choices.push_back(std::move(c));
}
void choose(bool two) {
    const std::size_t K = kindNames.size(), F = factorNames.size();
    std::vector<std::string> out(K);
    std::atomic<int> tried{0}, strong{0}, held{0}, tried2{0}, strong2{0}, held2{0};
    parallel(K, [&](std::size_t k) {
        // Only where there is a choice between such a move and others.
        std::vector<const Choice*> who;
        for (const Choice& c : choices) if (c.share[k] > 0 && c.share[k] < 1) who.push_back(&c);
        if (who.size() < 1500) return;
        Remover m;
        std::vector<double> y;
        double base = 0, chance = 0;
        for (const Choice* c : who) {
            const double s = c->share[k];
            m.x.push_back({1, s, s * s, std::sqrt(s), c->mid, c->mid * c->mid, c->mid * s, c->cp, c->pawns, c->pawns * s});
            m.weight.push_back(1), m.game.push_back(c->game), m.learns.push_back(c->game < learn_ ? 1 : c->game >= from_ && c->game < until_ ? 0 : 2);
            y.push_back(c->picked[k]), base += c->picked[k], chance += s;
        }
        m.ready();
        const std::vector<double> rest = m.rest(y);
        struct Hit { double t; std::string text; std::size_t f; };
        std::vector<Hit> hits_;
        std::vector<std::vector<double>> z(F);
        for (std::size_t f = 0; f < F; ++f) {
            std::vector<double> raw;
            for (const Choice* c : who) raw.push_back(c->x[f]);
            z[f] = m.rest(raw);
            ++tried;
            const Found l = goes(m, z[f], rest, true);
            if (std::abs(l.t) < 4) continue;
            ++strong;
            const Found a = goes(m, z[f], rest, false);
            if (a.t * l.t <= 0 || std::abs(a.t) < 2) continue;
            ++held;
            std::vector<double> sorted;
            for (std::size_t i = 0; i < raw.size(); ++i) if (!m.learns[i]) sorted.push_back(raw[i]);
            std::sort(sorted.begin(), sorted.end());
            const double low = sorted[sorted.size() / 5], high = sorted[sorted.size() * 4 / 5];
            double q[6] = {};
            for (std::size_t i = 0; i < raw.size(); ++i) if (!m.learns[i]) { if (raw[i] <= low) ++q[0], q[1] += y[i], q[2] += who[i]->share[k]; if (raw[i] >= std::max(high, low + 1e-9)) ++q[3], q[4] += y[i], q[5] += who[i]->share[k]; }
            char text[300];
            std::snprintf(text, sizeof text, "  %-32s t %+6.1f, again %+6.1f   low (%g): %2.0f%% (chance %2.0f%%)   high (%g): %2.0f%% (chance %2.0f%%)", factorNames[f].c_str(), l.t, a.t, low, 100 * q[1] / std::max(1.0, q[0]), 100 * q[2] / std::max(1.0, q[0]), high, 100 * q[4] / std::max(1.0, q[3]), 100 * q[5] / std::max(1.0, q[3]));
            hits_.push_back({std::abs(l.t), text, f});
        }
        std::sort(hits_.begin(), hits_.end(), [](const Hit& a, const Hit& b) { return a.t > b.t; });
        char head[200];
        std::snprintf(head, sizeof head, "\n%s: picked %.0f%%, chance %.0f%% (%zu positions)\n", kindNames[k].c_str(), 100 * base / double(who.size()), 100 * chance / double(who.size()), who.size());
        out[k] = head;
        if (!two) { for (std::size_t i = 0; i < hits_.size() && i < 14; ++i) out[k] += hits_[i].text + "\n"; return; }
        // Two at a time, of those that matter alone: more than both alone would do.
        std::vector<Hit> both;
        for (std::size_t i = 0; i < hits_.size() && i < 40; ++i) for (std::size_t j = i + 1; j < hits_.size() && j < 40; ++j) {
            const std::vector<double>&u = z[hits_[i].f], &v = z[hits_[j].f];
            Remover small;
            small.weight = m.weight, small.game = m.game, small.learns = m.learns;
            std::vector<double> p;
            for (std::size_t q = 0; q < u.size(); ++q) small.x.push_back({1, u[q], v[q], u[q] * u[q], v[q] * v[q]}), p.push_back(u[q] * v[q]);
            // (parallel inside parallel is fine here: these are short)
            small.ready();
            const std::vector<double> pr = small.rest(p), yr = small.rest(rest);
            ++tried2;
            const Found l = goes(m, pr, yr, true);
            if (std::abs(l.t) < 4.5) continue;
            ++strong2;
            const Found a = goes(m, pr, yr, false);
            if (a.t * l.t <= 0 || std::abs(a.t) < 2.5) continue;
            ++held2;
            double hit[4] = {}, all[4] = {}, by[4] = {};
            for (std::size_t q = 0; q < u.size(); ++q) if (!m.learns[q]) { const int w = (u[q] > 0) + 2 * (v[q] > 0); hit[w] += y[q], by[w] += who[q]->share[k], ++all[w]; }
            char text[400];
            std::snprintf(text, sizeof text, "  %-30s + %-30s t %+5.1f, again %+5.1f   neither %2.0f (%2.0f), first %2.0f (%2.0f), second %2.0f (%2.0f), both %2.0f (%2.0f)", factorNames[hits_[i].f].c_str(), factorNames[hits_[j].f].c_str(), l.t, a.t,
                          100 * hit[0] / std::max(1.0, all[0]), 100 * by[0] / std::max(1.0, all[0]), 100 * hit[1] / std::max(1.0, all[1]), 100 * by[1] / std::max(1.0, all[1]), 100 * hit[2] / std::max(1.0, all[2]), 100 * by[2] / std::max(1.0, all[2]), 100 * hit[3] / std::max(1.0, all[3]), 100 * by[3] / std::max(1.0, all[3]));
            both.push_back({std::abs(l.t), text, 0});
        }
        std::sort(both.begin(), both.end(), [](const Hit& a, const Hit& b) { return a.t > b.t; });
        for (std::size_t i = 0; i < both.size() && i < 12; ++i) out[k] += both[i].text + "\n";
        if (both.empty()) out[k].clear();
    });
    for (const std::string& s : out) std::printf("%s", s.c_str());
    std::printf("\nalone: %d tried, %d stood out, %d of them again in the other games\n", int(tried), int(strong), int(held));
    if (two) std::printf("two at a time: %d tried, %d stood out, %d of them again\n", int(tried2), int(strong2), int(held2));
}

// How the patterns work together. Each kind of move has a weight, and each
// pattern adds to it or takes from it:
//
//   how good a move looks = sum over its kinds of (base + sum over the patterns of weight * pattern)
//
// Fitted so that the move Stockfish picks stands out among all the sensible ones
// (a softmax over them). Small weights are pulled to 0, so what is left are the
// patterns that say something of their own.
struct Turn { int game, best; std::vector<float> f; std::vector<std::uint64_t> moves; };
struct Model {
    std::size_t K = 0, F = 0;
    std::vector<float> w;  // K * (F + 1), the base last
    void weights(const Turn& t, std::vector<float>& g) const {
        g.assign(K, 0);
        for (std::size_t k = 0; k < K; ++k) { const float* row = &w[k * (F + 1)]; float v = row[F]; for (std::size_t f = 0; f < F; ++f) v += row[f] * t.f[f]; g[k] = v; }
    }
    static float score(std::uint64_t kinds, const std::vector<float>& g) { float s = 0; for (; kinds; kinds &= kinds - 1) s += g[std::size_t(std::countr_zero(kinds))]; return s; }
};
struct Fit { double loss = 0, first = 0, three = 0, count = 0; };
Fit judge(const Model& m, const std::vector<const Turn*>& on) {
    std::vector<Fit> parts(14);
    parallel(14, [&](std::size_t p) {
        std::vector<float> g;
        for (std::size_t i = p; i < on.size(); i += 14) {
            const Turn& t = *on[i];
            m.weights(t, g);
            const float own = Model::score(t.moves[std::size_t(t.best)], g);
            double sum = 0;
            int above = 0, same = 0;
            for (std::uint64_t x : t.moves) { const float s = Model::score(x, g); sum += std::exp(double(s - own)), above += s > own, same += s == own; }
            parts[p].loss += std::log(sum), parts[p].first += above == 0 ? 1.0 / same : 0, parts[p].three += above < 3 ? std::min(1.0, double(3 - above) / same) : 0, ++parts[p].count;
        }
    });
    Fit f;
    for (const Fit& p : parts) f.loss += p.loss, f.first += p.first, f.three += p.three, f.count += p.count;
    f.loss /= f.count, f.first /= f.count, f.three /= f.count;
    return f;
}
Model train(const std::vector<const Turn*>& on, const std::vector<const Turn*>& stop, std::size_t K, std::size_t F, const std::vector<char>& use, float pull) {
    Model m, best;
    m.K = K, m.F = F, m.w.assign(K * (F + 1), 0);
    std::vector<float> speed(m.w.size(), 1e-6f);
    double least = 1e9;
    int worse = 0;
    std::mt19937 r(5);
    std::vector<const Turn*> order = on;
    for (int epoch = 0; epoch < 60 && worse < 4; ++epoch) {
        std::shuffle(order.begin(), order.end(), r);
        constexpr std::size_t BATCH = 1024;
        for (std::size_t at = 0; at < order.size(); at += BATCH) {
            const std::size_t end = std::min(order.size(), at + BATCH);
            std::vector<std::vector<float>> grads(14, std::vector<float>(m.w.size(), 0));
            parallel(14, [&](std::size_t p) {
                std::vector<float> g, d(K);
                for (std::size_t i = at + p; i < end; i += 14) {
                    const Turn& t = *order[i];
                    m.weights(t, g);
                    std::vector<float> s;
                    float top = -1e9f, sum = 0;
                    for (std::uint64_t x : t.moves) s.push_back(Model::score(x, g)), top = std::max(top, s.back());
                    for (float& v : s) v = std::exp(v - top), sum += v;
                    std::fill(d.begin(), d.end(), 0.0f);
                    for (std::size_t j = 0; j < s.size(); ++j) for (std::uint64_t x = t.moves[j]; x; x &= x - 1) d[std::size_t(std::countr_zero(x))] += s[j] / sum;
                    for (std::uint64_t x = t.moves[std::size_t(t.best)]; x; x &= x - 1) d[std::size_t(std::countr_zero(x))] -= 1;
                    for (std::size_t k = 0; k < K; ++k) if (d[k] != 0) { float* row = &grads[p][k * (F + 1)]; for (std::size_t f = 0; f < F; ++f) row[f] += d[k] * t.f[f]; row[F] += d[k]; }
                }
            });
            for (std::size_t i = 0; i < m.w.size(); ++i) {
                const std::size_t f = i % (F + 1);
                if (f < F && !use[f]) continue;
                float g = 0;
                for (const auto& x : grads) g += x[i];
                g /= float(end - at);
                speed[i] += g * g;
                const float step = 0.05f / std::sqrt(speed[i]);
                m.w[i] -= step * g;
                if (f < F) { const float cut = step * pull; m.w[i] = m.w[i] > cut ? m.w[i] - cut : m.w[i] < -cut ? m.w[i] + cut : 0; }
            }
        }
        const double now = judge(m, stop).loss;
        if (now < least - 1e-5) least = now, best = m, worse = 0; else ++worse;
    }
    return best;
}
void model(const char* file, const char* out) {
    std::vector<std::string> lines;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    { Board b; kindNames = kinds(MoveScene(b), Move(Square(12), Square(28))).names; for (const auto& n : climate(b).names) factorNames.push_back(n); for (const char* who : {"own ", "their "}) for (const auto& n : side(b, WHITE).names) factorNames.push_back(who + n); }
    const std::size_t K = kindNames.size(), F = factorNames.size();
    if (K > 64) { std::printf("too many kinds\n"); return; }
    std::vector<std::vector<Turn>> found(lines.size());
    parallel(lines.size(), [&](std::size_t i) {
        std::stringstream s(lines[i]);
        std::string g, cp, fen, w;
        std::getline(s, g, '\t'), std::getline(s, cp, '\t'), std::getline(s, fen, '\t');
        Board b;
        b.set_fen(fen);
        for (int ply = 0; ply < 2 && s >> w; ++ply) {
            const Move best = parse_uci(b, w);
            if (best.is_null()) break;
            if (!best.is_capture() && !best.is_promotion() && !b.in_check()) {
                Turn t{std::atoi(g.c_str()), -1, {}, {}};
                const MoveScene scene(b);
                const Color own = b.side_to_move();
                MoveList legal;
                generate_legal_moves(b, legal);
                for (const Move x : legal) {
                    if (x.is_capture() || x.is_promotion()) continue;
                    if (x != best) { Board after = b; after.make_move(x); if (loose_pieces(after, own)) continue; }
                    const std::vector<double> v = kinds(scene, x).values;
                    std::uint64_t bits = 0;
                    for (std::size_t k = 0; k < K; ++k) if (v[k]) bits |= 1ULL << k;
                    if (x == best) t.best = int(t.moves.size());
                    t.moves.push_back(bits);
                }
                if (t.moves.size() >= 4 && t.best >= 0) {
                    for (double v : climate(b).values) t.f.push_back(float(v));
                    for (Color y : {own, opposite(own)}) for (double v : side(b, y).values) t.f.push_back(float(v));
                    found[i].push_back(std::move(t));
                }
            }
            b.make_move(best);
        }
    });
    std::vector<Turn> all;
    for (auto& f : found) for (Turn& t : f) all.push_back(std::move(t));
    std::vector<double> mean(F, 0), spread(F, 0);
    double count = 0;
    for (const Turn& t : all) if (t.game < learn_) { ++count; for (std::size_t f = 0; f < F; ++f) mean[f] += t.f[f], spread[f] += double(t.f[f]) * t.f[f]; }
    for (std::size_t f = 0; f < F; ++f) mean[f] /= count, spread[f] = std::sqrt(std::max(1e-9, spread[f] / count - mean[f] * mean[f]));
    for (Turn& t : all) for (std::size_t f = 0; f < F; ++f) t.f[f] = std::clamp(float((t.f[f] - mean[f]) / spread[f]), -4.0f, 4.0f);
    std::vector<const Turn*> learning, stop, testing;
    for (const Turn& t : all) (t.game < learn_ ? (t.game % 8 == 0 ? stop : learning) : testing).push_back(&t);
    std::erase_if(testing, [](const Turn* t) { return t->game < from_ || t->game >= until_; });
    double chance = 0, chance3 = 0;
    for (const Turn* t : testing) chance += 1.0 / double(t->moves.size()), chance3 += std::min(1.0, 3.0 / double(t->moves.size()));
    std::printf("%zu turns to learn from, %zu to stop by, %zu to test with\nby chance: first %.1f%%, among three %.1f%%\n", learning.size(), stop.size(), testing.size(), 100 * chance / double(testing.size()), 100 * chance3 / double(testing.size()));
    const auto show = [&](const char* what, const Model& m) { const Fit f = judge(m, testing); std::size_t n = 0; for (std::size_t i = 0; i < m.w.size(); ++i) n += m.w[i] != 0; std::printf("%-58s loss %.4f, first %.1f%%, among three %.1f%% (%zu weights)\n", what, f.loss, 100 * f.first, 100 * f.three, n), std::fflush(stdout); };
    std::vector<char> none(F, 0), every(F, 1), rough(F, 0);
    for (const char* n : {"phase", "pawns", "queens"}) rough[std::size_t(std::find(factorNames.begin(), factorNames.end(), n) - factorNames.begin())] = 1;
    show("only the kind of the move", train(learning, stop, K, F, none, 0));
    show("... and how far the game is", train(learning, stop, K, F, rough, 1e-5f));
    Model best;
    double least = 1e9;
    for (const float pull : {1e-3f, 3e-3f, 1e-2f}) {
        const Model m = train(learning, stop, K, F, every, pull);
        show(("... and all patterns, pull " + std::to_string(pull)).c_str(), m);
        if (const double l = judge(m, stop).loss; l < least) least = l, best = m;
    }
    // Without one family of patterns: how much was it good for?
    struct Row { double v; std::string text; };
    std::vector<Row> rows;
    for (std::size_t k = 0; k < K; ++k) for (std::size_t f = 0; f < F; ++f) if (const float v = best.w[k * (F + 1) + f]; v != 0) { char t[200]; std::snprintf(t, sizeof t, "%+.3f  %-26s <- %s", v, kindNames[k].c_str(), factorNames[f].c_str()); rows.push_back({std::abs(v), t}); }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.v > b.v; });
    for (std::size_t i = 0; i < rows.size() && i < 150; ++i) std::printf("%s\n", rows[i].text.c_str());
    if (!out) return;
    std::ofstream o(out);
    for (std::size_t f = 0; f < F; ++f) o << "f " << factorNames[f] << '\t' << mean[f] << '\t' << spread[f] << '\n';
    for (std::size_t k = 0; k < K; ++k) { o << "k " << kindNames[k] << '\t' << best.w[k * (F + 1) + F] << '\n'; for (std::size_t f = 0; f < F; ++f) if (const float v = best.w[k * (F + 1) + f]; v != 0) o << "w " << kindNames[k] << '\t' << factorNames[f] << '\t' << v << '\n'; }
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 3) return std::printf("pattern_study POSITIONS worth|pairs|deeds|deed-pairs\n"), 1;
    for (int i = 3; i + 1 < argc; i += 2) (std::string(argv[i]) == "--from" ? from_ : std::string(argv[i]) == "--learn" ? learn_ : until_) = std::atoi(argv[i + 1]);
    if (std::string(argv[2]) == "model") return model(argv[1], argc % 2 == 0 ? argv[argc - 1] : nullptr), 0;
    if (const std::string w = argv[2]; w == "choice" || w == "choice-pairs") {
        load_choices(argv[1]);
        std::printf("%zu choices\n", choices.size());
        choose(w == "choice-pairs");
        return 0;
    }
    load(argv[1]);
    int a = 0, b = 0;
    for (const Case& c : cases) a += learn(c), b += test(c);
    std::printf("%d positions to learn from, %d to confirm with; %zu patterns of the board, %zu of a side, %zu deeds\n", a, b, climateNames.size(), sideNames.size(), deedNames.size());
    const std::string what = argv[2];
    if (what == "worth") worth();
    else if (what == "pairs") pairs();
    else if (what == "connect") connect();
    else deed(what == "deed-pairs");
}
