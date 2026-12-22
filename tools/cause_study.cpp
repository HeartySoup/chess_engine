// Which patterns on the board (src/causes.h) go with which ideas (src/plan.h)?
// Reads positions that the engine played out ("plan_lines --only-ref") and
// compares every cause with everything the side did there.
//
//   cause_study FILE [--threads N] [--out FILE]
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

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file = "data/cause_dev.txt", outFile = "data/causes.tsv";
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--list") {
            for (const Cause& c : all_causes()) std::printf("%-34s %s\n", c.key.c_str(), c.text.c_str());
            std::printf("%zu causes\n", all_causes().size());
            return 0;
        } else file = a;
    }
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
