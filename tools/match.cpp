// match: plays two UCI engines against each other and estimates which is
// stronger. It's how to tell whether a change to the engine really helps:
// play the new version against the old one.
//
//   match <engine A> <engine B> [options]
//     --games <n>          how many games (default 400). Each opening is played
//                          twice, once with each engine as White, so neither
//                          gets the better side of an opening more often.
//     --time <ms>          thinking time per move (default 100)
//     --nodes <n>          search this many positions per move instead. The
//                          result then doesn't depend on how busy the computer
//                          is, but a change that only makes the engine faster
//                          or slower doesn't show.
//     --first <n>          start at this opening (default 1), to play on with
//                          openings an earlier match didn't use
//     --sprt <low> <high>  stop as soon as it's clear (95% sure) which is
//                          nearer the truth: A is <low> Elo stronger, or <high>
//     --low                let other programs on the computer go first
//     --threads <n>        games played at the same time (default: half the cores)
//     --book <file>        the openings, one per line in UCI moves (default:
//                          openings.txt next to this program; make_book writes it)
//     --setA <Name=value>  a UCI option for engine A (can repeat), e.g.
//     --setB <Name=value>      --setB NullMovePruning=false
//
// The same program can be both A and B, with different options:
//   match engine.exe engine.exe --setB LateMoveReductions=false
//
// Results are from engine A's view: wins, draws, losses, and the strength
// difference in Elo points with a margin of error. (On the Elo scale, +100
// means A scores about 64%; +200 about 76%.)
//
// Windows only: it starts each engine as a separate program and talks to it
// through pipes, the way a chess GUI does.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <format>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "board.h"
#include "engine_process.h"

#include <timeapi.h>
#pragma comment(lib, "winmm")

#include "movegen.h"
#include "notation.h"

namespace {

using Clock = std::chrono::steady_clock;

// ---------------------------------------------------------------------------
// Openings, so that the games differ. Normally they come from the book file
// (see make_book.cpp); these well-known lines are only used when there is no
// book. 40 is too few for long matches: the same games get played again.
// ---------------------------------------------------------------------------
const char* FALLBACK_OPENINGS[] = {
    "e2e4 e7e5 g1f3 b8c6 f1b5 a7a6",          // Ruy Lopez
    "e2e4 e7e5 g1f3 b8c6 f1c4 f8c5",          // Italian
    "e2e4 e7e5 g1f3 b8c6 d2d4 e5d4 f3d4 g8f6", // Scotch
    "e2e4 e7e5 g1f3 g8f6 f3e5 d7d6",          // Petrov
    "e2e4 e7e5 b1c3 g8f6 g2g3 d7d5",          // Vienna
    "e2e4 e7e5 f2f4 e5f4 g1f3 g7g5",          // King's Gambit
    "e2e4 e7e5 g1f3 b8c6 b1c3 g8f6",          // Four Knights
    "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6", // Sicilian
    "e2e4 c7c5 g1f3 b8c6 d2d4 c5d4 f3d4 e7e5", // Sicilian, Kalashnikov
    "e2e4 c7c5 g1f3 e7e6 d2d4 c5d4 f3d4 a7a6", // Sicilian, Kan
    "e2e4 c7c5 b1c3 b8c6 g2g3 g7g6",          // Closed Sicilian
    "e2e4 c7c5 c2c3 g8f6 e4e5 f6d5",          // Alapin
    "e2e4 e7e6 d2d4 d7d5 b1c3 f8b4",          // French, Winawer
    "e2e4 e7e6 d2d4 d7d5 e4e5 c7c5",          // French, Advance
    "e2e4 c7c6 d2d4 d7d5 e4e5 c8f5",          // Caro-Kann, Advance
    "e2e4 c7c6 d2d4 d7d5 b1c3 d5e4 c3e4 c8f5", // Caro-Kann, Classical
    "e2e4 d7d5 e4d5 d8d5 b1c3 d5a5",          // Scandinavian
    "e2e4 g8f6 e4e5 f6d5 d2d4 d7d6",          // Alekhine
    "e2e4 d7d6 d2d4 g8f6 b1c3 g7g6",          // Pirc
    "e2e4 b7b6 d2d4 c8b7 f1d3 e7e6",          // Owen
    "d2d4 d7d5 c2c4 e7e6 b1c3 g8f6",          // Queen's Gambit Declined
    "d2d4 d7d5 c2c4 d5c4 g1f3 g8f6",          // Queen's Gambit Accepted
    "d2d4 d7d5 c2c4 c7c6 g1f3 g8f6",          // Slav
    "d2d4 g8f6 c2c4 e7e6 b1c3 f8b4",          // Nimzo-Indian
    "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6", // King's Indian
    "d2d4 g8f6 c2c4 g7g6 b1c3 d7d5",          // Grunfeld
    "d2d4 g8f6 c2c4 e7e6 g1f3 b7b6",          // Queen's Indian
    "d2d4 g8f6 c2c4 c7c5 d4d5 e7e6",          // Benoni
    "d2d4 f7f5 g2g3 g8f6 f1g2 g7g6",          // Dutch
    "d2d4 d7d5 c1f4 g8f6 e2e3 c7c5",          // London
    "d2d4 g8f6 g1f3 e7e6 c1g5 h7h6",          // Torre
    "d2d4 d7d5 g1f3 g8f6 e2e3 e7e6 f1d3 c7c5", // Colle
    "d2d4 e7e6 c2c4 f8b4 c1d2 a7a5",          // Bogo-Indian style
    "c2c4 e7e5 b1c3 g8f6 g1f3 b8c6",          // English
    "c2c4 c7c5 g1f3 g8f6 b1c3 b8c6",          // Symmetrical English
    "c2c4 g8f6 b1c3 e7e6 e2e4 d7d5",          // English, Mikenas
    "g1f3 d7d5 g2g3 g8f6 f1g2 e7e6",          // Reti
    "g1f3 g8f6 c2c4 g7g6 b2b3 f8g7",          // Reti, double fianchetto
    "b2b3 e7e5 c1b2 b8c6 e2e3 g8f6",          // Larsen
    "f2f4 d7d5 g1f3 g8f6 e2e3 g7g6",          // Bird
};

// Reads a book: one opening per line, UCI moves from the starting position.
// Empty lines and lines starting with # are skipped, and so is any opening
// with a move that isn't legal.
bool load_book(const std::string& path, std::vector<std::string>& openings) {
    std::ifstream in(path);
    if (!in)
        return false;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;
        Board board;
        std::istringstream moves(line);
        bool legal = true;
        for (std::string text; legal && moves >> text;) {
            const Move m = parse_uci(board, text);
            legal = !m.is_null();
            if (legal)
                board.make_move(m);
        }
        if (legal)
            openings.push_back(line);
        else
            std::cout << "skipping a book line with an illegal move: " << line << '\n';
    }
    return !openings.empty();
}

// The folder this program is in, so it can find its book wherever it's run from.
std::string program_folder() {
    char path[MAX_PATH];
    const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string s(path, length);
    const std::size_t slash = s.find_last_of("\\/");
    return slash == std::string::npos ? "" : s.substr(0, slash + 1);
}

// ---------------------------------------------------------------------------
// Playing one game
// ---------------------------------------------------------------------------
struct GameResult {
    int whiteScore;      // +1 White won, 0 draw, -1 Black won
    std::string reason;
    int moves;           // full moves played
};

GameResult play_game(EngineProcess* engines[2], const std::string& opening, int moveTimeMs, int nodes) {
    Board board;
    std::string moves;
    std::istringstream openingMoves(opening);
    for (std::string text; openingMoves >> text;) {
        const Move m = parse_uci(board, text);
        if (m.is_null())
            return { 0, "bad opening move " + text, 0 };
        board.make_move(m);
        moves += ' ' + text;
    }
    for (int c = 0; c < 2; ++c) {
        engines[c]->send("ucinewgame");
        engines[c]->send("isready");
        engines[c]->wait_for("readyok", 60000);
    }

    // Adjudication, to save time: stop when both engines agree the game is
    // decided (a big advantage for the same side, several times in a row),
    // or is a dead draw (scores near 0 for a long time, late in the game).
    int winStreak = 0, winningSide = 0, drawStreak = 0;
    while (true) {
        const int fullMoves = board.fullmove_number();
        const int sign = board.side_to_move() == WHITE ? 1 : -1;  // to turn "side to move" results into White's view

        MoveList legal;
        generate_legal_moves(board, legal);
        if (legal.size() == 0)
            return board.in_check() ? GameResult{ -sign, "checkmate", fullMoves } : GameResult{ 0, "stalemate", fullMoves };
        if (board.repetitions() >= 2) return { 0, "threefold repetition", fullMoves };
        if (board.halfmove_clock() >= 100) return { 0, "50-move rule", fullMoves };
        if (board.is_insufficient_material()) return { 0, "insufficient material", fullMoves };
        if (fullMoves > 200) return { 0, "game too long", fullMoves };

        EngineProcess& engine = *engines[board.side_to_move()];
        engine.send("position startpos moves" + moves);
        engine.send(nodes > 0 ? std::format("go nodes {}", nodes) : std::format("go movetime {}", moveTimeMs));

        std::string line, best;
        int score = 0;  // the engine's last reported score, from its own view
        while (engine.read_line(line, nodes > 0 ? 60000 : moveTimeMs * 10 + 5000)) {
            std::istringstream words(line);
            std::string word;
            words >> word;
            if (word == "bestmove") {
                words >> best;
                break;
            }
            if (word == "info") {
                while (words >> word) {
                    if (word == "cp") words >> score;
                    else if (word == "mate") { int n = 0; words >> n; score = n > 0 ? 30000 : -30000; }
                }
            }
        }
        if (best.empty())
{
            const std::string code = engine.how_it_ended();
            return { -sign, code.empty() ? "no answer in time" : "crashed, code " + code, fullMoves };
        }
        const Move m = parse_uci(board, best);
        if (m.is_null())
            return { -sign, "illegal move " + best, fullMoves };

        const int whiteView = score * sign;
        if (std::abs(whiteView) >= 1000) {
            const int side = whiteView > 0 ? 1 : -1;
            winStreak = (side == winningSide) ? winStreak + 1 : 1;
            winningSide = side;
            if (winStreak >= 6)
                return { side, "adjudicated win: both engines agree", fullMoves };
        } else {
            winStreak = 0;
        }
        drawStreak = (fullMoves >= 40 && std::abs(score) <= 10) ? drawStreak + 1 : 0;
        if (drawStreak >= 12)
            return { 0, "adjudicated draw: scores near 0", fullMoves };

        board.make_move(m);
        moves += ' ' + best;
    }
}

// ---------------------------------------------------------------------------
// Elo: the rating difference that would make A score what it scored.
// ---------------------------------------------------------------------------
double elo_from_score(double score) {
    score = std::clamp(score, 0.001, 0.999);
    return -400.0 * std::log10(1.0 / score - 1.0);
}

}  // namespace

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cout << "usage: match <engine A> <engine B> [--games n] [--time ms] [--threads n] [--book file]"
                     " [--setA Name=value] [--setB Name=value]\n";
        return 1;
    }
    init_attack_tables();
    timeBeginPeriod(1);  // or else Sleep(1), while waiting for an engine, takes up to 15 ms

    const std::string paths[2] = { argv[1], argv[2] };
    std::vector<std::string> options[2];
    int moveTimeMs = 100, games = 400, nodes = 0, first = 1;
    bool sprt = false;
    double eloLow = 0, eloHigh = 5;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) / 2);
    std::string bookPath = program_folder() + "openings.txt";
    for (int i = 3; i < argc; i += 2) {
        const std::string flag = argv[i];
        if (flag == "--low") { SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS); --i; continue; }  // the engines inherit it
        if (i + 1 >= argc) { std::cout << flag << " needs a value\n"; return 1; }
        const std::string value = argv[i + 1];
        if (flag == "--time") moveTimeMs = std::stoi(value);
        else if (flag == "--games") games = std::stoi(value);
        else if (flag == "--nodes") nodes = std::stoi(value);
        else if (flag == "--first") first = std::stoi(value);
        else if (flag == "--sprt" && i + 2 < argc) { sprt = true; eloLow = std::stod(value); eloHigh = std::stod(argv[++i + 1]); }
        else if (flag == "--threads") threads = std::stoi(value);
        else if (flag == "--book") bookPath = value;
        else if (flag == "--setA") options[0].push_back(value);
        else if (flag == "--setB") options[1].push_back(value);
        else { std::cout << "unknown option " << flag << '\n'; return 1; }
    }

    std::vector<std::string> openings;
    if (!load_book(bookPath, openings)) {
        std::cout << "No opening book at " << bookPath << ": using the 40 built-in openings.\n";
        openings.assign(std::begin(FALLBACK_OPENINGS), std::end(FALLBACK_OPENINGS));
    }

    // Every game to play: an opening, and which engine has White. Games come
    // in pairs, the same opening with colors swapped: jobs 0 and 1, 2 and 3, ...
    struct Job { int opening; bool aIsWhite; };
    std::vector<Job> jobs;
    const int pairs = std::max(1, games / 2);
    for (int p = 0; p < pairs; ++p) {
        jobs.push_back({ (p + first - 1) % int(openings.size()), true });
        jobs.push_back({ (p + first - 1) % int(openings.size()), false });
    }
    threads = std::clamp(threads, 1, int(jobs.size()));
    if (pairs > int(openings.size()))
        std::cout << std::format("Only {} openings for {} pairs of games: some are played more than once, "
                                 "so the margin of error below is too small.\n", openings.size(), pairs);

    for (int e = 0; e < 2; ++e) {
        std::cout << (e == 0 ? "A: " : "B: ") << paths[e];
        for (const std::string& option : options[e])
            std::cout << "  " << option;
        std::cout << '\n';
    }
    std::cout << std::format("{} games, {} per move, {} at a time, openings from {} ({} in it, from number {})\n\n", jobs.size(),
                             nodes > 0 ? std::format("{} positions", nodes) : std::format("{} ms", moveTimeMs), threads, bookPath,
                             openings.size(), first) << std::flush;

    std::atomic<int> nextJob{0};
    std::mutex resultsMutex;
    int wins = 0, draws = 0, losses = 0, finished = 0;
    std::atomic<bool> failed{false};
    constexpr int NOT_PLAYED = 99;
    std::vector<int> aScores(jobs.size(), NOT_PLAYED);  // each game's result for A: +1, 0, -1

    // The sequential test: how much better do the results so far fit "A is
    // eloHigh stronger" than "A is eloLow stronger"? The logarithm of that
    // ratio drifts up or down as games come in. Past +2.94 or -2.94 (ln 19) it's
    // 95% sure, and the match can stop. Counted in pairs, like the margin below.
    double pairN = 0, pairSum = 0, pairSquares = 0, evidence = 0;
    std::atomic<bool> decided{false};
    auto share_at = [](double elo) { return 1.0 / (1.0 + std::pow(10.0, -elo / 400.0)); };
    auto count_pair = [&](int j) {
        const int a = aScores[j & ~1], b = aScores[j | 1];
        if (a == NOT_PLAYED || b == NOT_PLAYED) return;
        const double x = (a + b + 2) / 4.0;
        pairN += 1; pairSum += x; pairSquares += x * x;
        const double mean = pairSum / pairN, variance = pairSquares / pairN - mean * mean;
        if (pairN < 30 || variance <= 0) return;
        const double low = share_at(eloLow), high = share_at(eloHigh);
        evidence = pairN * (high - low) * (2 * mean - low - high) / (2 * variance);
        if (sprt && std::abs(evidence) >= 2.94) decided = true;
    };

    std::atomic<int> crashes{0};  // games that ended because an engine did
    // Each thread runs its own pair of engines and plays games until none are left.
    auto worker = [&] {
        EngineProcess a, b;
        if (!start_engine(a, paths[0], options[0]) || !start_engine(b, paths[1], options[1])) {
            std::lock_guard<std::mutex> lock(resultsMutex);
            if (!failed)
                std::cout << "could not start the engines (check the paths)\n";
            failed = true;
            return;
        }
        for (int j; !decided && !failed && (j = nextJob++) < int(jobs.size());) {
            const Job job = jobs[j];
            EngineProcess* byColor[2] = { job.aIsWhite ? &a : &b, job.aIsWhite ? &b : &a };
            const GameResult g = play_game(byColor, openings[job.opening], moveTimeMs, nodes);
            const int aScore = job.aIsWhite ? g.whiteScore : -g.whiteScore;
            // A dead engine would lose all its other games too: start it again.
            if (g.reason.starts_with("crashed") || g.reason.starts_with("no answer")) {
                ++crashes;
                a.quit(); b.quit();
                if (!start_engine(a, paths[0], options[0]) || !start_engine(b, paths[1], options[1])) failed = true;
            }

            std::lock_guard<std::mutex> lock(resultsMutex);
            aScores[j] = aScore;
            count_pair(j);
            ++finished;
            if (aScore > 0) ++wins; else if (aScore < 0) ++losses; else ++draws;
            std::cout << std::format("[{:>4}/{}] opening {:>4}, A as {}: {:<6} {:<40} total: A +{} ={} -{}\n",
                                     finished, jobs.size(), job.opening + 1, job.aIsWhite ? "White" : "Black",
                                     aScore > 0 ? "A wins" : aScore < 0 ? "B wins" : "draw",
                                     std::format("({}, move {})", g.reason, g.moves), wins, draws, losses) << std::flush;
        }
    };
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back(worker);
    for (std::thread& t : pool)
        t.join();
    if (crashes > 0)
        std::cout << std::format("\nWARNING: an engine crashed or didn't answer in {} games. Fix that first: the result below isn't reliable.\n", crashes.load());
    if (failed || finished == 0)
        return 1;

    // The score, and how sure we can be of it.
    //
    // The two games of a pair aren't independent: they start from the same
    // opening, so if it suits one style, it suits it with either color. So
    // the samples are the pairs, not the games: A gets 0, 1/2, 1, 1 1/2 or 2
    // points from each. The spread of those says how far the average might
    // be from the truth: 95% of the time within 1.96 "standard errors".
    // (Counting games as independent would make the margin look smaller than
    // it really is.)
    int pairCount[5] = {};  // pairs where A got 0, 1, 2, 3, 4 half-points
    double sum = 0, sumOfSquares = 0;
    int n = 0;
    for (int p = 0; p < pairs; ++p) {
        if (aScores[2 * p] == NOT_PLAYED || aScores[2 * p + 1] == NOT_PLAYED)
            continue;
        const int halfPoints = (aScores[2 * p] + 1) + (aScores[2 * p + 1] + 1);
        ++pairCount[halfPoints];
        const double x = halfPoints / 4.0;  // A's share of the pair's points
        sum += x;
        sumOfSquares += x * x;
        ++n;
    }
    if (n == 0)
        return 1;
    const double score = sum / n;
    const double variance = std::max(0.0, sumOfSquares / n - score * score);
    const double margin = 1.96 * std::sqrt(variance / n);
    const double elo = elo_from_score(score);
    const double low = elo_from_score(score - margin), high = elo_from_score(score + margin);
    std::cout << std::format("\nA scored {:.1f}% (+{} ={} -{})\n", 100.0 * score, wins, draws, losses)
              << std::format("Pairs (same opening, colors swapped), by A's points: 0: {}, 1/2: {}, 1: {}, 1 1/2: {}, 2: {}\n",
                             pairCount[0], pairCount[1], pairCount[2], pairCount[3], pairCount[4])
              << std::format("Elo difference: {:+.0f}, 95% sure it's between {:+.0f} and {:+.0f}\n", elo, low, high);
    if (sprt)
        std::cout << std::format("Test of {:+g} against {:+g} Elo: {} (evidence {:+.2f}, needed 2.94 either way)\n", eloLow, eloHigh,
                                 evidence >= 2.94 ? "STRONGER" : evidence <= -2.94 ? "NOT STRONGER" : "not decided", evidence);
    return 0;
}
