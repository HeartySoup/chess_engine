// Which patterns on the board (src/causes.h) go with which ideas (src/plan.h)?
// Reads positions that the engine played out ("plan_lines --only-ref") and
// compares every cause with everything the side did there.
//
//   cause_study FILE [--threads N] [--out FILE]
//   cause_study FILE --explain REASONS [--show IDEA COUNT]
//                 how many ideas have one of the proven reasons (from
//                 tools/cause_report.py), and what a card would say
//
// A pattern that is often there when an idea is there proves nothing: knights
// are moved often, with or without a hole to go to. So a cause is compared
// with its like. "A knight that can reach a hole" is held against the knights
// that can't, on the same rank and kind of file and with as many pieces left
// on the board; an open file against files that aren't. For each cause and
// each idea:
//
//   units, positions   how often the cause was there
//   rate               how often the idea was carried out with that piece, or
//                      on that square or file, when the cause was there
//   expected           ... and what it would be for its like without the cause
//   z                  how far beyond chance that is, in standard deviations.
//                      Things in one position aren't independent, so positions
//                      are what's counted.
//   coverage           how many of the idea's cases have this cause
//
// With hundreds of causes and more than a hundred ideas and events, some pairs look good by luck.
// tools/cause_links.py sorts that out, with a second set of positions.

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "causes.h"
#include "movegen.h"
#include "notation.h"
#include "plan.h"
#include "squares.h"

#include "cause_data.h"

namespace {

// Counts per group: how many there are, and how many have each effect.
struct Counts {
    std::vector<double> n, with;
    explicit Counts(int groups) : n(groups), with(std::size_t(groups) * EFFECT_NB) {}
    void add(int g, const Effects& effects) {
        ++n[g];
        for (int e = 0; e < EFFECT_NB; ++e) with[std::size_t(g) * EFFECT_NB + e] += effects[e];
    }
};

// The things a cause says something about in one position, each with its group
// and the effects it has.
template <class F>
void each_unit(const Row& row, Unit unit, Bitboard where, F use) {
    if (unit == Unit::BOARD) {
        if (where) use(int(row.boardGroup), row.any);
    } else if (unit == Unit::FILE) {
        for (unsigned f = files_in(where); f; f &= f - 1) {
            const int file = std::countr_zero(f);
            Effects effects;
            for (int e = 0; e < EFFECT_NB; ++e) effects[e] = row.files[e] >> file & 1;
            use(int(row.fileGroup[file]), effects);
        }
    } else {
        while (where) {
            const Square s = pop_lsb(where);
            Effects effects;
            for (int e = 0; e < EFFECT_NB; ++e) effects[e] = row.where[e] >> s & 1;
            use(int(row.square[s]), effects);
        }
    }
}
int groups_of(Unit u) { return u == Unit::BOARD ? BOARD_GROUPS : u == Unit::FILE ? FILE_GROUPS : SQUARE_GROUPS; }
// If too few of a group are without the cause, a coarser one is used. How many
// pieces are left always stays the same: an endgame is no measure for an
// opening. Without anything to compare with, a thing isn't counted.
constexpr int LEVELS = 2, ENOUGH = 60;
int coarser(Unit u, int g, int level) { return level == 0 ? g : u == Unit::BOARD ? g / 6 : u == Unit::FILE ? g / 16 : g / 32; }
Counts coarse(Unit u, const Counts& fine, int level) {
    Counts c(int(fine.n.size()));
    for (std::size_t g = 0; g < fine.n.size(); ++g) {
        const std::size_t to = coarser(u, int(g), level);
        c.n[to] += fine.n[g];
        for (int e = 0; e < EFFECT_NB; ++e) c.with[to * EFFECT_NB + e] += fine.with[g * EFFECT_NB + e];
    }
    return c;
}

// The reasons that held up, and how often one of them is there when an idea
// is. Conditions ("your pawn is passed") are left out: they're no news.
void explain(const std::string& file, const std::string& reasons, const std::string& show, int count, int threads) {
    static const char* const KINDS[] = {"your piece", "your pawn", "their piece or pawn", "empty square", "position"};
    struct Reason { int cause, second, effect, kind; double share; };
    std::vector<Reason> all;
    std::ifstream in(reasons);
    std::string text;
    auto cause_at = [](const std::string& key) {
        for (std::size_t c = 0; c < all_causes().size(); ++c) if (all_causes()[c].key == key) return int(c);
        return -1;
    };
    while (std::getline(in, text)) {
        std::vector<std::string> part(1);
        for (char ch : text) { if (ch == '\t') part.emplace_back(); else part.back() += ch; }
        if (part[0] != "reason") continue;
        Reason r{cause_at(part[3]), cause_at(part[4]), -1, 0, 1 - std::atof(part[7].c_str()) / std::atof(part[6].c_str())};
        for (int e = 0; e < EFFECT_NB; ++e) if (effect_name(e) == part[1]) r.effect = e;
        for (int k = 0; k < 5; ++k) if (part[2] == KINDS[k]) r.kind = k;
        all.push_back(r);
    }
    std::sort(all.begin(), all.end(), [](const Reason& a, const Reason& b) { return a.share > b.share; });
    const std::vector<Position> positions = read(file);
    const Data d = load(file, threads);
    int ideas[EFFECT_NB] = {}, explained[EFFECT_NB] = {};
    double number[EFFECT_NB] = {};
    for (std::size_t p = 0; p < positions.size(); ++p) {
        const Row& row = d.rows[p];
        for (int e = 0; e < EFFECT_NB; ++e) {
            if (!row.any[e]) continue;
            ++ideas[e];
            std::vector<int> found;
            std::string said;
            for (const Reason& r : all) {
                if (r.effect != e || std::find(found.begin(), found.end(), r.cause) != found.end()) continue;
                Bitboard where = d.causes[r.cause][p];
                if (r.second >= 0) where = r.kind == 4 ? (where && d.causes[r.second][p] ? where : 0) : where & d.causes[r.second][p];
                if (r.kind != 4) {
                    Bitboard kind = 0;
                    for (int s = 0; s < 64; ++s) {
                        const int what = row.square[s] / 128;
                        if ((what == 12 ? 3 : what >= 6 ? 2 : what == 0 ? 1 : 0) == r.kind) kind |= Bitboard{1} << s;
                    }
                    where &= row.where[e] & kind;
                }
                if (!where) continue;
                found.push_back(r.cause);
                if (found.size() <= 3) {
                    said += "\n      because: " + all_causes()[r.cause].text;
                    if (r.kind != 4) said += " (" + square_to_string(Square(std::countr_zero(where) ^ (positions[p].start.side_to_move() == BLACK ? 56 : 0))) + ")";
                }
            }
            explained[e] += !found.empty();
            number[e] += double(found.size());
            if (effect_name(e) == show && count > 0) {
                --count;
                std::string what;
                if (e < IDEA_NB)
                    for (const Idea& i : find_ideas(positions[p].start, to_quiet_end(positions[p].start, positions[p].line))) if (int(i.kind) == e) { what = i.text; break; }
                std::printf("%s\n   %s\n   %s: %s%s\n\n", positions[p].start.fen().c_str(), line_to_san(positions[p].start, positions[p].line).c_str(), show.c_str(), what.c_str(), said.empty() ? "\n      (no proven reason)" : said.c_str());
            }
        }
    }
    if (!show.empty()) return;
    int sum[2] = {}, with[2] = {};
    for (int e = 0; e < EFFECT_NB; ++e) {
        if (!ideas[e]) continue;
        if (e < EVENTS) { sum[e >= THEIR_IDEAS] += ideas[e]; with[e >= THEIR_IDEAS] += explained[e]; }
        std::printf("%-40s %6d  with a reason %3.0f%%, %.1f on average\n", effect_name(e).c_str(), ideas[e], 100.0 * explained[e] / ideas[e], number[e] / ideas[e]);
    }
    std::printf("\nplan ideas with a proven reason: %.0f%% of %d; the other side's: %.0f%% of %d\n", 100.0 * with[0] / sum[0], sum[0], 100.0 * with[1] / sum[1], sum[1]);
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file = "data/cause_dev.txt", outFile = "data/causes.tsv", reasons, show;
    int count = 0;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--explain" && i + 1 < argc) reasons = argv[++i];
        else if (a == "--show" && i + 2 < argc) { show = argv[++i]; count = std::atoi(argv[++i]); }
        else if (a == "--list") {
            for (const Cause& c : all_causes()) std::printf("%-34s %s\n", c.key.c_str(), c.text.c_str());
            std::printf("%zu causes\n", all_causes().size());
            return 0;
        } else file = a;
    }
    if (!reasons.empty()) { explain(file, reasons, show, count, threads); return 0; }
    const std::vector<Cause>& causes = all_causes();
    const Data d = load(file, threads);

    // Everything there is, to take the ones with the cause away from.
    Counts squares(SQUARE_GROUPS), files(FILE_GROUPS), boards(BOARD_GROUPS);
    double positionsWith[EFFECT_NB] = {};
    for (const Row& r : d.rows) {
        each_unit(r, Unit::SQUARE, ~Bitboard{0}, [&](int g, const Effects& e) { squares.add(g, e); });
        each_unit(r, Unit::FILE, ~Bitboard{0}, [&](int g, const Effects& e) { files.add(g, e); });
        each_unit(r, Unit::BOARD, ~Bitboard{0}, [&](int g, const Effects& e) { boards.add(g, e); });
        for (int e = 0; e < EFFECT_NB; ++e) positionsWith[e] += r.any[e];
    }

    std::vector<std::string> results(causes.size());
    in_parallel(threads, causes.size(), [&](std::size_t c) {
        const Unit unit = causes[c].unit;
        const Counts& all = unit == Unit::BOARD ? boards : unit == Unit::FILE ? files : squares;
        const int groups = groups_of(unit);
        Counts with(groups);
        double units = 0, inPositions = 0;
        for (std::size_t p = 0; p < d.rows.size(); ++p) {
            if (!d.causes[c][p]) continue;
            ++inPositions;
            each_unit(d.rows[p], unit, d.causes[c][p], [&](int g, const Effects& e) { with.add(g, e); ++units; });
        }
        if (inPositions < 100) return;
        // How often each effect happens to its like without the cause.
        Counts without = all;
        for (std::size_t i = 0; i < without.n.size(); ++i) without.n[i] -= with.n[i];
        for (std::size_t i = 0; i < without.with.size(); ++i) without.with[i] -= with.with[i];
        const Counts level[LEVELS] = {without, coarse(unit, without, 1)};
        std::vector<double> rate(std::size_t(groups) * EFFECT_NB, -1);
        for (int g = 0; g < groups; ++g)
            for (int l = 0; l < LEVELS; ++l) {
                const std::size_t at = coarser(unit, g, l);
                if (level[l].n[at] < ENOUGH) continue;
                for (int e = 0; e < EFFECT_NB; ++e) rate[std::size_t(g) * EFFECT_NB + e] = level[l].with[at * EFFECT_NB + e] / level[l].n[at];
                break;
            }
        double seen[EFFECT_NB] = {}, expected[EFFECT_NB] = {}, spread[EFFECT_NB] = {}, luck[EFFECT_NB] = {}, covered[EFFECT_NB] = {}, counted = 0;
        for (std::size_t p = 0; p < d.rows.size(); ++p) {
            if (!d.causes[c][p]) continue;
            double off[EFFECT_NB] = {};
            Effects here;
            each_unit(d.rows[p], unit, d.causes[c][p], [&](int g, const Effects& effects) {
                const double* r = &rate[std::size_t(g) * EFFECT_NB];
                if (r[0] < 0) return;
                ++counted;
                here |= effects;
                for (int e = 0; e < EFFECT_NB; ++e) {
                    const double x = double(effects[e]);
                    seen[e] += x;
                    expected[e] += r[e];
                    luck[e] += r[e] * (1 - r[e]);
                    off[e] += x - r[e];
                }
            });
            for (int e = 0; e < EFFECT_NB; ++e) { spread[e] += off[e] * off[e]; covered[e] += here[e]; }
        }
        if (counted < 100) return;
        std::string& out = results[c];
        // Never less spread than plain luck gives: where something never
        // happens, there's nothing to measure it by.
        for (int e = 0; e < EFFECT_NB; ++e) spread[e] = std::max(spread[e], luck[e]);
        for (int e = 0; e < EFFECT_NB; ++e) {
            char text[300];
            std::snprintf(text, sizeof text, "%s\t%s\t%d\t%.0f\t%.0f\t%.5f\t%.5f\t%.2f\t%.4f\n", causes[c].key.c_str(), effect_name(e).c_str(), int(unit), counted, inPositions,
                          seen[e] / counted, expected[e] / counted, spread[e] > 0 ? (seen[e] - expected[e]) / std::sqrt(spread[e]) : 0.0, positionsWith[e] ? covered[e] / positionsWith[e] : 0.0);
            out += text;
        }
    });
    std::ofstream out(outFile, std::ios::binary);
    out << "cause\teffect\tunit\tunits\tpositions\trate\texpected\tz\tcoverage\n";
    int rare = 0;
    for (const std::string& r : results) { out << r; rare += r.empty(); }
    std::printf("%zu positions, %zu causes (%d too rare to say), %d effects\n", d.rows.size(), causes.size(), rare, int(EFFECT_NB));
    return 0;
}
