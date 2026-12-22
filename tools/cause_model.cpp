// Which patterns on the board are the reason for an idea, and which only
// come along with it? cause_study.cpp compares one cause at a time, so
// "a file without their pawns" gets the credit for pushing passed pawns, which
// stand on such files. Here the causes compete: for each idea, one after the
// other, the cause is picked that explains most of what the ones before it
// don't (a logistic regression that grows). When single causes have nothing
// more to say, pairs of them ("both hold") may.
//
//   cause_model TRAIN TEST [--threads N] [--out FILE] [--most N]
//
// TRAIN and TEST were written by "plan_lines --only-ref". A fifth of TRAIN is
// kept aside: a cause only stays if it helps there too. TEST is only looked at
// in the end, to say how much the causes tell about an idea: "auc" is how
// often, of two things of the same kind, one the idea was carried out with and
// one it wasn't, the model prefers the right one (50% is guessing).
//
// Something an idea can't do without (a passed pawn, to push it) is no news.
// Such conditions are found first, and then only what meets them is looked at:
// which of the passed pawns are pushed?

#include <cmath>
#include <cstdio>
#include <mutex>

#include "cause_data.h"

namespace {

// What a model is about: one of our pieces, our pawns, something of theirs,
// an empty square, or the position as a whole.
enum Kind { OUR_PIECE, OUR_PAWN, THEIRS, EMPTY, WHOLE, KIND_NB };
const char* const KIND_NAME[] = {"your piece", "your pawn", "their piece or pawn", "empty square", "position"};

int kind_of(int what) { return what == 12 ? EMPTY : what >= 6 ? THEIRS : what == 0 ? OUR_PAWN : OUR_PIECE; }

struct Set {
    const Data& d;
    std::vector<std::size_t> positions;   // the ones to use
};

struct Picked {
    int a, b = -1;        // the cause, or two
    double weight = 0;    // what it adds to the log odds
    double gain = 0;      // chi-square when it was picked
};
struct Model {
    int effect = 0, kind = 0;
    std::vector<int> needs;
    std::vector<Picked> causes;
    std::vector<double> base;  // log odds per group
    double shift = 0;
    double count = 0, happened = 0;
};

double chance(double odds) { return 1 / (1 + std::exp(-odds)); }

class Fitter {
public:
    Fitter(const Data& data, int effect, int kind) : d(data) { m.effect = effect; m.kind = kind; }

    Model m;

    Bitboard holds(const Picked& c, std::size_t p) const { return d.causes[c.a][p] & (c.b < 0 ? ~Bitboard{0} : d.causes[c.b][p]); }

    // The things the model is about, in one position. For the whole position
    // that's one "square", a1, and a cause holds if it does anywhere.
    Bitboard units(std::size_t p) const {
        const Row& r = d.rows[p];
        Bitboard u = 0;
        if (m.kind == WHOLE) u = 1;
        else for (int s = 0; s < 64; ++s) if (kind_of(r.square[s] / 128) == m.kind) u |= Bitboard{1} << s;
        for (int n : m.needs) u &= m.kind == WHOLE ? Bitboard(d.causes[n][p] != 0) : d.causes[n][p];
        return u;
    }
    Bitboard on(const Picked& c, std::size_t p) const {
        const Bitboard h = holds(c, p);
        if (m.kind != WHOLE) return h;
        return c.b < 0 ? Bitboard(h != 0) : Bitboard(d.causes[c.a][p] && d.causes[c.b][p]);
    }
    Bitboard happened(std::size_t p) const {
        const Row& r = d.rows[p];
        return m.kind == WHOLE ? Bitboard(r.any[m.effect]) : r.where[m.effect];
    }
    int group(std::size_t p, int s) const { return m.kind == WHOLE ? d.rows[p].boardGroup : d.rows[p].square[s]; }

    double odds(std::size_t p, int s) const {
        double f = m.base[group(p, s)] + m.shift;
        for (const Picked& c : m.causes) if (on(c, p) >> s & 1) f += c.weight;
        return f;
    }

    void fit(const std::vector<std::size_t>& train, const std::vector<std::size_t>& check, int most) {
        const int causes = int(d.causes.size());
        // Conditions: nearly every case has them, and few things do.
        for (int round = 0; round < 4; ++round) {
            std::vector<double> with(causes), withHappened(causes);
            double all = 0, allHappened = 0;
            for (std::size_t p : train) {
                const Bitboard u = units(p), y = happened(p) & u;
                if (!u) continue;
                all += std::popcount(u);
                allHappened += std::popcount(y);
                for (int c = 0; c < causes; ++c) {
                    const Bitboard h = on({c}, p) & u;
                    with[c] += std::popcount(h);
                    withHappened[c] += std::popcount(h & y);
                }
            }
            if (allHappened < 150) return;
            int best = -1;
            double tightest = m.kind == WHOLE ? 0.6 : 0.9;
            for (int c = 0; c < causes; ++c)
                if (withHappened[c] >= 0.985 * allHappened && with[c] < tightest * all) { best = c; tightest = with[c] / all; }
            if (best < 0) break;
            m.needs.push_back(best);
        }

        // Start with how often it happens in each group.
        const int groups = m.kind == WHOLE ? BOARD_GROUPS : SQUARE_GROUPS;
        std::vector<double> n(groups), y(groups);
        std::vector<Bitboard> u(d.rows.size()), hap(d.rows.size());
        for (const auto* set : {&train, &check})
            for (std::size_t p : *set) { u[p] = units(p); hap[p] = happened(p) & u[p]; }
        for (std::size_t p : train)
            for (Bitboard b = u[p]; b;) {
                const int s = pop_lsb(b), g = group(p, s);
                ++n[g];
                y[g] += hap[p] >> s & 1;
            }
        for (int g = 0; g < groups; ++g) { m.count += n[g]; m.happened += y[g]; }
        const double mean = m.happened / m.count;
        m.base.resize(groups);
        // A small group leans on the larger one it's in: the same kind of
        // piece, with as many pieces left.
        const int wide = m.kind == WHOLE ? 6 : 32;
        std::vector<double> nWide(groups / wide + 1), yWide(groups / wide + 1);
        for (int g = 0; g < groups; ++g) { nWide[g / wide] += n[g]; yWide[g / wide] += y[g]; }
        for (int g = 0; g < groups; ++g) {
            const double around = (yWide[g / wide] + 0.1 * mean) / (nWide[g / wide] + 0.1);
            const double r = std::clamp((y[g] + 20 * around) / (n[g] + 20), 1e-5, 1 - 1e-5);
            m.base[g] = std::log(r / (1 - r));
        }

        // The log odds of everything, kept up to date.
        std::vector<std::size_t> offset(d.rows.size());
        std::size_t total = 0;
        for (const auto* set : {&train, &check}) for (std::size_t p : *set) { offset[p] = total; total += std::popcount(u[p]); }
        std::vector<float> f(total);
        for (const auto* set : {&train, &check})
            for (std::size_t p : *set) { std::size_t at = offset[p]; for (Bitboard b = u[p]; b;) { const int s = pop_lsb(b); f[at++] = float(m.base[group(p, s)]); } }

        auto loss = [&](const std::vector<std::size_t>& set) {
            double sum = 0;
            for (std::size_t p : set) {
                std::size_t at = offset[p];
                for (Bitboard b = u[p]; b;) { const int s = pop_lsb(b); const double x = f[at++]; sum += std::log1p(std::exp(hap[p] >> s & 1 ? -x : x)); }
            }
            return sum;
        };
        auto add = [&](const Picked* c, double w) {
            for (const auto* set : {&train, &check})
                for (std::size_t p : *set) {
                    const Bitboard h = c ? on(*c, p) & u[p] : u[p];
                    if (!h) continue;
                    std::size_t at = offset[p];
                    for (Bitboard b = u[p]; b; ++at) if (h >> pop_lsb(b) & 1) f[at] += float(w);
                }
        };
        // Slope and curvature of the likelihood for a cause's weight.
        auto step = [&](const Picked* c) {
            double g = 0, h = 0;
            for (std::size_t p : train) {
                const Bitboard has = c ? on(*c, p) & u[p] : u[p];
                if (!has) continue;
                std::size_t at = offset[p];
                for (Bitboard b = u[p]; b; ++at) {
                    const int s = pop_lsb(b);
                    if (!(has >> s & 1)) continue;
                    const double q = chance(f[at]);
                    g += double(hap[p] >> s & 1) - q;
                    h += q * (1 - q);
                }
            }
            return g / (h + 3);  // a little pull towards zero
        };

        std::vector<char> used(causes), dropped(causes);
        double before = loss(check);
        bool pairs = false;
        std::vector<std::pair<int, int>> candidates;
        std::vector<double> single(causes);
        int misses = 0;
        while (int(m.causes.size()) < most) {
            // Residuals, once for all causes.
            std::vector<float> res(total), curve(total);
            std::vector<double> posG(d.rows.size()), posH(d.rows.size());
            double G = 0, H = 0;
            for (std::size_t p : train) {
                std::size_t at = offset[p];
                for (Bitboard b = u[p]; b; ++at) {
                    const int s = pop_lsb(b);
                    const double q = chance(f[at]);
                    res[at] = float(double(hap[p] >> s & 1) - q);
                    curve[at] = float(q * (1 - q));
                    posG[p] += res[at];
                    posH[p] += curve[at];
                }
                G += posG[p];
                H += posH[p];
            }
            // How much better a weight for this cause would make it. What
            // happens in one position hangs together, so the spread is taken
            // over positions.
            auto gain = [&](const Picked& c) {
                double g = 0, h = 0, spread = 0;
                int in = 0;
                for (std::size_t p : train) {
                    const Bitboard has = on(c, p) & u[p];
                    if (!has) continue;
                    ++in;
                    double pg = 0;
                    if (has == u[p]) { pg = posG[p]; h += posH[p]; }
                    else {
                        // The entries of the units it holds for.
                        for (Bitboard b = has; b;) {
                            const int s = pop_lsb(b);
                            const std::size_t at = offset[p] + std::popcount(u[p] & ((Bitboard{1} << s) - 1));
                            pg += res[at];
                            h += curve[at];
                        }
                    }
                    g += pg;
                    spread += pg * pg;
                }
                if (in < 80 || h < 5 || H - h < 5) return 0.0;
                const double part = h / H, net = g - part * G;  // beyond a shift of everything
                return net * net / (std::max(spread, h) * (1 - part) + 1e-9);
            };
            Picked best{-1};
            if (!pairs) {
                for (int c = 0; c < causes; ++c) {
                    if (used[c] || dropped[c]) continue;
                    const double x = gain({c});
                    if (m.causes.empty()) single[c] = x;
                    if (x > best.gain) best = {c, -1, 0, x};
                }
            } else {
                for (const auto& [a, b] : candidates) {
                    if (std::any_of(m.causes.begin(), m.causes.end(), [&, a = a, b = b](const Picked& c) { return c.a == a && c.b == b; })) continue;
                    const double x = gain({a, b});
                    if (x > best.gain) best = {a, b, 0, x};
                }
            }
            // 16: four standard deviations, against luck among hundreds; pairs
            // are many more.
            const bool enough = best.a >= 0 && best.gain > (pairs ? 25 : 16);
            bool kept = false;
            if (enough) {
                m.causes.push_back(best);
                const std::vector<float> saved = f;
                const std::vector<Picked> savedCauses = m.causes;
                const double savedShift = m.shift;
                for (int sweep = 0; sweep < 3; ++sweep) {
                    // The new one and the shift each time, the others once.
                    for (std::size_t k = m.causes.size(); k-- > 0;) {
                        if (sweep && k + 1 < m.causes.size()) continue;
                        const double w = std::clamp(step(&m.causes[k]), -1.5, 1.5);
                        m.causes[k].weight += w;
                        add(&m.causes[k], w);
                    }
                    const double w = step(nullptr);
                    m.shift += w;
                    add(nullptr, w);
                }
                const double now = loss(check);
                if (now < before - 0.5) { before = now; kept = true; misses = 0; if (!pairs) used[best.a] = 1; }
                else {
                    f = saved;
                    m.causes = savedCauses;
                    m.causes.pop_back();
                    m.shift = savedShift;
                    if (!pairs) dropped[best.a] = 1;
                    else std::erase(candidates, std::pair(best.a, best.b));
                    ++misses;
                }
            }
            if (kept || (enough && misses < 6)) continue;
            if (pairs) break;
            // On to pairs, of the causes that say most by themselves and those picked.
            pairs = true;
            misses = 0;
            std::vector<int> top;
            for (int c = 0; c < causes; ++c) if (single[c] > 16) top.push_back(c);
            std::sort(top.begin(), top.end(), [&](int a, int b) { return single[a] + 1e6 * used[a] > single[b] + 1e6 * used[b]; });
            if (top.size() > 45) top.resize(45);
            for (std::size_t i = 0; i < top.size(); ++i) for (std::size_t j = i + 1; j < top.size(); ++j) candidates.push_back({top[i], top[j]});
        }
    }

private:
    const Data& d;
};

// How often the model prefers a thing the idea was carried out with, against
// one in another position with a like kind; `plain`: the groups alone.
void judge(const Data& test, const Fitter& like, double& auc, double& plain, double& lift, double& happenedRate, double& topRate) {
    Fitter f(test, like.m.effect, like.m.kind);
    f.m = like.m;
    std::vector<std::pair<double, bool>> by, base;
    for (std::size_t p = 0; p < test.rows.size(); ++p) {
        const Bitboard y = f.happened(p);
        for (Bitboard b = f.units(p); b;) {
            const int s = pop_lsb(b);
            by.push_back({f.odds(p, s), y >> s & 1});
            base.push_back({f.m.base[f.group(p, s)], y >> s & 1});
        }
    }
    auto area = [](std::vector<std::pair<double, bool>>& v) {
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        double ranks = 0, yes = 0;
        for (std::size_t i = 0; i < v.size();) {
            std::size_t j = i;
            double here = 0;
            while (j < v.size() && v[j].first == v[i].first) here += v[j++].second;
            ranks += here * (double(i) + double(j - 1)) / 2;
            yes += here;
            i = j;
        }
        const double no = double(v.size()) - yes;
        return yes && no ? (ranks - yes * (yes - 1) / 2) / (yes * no) : 0.5;
    };
    auc = area(by);
    plain = area(base);
    double yes = 0, top = 0;
    const std::size_t tenth = by.size() / 10;
    for (std::size_t i = 0; i < by.size(); ++i) { yes += by[i].second; if (i + tenth >= by.size()) top += by[i].second; }
    happenedRate = by.empty() ? 0 : yes / double(by.size());
    topRate = tenth ? top / double(tenth) : 0;
    lift = happenedRate ? topRate / happenedRate : 0;
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::vector<std::string> files;
    std::string outFile = "data/cause_model.tsv";
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2), most = 40;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--most" && i + 1 < argc) most = std::atoi(argv[++i]);
        else files.push_back(a);
    }
    if (files.size() != 2) { std::printf("cause_model TRAIN TEST [--threads N] [--out FILE] [--most N]\n"); return 1; }
    const Data train = load(files[0], threads), test = load(files[1], threads);
    std::vector<std::size_t> fit, check;
    for (std::size_t p = 0; p < train.rows.size(); ++p) (p % 5 == 4 ? check : fit).push_back(p);

    std::vector<Fitter> models;
    for (int e = 0; e < EFFECT_NB; ++e) for (int k = 0; k < KIND_NB; ++k) models.emplace_back(train, e, k);
    std::vector<std::string> summary(models.size()), details(models.size());
    in_parallel(threads, models.size(), [&](std::size_t i) {
        Fitter& f = models[i];
        f.fit(fit, check, most);
        const Model& m = f.m;
        if (m.happened < 150) return;
        double auc, plain, lift, rate, top;
        judge(test, f, auc, plain, lift, rate, top);
        const std::vector<Cause>& causes = all_causes();
        char text[400];
        std::string needs;
        for (int n : m.needs) needs += (needs.empty() ? "" : ", ") + causes[n].key;
        std::snprintf(text, sizeof text, "%-40s %-20s %8.0f %6.1f%% %5d  %5.1f%% %5.1f%%  %5.1f%%  %s\n", effect_name(m.effect).c_str(), KIND_NAME[m.kind], m.count, 100 * rate, int(m.causes.size()),
                      100 * plain, 100 * auc, 100 * top, needs.c_str());
        summary[i] = text;
        for (const Picked& c : m.causes) {
            std::snprintf(text, sizeof text, "%s\t%s\t%s\t%s\t%.3f\t%.1f\n", effect_name(m.effect).c_str(), KIND_NAME[m.kind], causes[c.a].key.c_str(), c.b < 0 ? "" : causes[c.b].key.c_str(), c.weight, c.gain);
            details[i] += text;
        }
    });
    std::printf("%zu positions to learn from, %zu to test on\n\n", train.rows.size(), test.rows.size());
    std::printf("%-40s %-20s %8s %7s %5s  %6s %6s  %6s  %s\n", "idea", "about", "cases", "happens", "causes", "plain", "auc", "top10%", "only possible with");
    for (const std::string& s : summary) std::printf("%s", s.c_str());
    std::ofstream out(outFile, std::ios::binary);
    out << "effect\tabout\tcause\tand\tweight\tgain\n";
    for (const std::string& s : details) out << s;
    return 0;
}
