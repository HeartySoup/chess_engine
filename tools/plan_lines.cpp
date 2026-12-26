// Prepares the measurement of the game plan (src/plan.h, tools/plan_check.cpp):
// takes positions from real games, lets the engine look at each the way the
// app does, and then lets it play the position out with ten times the
// thinking time. What the plan says can then be held against what the
// stronger play really did. Searching takes long and comparing doesn't, so
// the lines are written to a file, and plan_check reads that.
//
//   plan_lines --more FILE [--threads N] [--out FILE]
//   plan_lines --extra FILE [--threads N] [--out FILE]
//   plan_lines [--set dev|test] [--limit N] [--skip N] [--threads N] [--out FILE] [--suite FILE] [--only-ref NODES]
//
// The positions are the starts of the Lichess puzzles, before the setup move:
// from real games by human players, and the game isn't decided yet.
//
// With --suite they come from the Strategic Test Suite instead (by Dann Corbit
// and Swaminathan; STS1-STS15_LAN_v6.epd in github.com/fsmosca/STS-Rating):
// positions with one best move, sorted by the idea behind it. There is no
// reference play then, as the suite says what the idea is.
//
// For each position:
//   P <id> <fen>
//   L pv <score> <moves>    the engine's three best lines (LOOK positions visited)
//   L play <score> <moves>  each of the three first moves played out, with
//                           PLAY positions visited per move
//   L ref <score> <moves>   the position played out from the start with
//                           REFERENCE positions visited per move
//   L best 0 <moves>        (suite) the suite's best move, played out like "play"
// --more adds two more lines to each position of a file it wrote before:
//   L again 0 <moves>       the best first move played out with AGAIN[0] and
//                           AGAIN[1] positions visited per move
// --extra keeps only the positions of such a file without a clear target
// (src/theme.h), and adds five more:
//   L extra 0 <moves>       the best first move played out with EXTRA positions
// --only-ref writes nothing but the "ref" line, played with NODES positions
// visited per move: for tools/cause_study.cpp, which needs very many positions
// more than it needs the best play in each.
// In a suite, <id> is the theme and the number: "Undermine.001", with _ for spaces.
// Scores are for the side to move, in centipawns; "#3" is a mate.

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "movegen.h"
#include "puzzles.h"
#include "search.h"
#include "tt.h"

#include "plan_cases.h"
#include "play_out.h"
#include "theme.h"

namespace {

constexpr std::uint64_t LOOK = 1000000, PLAY = 100000, REFERENCE = 1000000;
constexpr std::uint64_t AGAIN[] = {50000, 200000};
constexpr std::uint64_t EXTRA[] = {120000, 150000, 250000, 300000, 400000};

// `best`: the suite's best move, in SAN; empty for a puzzle.
std::string work(const Puzzle& p, const std::string& best, TranspositionTable& tt) {
    Board start;
    if (!start.set_fen(p.fen) || over(start)) return "";
    std::string out = "P " + p.id + " " + p.fen + "\n";
    tt.clear();
    const SearchReport first = look(start, LOOK, 3, tt);
    if (first.pv.empty()) return "";
    std::vector<SearchLine> lines = {{first.score, first.pv}};
    lines.insert(lines.end(), first.others.begin(), first.others.end());
    for (const SearchLine& l : lines) out += "L pv " + score_text(l.score) + moves_text(l.pv) + "\n";
    for (const SearchLine& l : lines)
        out += "L play " + score_text(l.score) + moves_text(play_out(start, {l.pv[0]}, PLAY, tt)) + "\n";
    if (!best.empty()) {
        std::string error;
        const Move m = parse_san(start, best, error);
        if (m.is_null()) { std::printf("%s: %s\n", p.id.c_str(), error.c_str()); return ""; }
        return out + "L best 0" + moves_text(play_out(start, {m}, PLAY, tt)) + "\n";
    }
    tt.clear();  // the reference must not know what the plan's looks found
    out += "L ref 0" + moves_text(play_out(start, {}, REFERENCE, tt)) + "\n";
    return out;
}

// Only the play-out, for --only-ref.
std::string work_ref(const Puzzle& p, std::uint64_t nodes, TranspositionTable& tt) {
    Board start;
    if (!start.set_fen(p.fen) || over(start)) return "";
    tt.clear();
    return "P " + p.id + " " + p.fen + "\nL ref 0" + moves_text(play_out(start, {}, nodes, tt)) + "\n";
}

// A position with all its lines, as in the file: adds the "again" lines, or the "extra" ones.
std::string add_lines(const std::string& block, bool extra, TranspositionTable& tt) {
    std::istringstream in(block);
    std::string text, id, uci;
    Board start;
    while (std::getline(in, text)) {
        if (text.rfind("P ", 0) == 0) start.set_fen(text.substr(text.find(' ', 2) + 1));
        if (text.rfind("L play ", 0) != 0) continue;
        std::istringstream words(text);
        words >> id >> id >> id >> uci;
        break;
    }
    const Move m = parse_uci(start, uci);
    if (m.is_null()) return "";
    std::string out = block;
    const std::vector<std::uint64_t> each = extra ? std::vector<std::uint64_t>(std::begin(EXTRA), std::end(EXTRA)) : std::vector<std::uint64_t>(std::begin(AGAIN), std::end(AGAIN));
    for (std::uint64_t nodes : each) {
        tt.clear();
        out += (extra ? "L extra 0" : "L again 0") + moves_text(play_out(start, {m}, nodes, tt)) + "\n";
    }
    return out;
}

// A line of the suite: the position (without move counters), then
// "bm f5; id "STS(v1.0) Undermine.001"; ...".
bool parse_suite(const std::string& line, Puzzle& p, std::string& best) {
    const std::size_t bm = line.find(" bm "), id = line.find("id \"STS(");
    if (bm == std::string::npos || id == std::string::npos) return false;
    p.fen = line.substr(0, bm) + " 0 1";
    best = line.substr(bm + 4, line.find(';', bm) - bm - 4);
    const std::size_t name = line.find(") ", id) + 2;
    p.id = line.substr(name, line.find('"', name) - name);
    for (char& c : p.id) if (c == ' ') c = '_';
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string set = "dev", file = "data/lichess_db_puzzle.csv", outFile = "data/plan_lines.txt", suite, more;
    long long limit = 2000, skip = 0, onlyRef = 0;
    bool extra = false;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        if (a == "--set") set = argv[i + 1];
        else if (a == "--limit") limit = std::atoll(argv[i + 1]);
        else if (a == "--skip") skip = std::atoll(argv[i + 1]);
        else if (a == "--threads") threads = std::atoi(argv[i + 1]);
        else if (a == "--suite") file = suite = argv[i + 1];
        else if (a == "--more") file = more = argv[i + 1];
        else if (a == "--extra") { file = more = argv[i + 1]; extra = true; }
        else if (a == "--only-ref") onlyRef = std::atoll(argv[i + 1]);
        else if (a == "--out") outFile = argv[i + 1];
        else { std::printf("unknown option %s\n", a.c_str()); return 1; }
    }
    std::ifstream in(file);
    if (!in) { std::printf("can't open %s\n", file.c_str()); return 1; }
    std::vector<Puzzle> puzzles;
    std::vector<std::string> best;  // of each, with a suite
    std::vector<std::string> blocks;  // with --more
    std::string text;
    while (!more.empty() && std::getline(in, text)) {
        if (text.rfind("P ", 0) == 0) blocks.push_back("");
        blocks.back() += text + "\n";
    }
    if (extra) {
        std::vector<std::string> kept;
        std::size_t k = 0;
        for (const Case& c : read_cases(more)) {
            while (blocks[k].rfind("P " + c.id + " ", 0) != 0) ++k;
            const std::vector<Theme> themes = find_themes(c.start, c.start.side_to_move(), lines_of(c));
            if (themes.empty() || !is_clear(themes[0])) kept.push_back(blocks[k]);
            ++k;
        }
        blocks = std::move(kept);
    }
    const std::size_t count = blocks.size();
    while (more.empty() && (long long)puzzles.size() < limit && std::getline(in, text)) {
        Puzzle p;
        if (!suite.empty()) {
            std::string move;
            if (!parse_suite(text, p, move)) continue;
            puzzles.push_back(std::move(p));
            best.push_back(move);
            continue;
        }
        if (!parse_puzzle(text, p) || in_test_set(p.id) != (set == "test")) continue;
        if (skip-- > 0) continue;
        puzzles.push_back(std::move(p));
    }
    const std::size_t all = more.empty() ? puzzles.size() : count;
    std::ofstream out(outFile, std::ios::binary);
    std::mutex writing;
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t k; (k = next++) < all;) {
                const std::string found = onlyRef ? work_ref(puzzles[k], std::uint64_t(onlyRef), tt) : !more.empty() ? add_lines(blocks[k], extra, tt) : work(puzzles[k], best.empty() ? "" : best[k], tt);
                const std::lock_guard<std::mutex> lock(writing);
                out << found << std::flush;
                if (k % (onlyRef ? 2000 : 200) == 0) { std::printf("%zu of %zu\n", k, all); std::fflush(stdout); }
            }
        });
    for (std::thread& t : pool) t.join();
    return 0;
}
