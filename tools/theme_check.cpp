// Is the theme of a positional plan (src/theme.h) the right one? Reads the
// positions that plan_lines wrote, picks the theme from the engine's lines as
// the app does, and holds it against much stronger play from the same position
// (the "ref" line, with ten times the thinking time).
//
//   theme_check FILE [--show EVERY] [--kind NAME] [--suite] [--features]
//
// For each kind of theme:
//   offered   how many targets of this kind the boards had
//   told      how often one was picked, and sure enough to be told
//   right     ... and how often the stronger play served it, above chance
//   others    how often the stronger play served a target of that kind that wasn't picked
// --features: one line per target, to fit the numbers in theme.cpp with.
// --suite: which themes were picked in the Strategic Test Suite, per theme of the suite.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "plan_cases.h"
#include "theme.h"
#include "words.h"

namespace {

// Does the stronger play go for it, more than chance would?
bool goes_for(const Theme& t, const Case& c) {
    const Service s = service(t, c.start, c.reference);
    return s.goes_for && s.early > s.chance * 1.3;
}

std::vector<std::vector<Move>> lines_of(const Case& c) {
    std::vector<std::vector<Move>> lines = {c.played[0].moves};
    lines.insert(lines.end(), c.again.begin(), c.again.end());
    for (std::size_t i = 1; i < c.played.size(); ++i)
        if (win_chances(c.played[0].score) - win_chances(c.played[i].score) < 0.2) lines.push_back(c.played[i].moves);
    return lines;
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file, kind;
    int every = 0;
    bool suite = false, features = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--show" && i + 1 < argc) every = std::atoi(argv[++i]);
        else if (a == "--kind" && i + 1 < argc) kind = argv[++i];
        else if (a == "--suite") suite = true;
        else if (a == "--features") features = true;
        else file = a;
    }
    const std::vector<Case> cases = read_cases(file);
    std::vector<std::vector<Theme>> found(cases.size());
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 12; ++t)
        pool.emplace_back([&] { for (std::size_t i; (i = next++) < cases.size();) found[i] = find_themes(cases[i].start, cases[i].start.side_to_move(), lines_of(cases[i])); });
    for (std::thread& t : pool) t.join();

    int offered[Theme::COUNT] = {}, told[Theme::COUNT] = {}, right[Theme::COUNT] = {}, rest[Theme::COUNT] = {}, restRight[Theme::COUNT] = {};
    int positions = 0, clear = 0, sure = 0, shown = 0;
    std::map<std::string, std::map<std::string, int>> bySuite;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        // One move stands out: that's a puzzle, which has a solution instead of a theme.
        if (c.expected.empty() || c.expected[0].score.mateIn || is_only_move(c.expected[0].score, c.expected.size() > 1 ? std::optional(c.expected[1].score) : std::nullopt)) continue;
        ++positions;
        for (std::size_t k = 0; k < found[i].size(); ++k) {
            const Theme& t = found[i][k];
            const bool picked = k == 0 && is_clear(t);
            ++offered[t.kind];
            const bool good = goes_for(t, c);
            if (features) std::printf("%s\t%d\t%d\t%.3f\t%.3f\t%d\t%zu\n", c.id.c_str(), int(good), int(t.kind), t.lift, t.often, int(t.now), t.roles.size());
            if (picked) { ++told[t.kind]; right[t.kind] += good; ++clear; sure += good; }
            else { ++rest[t.kind]; restRight[t.kind] += good; }
            if (picked && every && (kind.empty() || kind == theme_name(t.kind)) && shown++ % every == 0) {
                std::printf("\n%s  %s\n  %s\n  [%s %s, lift %.1f, in %.0f%%] %s. %s\n", c.id.c_str(), c.start.fen().c_str(), line_to_san(c.start, c.played[0].moves).c_str(),
                            theme_name(t.kind), good ? "right" : "WRONG", t.lift, 100 * t.often, t.title.c_str(), t.because.c_str());
                for (const Theme::Role& r : t.roles) std::printf("     %-10s %s (%.0f%%, move %.1f)\n", r.name.c_str(), r.text.c_str(), 100 * r.lines, r.when);
                for (std::size_t o = 1; o < found[i].size() && o < 4; ++o) std::printf("   then: %s (%.1f, %.0f%%)\n", found[i][o].title.c_str(), found[i][o].lift, 100 * found[i][o].often);
            }
        }
        if (suite) ++bySuite[c.id.substr(0, c.id.find('.'))][!found[i].empty() && is_clear(found[i][0]) ? theme_name(found[i][0].kind) : "-"];
    }
    if (features) return 0;
    std::printf("\n%zu positions, %d positional; a theme told in %d (%.0f%%), right in %d (%.0f%%)\n\n", cases.size(), positions, clear, 100.0 * clear / std::max(1, positions), sure, 100.0 * sure / std::max(1, clear));
    std::printf("%-22s %8s %6s %6s %8s\n", "theme", "offered", "told", "right", "others");
    for (int k = 0; k < Theme::COUNT; ++k)
        std::printf("%-22s %8d %6d %5.0f%% %7.0f%%\n", theme_name(Theme::Kind(k)), offered[k], told[k], told[k] ? 100.0 * right[k] / told[k] : 0, rest[k] ? 100.0 * restRight[k] / rest[k] : 0);
    for (const auto& [name, kinds] : bySuite) {
        std::printf("\n%-28s", name.c_str());
        for (const auto& [k, n] : kinds) std::printf(" %s %d,", k.c_str(), n);
    }
    std::printf("\n");
}
