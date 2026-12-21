// Measures the explanations of the review (src/explain.h) on Lichess
// puzzles, the way the review makes them: our engine finds the line after
// the puzzle's setup move (as it would after a mistake in a game), the line
// ends where the winner stops having one clearly best move (WinningLine),
// and the tactic detector names what's in it. Then the names are compared
// with Lichess's themes for the puzzle.
//
// tactics_check measures the detector on the puzzles' own solutions; this
// measures everything around it as well: is the engine's line the winning
// one, is it cut in the right place.
//
//   explain_check [file] [--set dev|test|all] [--limit N] [--threads N]
//                 [--skip N] [--nodes N] [--show THEME fp|fn|tp|cut [COUNT]] [--prefix-only] [--story]
//
// --nodes: how long the engine looks at each puzzle (default 200000
// positions, about what a review's closer look gets).
// --show cut: puzzles where the engine found the solution, but the line was
// cut somewhere else.
// --story: count only what the review would name (tell() in explain.h:
// some patterns, like a quiet move, aren't named there, and nothing is
// named in a line that doesn't win something).
// --prefix-only: count the themes only for puzzles where the engine's line
// starts with the whole solution. Elsewhere the engine found another line,
// and Lichess's themes are about a line that isn't ours.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "explain.h"
#include "puzzles.h"
#include "search.h"
#include "tactics.h"
#include "tt.h"

namespace {

struct Counts {
    long long tp = 0, fp = 0, fn = 0;
};

struct Example {
    long long index;
    std::string text;
};

struct Results {
    long long puzzles = 0, skipped = 0, untagged = 0;
    long long sameFirst = 0, sameLine = 0;   // the engine's first move is the solution's; its cut line is the solution
    long long solutionPrefix = 0;            // the engine's line starts with the whole solution
    long long cutShort = 0, cutLong = 0;     // ... and was cut shorter / longer than the solution
    long long gated = 0;                     // the attacker's first move stood out: there is a line
    long long told = 0;                      // ... and it wins something, so the review would tell its story
    Counts counts[MOTIF_NB];
    std::vector<Example> examples;
};

struct Settings {
    std::string file = "data/lichess_db_puzzle.csv";
    std::string set = "dev";
    long long limit = 20000;
    int threads = 0;
    std::uint64_t nodes = 200000;
    int showMotif = -1;  // -2: cut
    std::string showKind;
    int showCount = 10;
    long long skip = 0;  // puzzles of the set to pass over first (to look at another sample)
    bool prefixOnly = false;  // count themes only where the engine's line starts with the whole solution
    bool story = false;       // count only what the review would name (see tell)
};

std::string describe(const Puzzle& p, const Board& start, const std::vector<Move>& solution,
                     const std::vector<Move>& pv, const std::vector<Move>& cut, const std::vector<Tactic>& found,
                     const LineStory& story) {
    std::string mine;
    for (const Tactic& t : found) {
        mine += std::string(motif_lichess_name(t.motif)) + "@" + std::to_string(t.ply);
        if (t.piece != NO_SQUARE) mine += ":" + square_to_string(t.piece);
        mine += " ";
    }
    std::string s = "https://lichess.org/training/" + p.id + "\n";
    s += "  FEN      " + p.fen + "\n";
    s += "  solution " + line_to_san(start, solution) + "\n";
    s += "  engine   " + line_to_san(start, pv) + "\n";
    s += "  cut      " + line_to_san(start, cut) + "\n";
    s += "  lichess  " + p.themes + "\n";
    s += "  ours     " + mine + "\n";
    if (!story.empty()) {
        s += "  story    " + story.sentence(start.side_to_move() == WHITE ? "Black" : "White") + "\n";
    }
    return s;
}

void check_puzzle(const Puzzle& p, long long index, const Settings& st, TranspositionTable& tt, Results& r) {
    Board start;
    std::vector<Move> solution;
    if (!read_puzzle_line(p, start, solution)) { ++r.skipped; return; }
    bool tagged = false;
    const std::set<std::string> theirs = puzzle_themes(p, tagged);
    if (!tagged) { ++r.untagged; return; }

    // The winning line after the setup move, built as the review builds it:
    // the engine looks at each position where the attacker is to move, for
    // its two best moves.
    WinningLine w(start, {solution[0]});
    std::vector<Move> pv = {solution[0]};  // the engine's first line, whole
    SearchLimits limits;
    limits.nodes = st.nodes;
    SearchOptions options;
    options.multiPv = 2;
    std::atomic<bool> stop{false};
    while (!w.done()) {
        SearchReport last{};
        tt.clear();
        search(w.position(), limits, options, tt, stop, [&](const SearchReport& rep) { last = rep; });
        if (last.pv.empty()) break;
        auto score = [](int v) { return is_mate_score(v) ? LineScore{0, mate_in_moves(v)} : LineScore{v, 0}; };
        std::optional<LineScore> second;
        if (!last.others.empty()) second = score(last.others[0].score);
        if (pv.size() == 1) pv.insert(pv.end(), last.pv.begin(), last.pv.end());
        w.answer(last.pv, score(last.score), second);
    }
    const std::vector<Move> cut = w.line();
    const std::vector<Tactic> found = find_tactics(start, cut, 1);
    const LineStory story = tell(start, cut, 1);
    if (pv.size() < 2) { ++r.skipped; return; }

    ++r.puzzles;
    if (pv[1] == solution[1]) ++r.sameFirst;
    if (cut == solution) ++r.sameLine;
    const bool prefix = pv.size() >= solution.size() && std::equal(solution.begin(), solution.end(), pv.begin());
    if (prefix) {
        ++r.solutionPrefix;
        if (cut.size() < solution.size()) ++r.cutShort;
        if (cut.size() > solution.size()) ++r.cutLong;
        if (st.showMotif == -2 && cut.size() != solution.size() && int(r.examples.size()) < st.showCount)
            r.examples.push_back({index, describe(p, start, solution, pv, cut, found, story)});
    }
    if (cut.size() > 1) ++r.gated;
    if (!story.empty()) ++r.told;

    if (st.prefixOnly && !prefix) return;
    bool ours[MOTIF_NB] = {};
    if (!st.story) {
        for (const Tactic& t : found) ours[int(t.motif)] = true;
    } else if (!story.empty()) {
        for (const Tactic& t : story.named) ours[int(t.motif)] = true;
        if (story.mateIn) ours[int(Motif::MATE)] = ours[int(story.mateMotif)] = true;
    }
    for (int m = 0; m < MOTIF_NB; ++m) {
        const bool lichess = theirs.count(motif_lichess_name(Motif(m))) > 0;
        Counts& c = r.counts[m];
        const char* kind = nullptr;
        if (ours[m] && lichess) { ++c.tp; kind = "tp"; }
        else if (ours[m]) { ++c.fp; kind = "fp"; }
        else if (lichess) { ++c.fn; kind = "fn"; }
        if (kind && m == st.showMotif && st.showKind == kind && int(r.examples.size()) < st.showCount)
            r.examples.push_back({index, describe(p, start, solution, pv, cut, found, story)});
    }
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    Settings st;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--set" && i + 1 < argc) st.set = argv[++i];
        else if (a == "--limit" && i + 1 < argc) st.limit = std::atoll(argv[++i]);
        else if (a == "--threads" && i + 1 < argc) st.threads = std::atoi(argv[++i]);
        else if (a == "--nodes" && i + 1 < argc) st.nodes = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--prefix-only") st.prefixOnly = true;
        else if (a == "--story") st.story = true;
        else if (a == "--skip" && i + 1 < argc) st.skip = std::atoll(argv[++i]);
        else if (a == "--show" && i + 2 < argc) {
            const std::string name = argv[++i];
            st.showKind = argv[++i];
            if (name == "cut") st.showMotif = -2;
            for (int m = 0; m < MOTIF_NB; ++m)
                if (name == motif_lichess_name(Motif(m))) st.showMotif = m;
            if (st.showMotif == -1) { std::printf("unknown theme %s\n", name.c_str()); return 1; }
            if (i + 1 < argc && std::isdigit(static_cast<unsigned char>(argv[i + 1][0]))) st.showCount = std::atoi(argv[++i]);
        }
        else st.file = a;
    }
    if (st.threads <= 0) st.threads = std::max(1, int(std::thread::hardware_concurrency()));

    std::ifstream in(st.file);
    if (!in) { std::printf("can't open %s\n", st.file.c_str()); return 1; }
    std::vector<std::pair<long long, Puzzle>> puzzles;
    std::string text;
    long long skipped = 0;
    while ((st.limit < 0 || (long long)puzzles.size() < st.limit) && std::getline(in, text)) {
        Puzzle p;
        if (!parse_puzzle(text, p)) continue;
        const bool test = in_test_set(p.id);
        if ((st.set == "dev" && test) || (st.set == "test" && !test)) continue;
        if (skipped++ < st.skip) continue;
        puzzles.push_back({(long long)puzzles.size(), std::move(p)});
    }

    std::vector<Results> results(st.threads);
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < st.threads; ++t)
        pool.emplace_back([&, t] {
            TranspositionTable tt(16);
            for (std::size_t k; (k = next++) < puzzles.size();)
                check_puzzle(puzzles[k].second, puzzles[k].first, st, tt, results[t]);
        });
    for (auto& th : pool) th.join();

    Results total;
    for (const Results& r : results) {
        total.puzzles += r.puzzles; total.skipped += r.skipped; total.untagged += r.untagged;
        total.sameFirst += r.sameFirst; total.sameLine += r.sameLine; total.solutionPrefix += r.solutionPrefix;
        total.cutShort += r.cutShort; total.cutLong += r.cutLong; total.gated += r.gated; total.told += r.told;
        for (int m = 0; m < MOTIF_NB; ++m) {
            total.counts[m].tp += r.counts[m].tp;
            total.counts[m].fp += r.counts[m].fp;
            total.counts[m].fn += r.counts[m].fn;
        }
        total.examples.insert(total.examples.end(), r.examples.begin(), r.examples.end());
    }
    std::sort(total.examples.begin(), total.examples.end(), [](const Example& a, const Example& b) { return a.index < b.index; });
    for (int k = 0; k < std::min<int>(st.showCount, int(total.examples.size())); ++k)
        std::printf("%s\n", total.examples[k].text.c_str());

    const double n = double(std::max<long long>(1, total.puzzles));
    std::printf("%lld puzzles (%s set, %llu nodes each), %lld without themes, %lld unreadable\n", total.puzzles,
                st.set.c_str(), (unsigned long long)st.nodes, total.untagged, total.skipped);
    std::printf("engine's first move is the solution's: %.1f%%\n", 100 * total.sameFirst / n);
    std::printf("engine's line starts with the solution: %.1f%%; of those, cut too short %.1f%%, too long %.1f%%\n",
                100 * total.solutionPrefix / n, 100.0 * total.cutShort / std::max<long long>(1, total.solutionPrefix),
                100.0 * total.cutLong / std::max<long long>(1, total.solutionPrefix));
    std::printf("cut line is the solution exactly: %.1f%%\n", 100 * total.sameLine / n);
    std::printf("a winning line was found: %.1f%%; it wins something (a story to tell): %.1f%%\n\n",
                100 * total.gated / n, 100 * total.told / n);
    std::printf("%-18s %9s %9s %9s %7s %7s %7s\n", "theme", "lichess", "ours", "both", "prec", "recall", "F1");
    for (int m = 0; m < MOTIF_NB; ++m) {
        const Counts& c = total.counts[m];
        const double prec = c.tp + c.fp ? double(c.tp) / double(c.tp + c.fp) : 0;
        const double rec = c.tp + c.fn ? double(c.tp) / double(c.tp + c.fn) : 0;
        const double f1 = prec + rec > 0 ? 2 * prec * rec / (prec + rec) : 0;
        std::printf("%-18s %9lld %9lld %9lld %6.1f%% %6.1f%% %6.1f%%\n", motif_lichess_name(Motif(m)),
                    c.tp + c.fn, c.tp + c.fp, c.tp, 100 * prec, 100 * rec, 100 * f1);
    }
    return 0;
}
