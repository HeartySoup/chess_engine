// Prepares the measurement of the game plan (src/plan.h, tools/plan_check.cpp):
// takes positions from real games, lets the engine look at each the way the
// app does, and then lets it play the position out with ten times the
// thinking time. What the plan says can then be held against what the
// stronger play really did. Searching takes long and comparing doesn't, so
// the lines are written to a file, and plan_check reads that.
//
//   plan_lines --more FILE [--threads N] [--out FILE]
//   plan_lines [--set dev|test] [--limit N] [--skip N] [--threads N] [--out FILE] [--suite FILE]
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

namespace {

constexpr std::uint64_t LOOK = 1000000, PLAY = 100000, REFERENCE = 1000000;
constexpr std::uint64_t AGAIN[] = {50000, 200000};
constexpr int PLIES = 12;

SearchReport look(const Board& b, std::uint64_t nodes, int lines, TranspositionTable& tt) {
    SearchLimits limits;
    limits.nodes = nodes;
    SearchOptions options;
    options.multiPv = lines;
    std::atomic<bool> stop{false};
    SearchReport last{};
    search(b, limits, options, tt, stop, [&](const SearchReport& r) { last = r; });
    return last;
}

bool over(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size() == 0 || b.halfmove_clock() >= 100 || b.repetitions() >= 1 || b.is_insufficient_material();
}

std::string score_text(int v) { return is_mate_score(v) ? "#" + std::to_string(mate_in_moves(v)) : std::to_string(v); }

std::string moves_text(const std::vector<Move>& moves) {
    std::string s;
    for (Move m : moves) s += " " + m.to_uci();
    return s;
}

// Plays on from after `moves`, looking anew at every position.
std::vector<Move> play_out(const Board& start, std::vector<Move> moves, std::uint64_t nodes, TranspositionTable& tt) {
    Board b = start;
    for (Move m : moves) b.make_move(m);
    while (int(moves.size()) < PLIES && !over(b)) {
        const SearchReport r = look(b, nodes, 1, tt);
        if (r.pv.empty()) break;
        moves.push_back(r.pv[0]);
        b.make_move(r.pv[0]);
    }
    return moves;
}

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

// A position with all its lines, as in the file: adds the "again" lines.
std::string add_lines(const std::string& block, TranspositionTable& tt) {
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
    for (std::uint64_t nodes : AGAIN) {
        tt.clear();
        out += "L again 0" + moves_text(play_out(start, {m}, nodes, tt)) + "\n";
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
    long long limit = 2000, skip = 0;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        if (a == "--set") set = argv[i + 1];
        else if (a == "--limit") limit = std::atoll(argv[i + 1]);
        else if (a == "--skip") skip = std::atoll(argv[i + 1]);
        else if (a == "--threads") threads = std::atoi(argv[i + 1]);
        else if (a == "--suite") file = suite = argv[i + 1];
        else if (a == "--more") file = more = argv[i + 1];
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
                const std::string found = !more.empty() ? add_lines(blocks[k], tt) : work(puzzles[k], best.empty() ? "" : best[k], tt);
                const std::lock_guard<std::mutex> lock(writing);
                out << found << std::flush;
                if (k % 200 == 0) { std::printf("%zu of %zu\n", k, all); std::fflush(stdout); }
            }
        });
    for (std::thread& t : pool) t.join();
    return 0;
}
