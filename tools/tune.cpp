// tune: fits the evaluation's numbers to the results of real games
// ("Texel tuning", after the engine Texel, whose author Peter Osterlund
// described it in 2014).
//
//   tune [data] [output] [epochs] [--hold h]
//        default: positions.txt (from datagen), eval_values.h, at most 3000
//        epochs, hold 3e-9 (see DEFAULT_HOLD)
//
// The idea. Take many positions from games, each with how its game ended
// (1 = White won, 0.5 = draw, 0 = Black won). A good evaluation should
// predict that: the higher it scores a position for White, the more often
// White should have gone on to win. A sigmoid turns a score into an expected
// result:
//
//   expected(score) = 1 / (1 + 10^(-K * score / 400))
//
//   score    0 -> 0.5 (even), +200 -> about 0.76, -200 -> about 0.24 (with K = 1)
//
// The error is the average of (result - expected)^2 over all positions. The
// tuner moves every number in the evaluation, a little at a time, in the
// direction that makes the error smaller ("gradient descent"), until it stops
// getting smaller. Each step looks at every position once: an "epoch".
// A pull back towards the starting numbers (the "hold", see DEFAULT_HOLD)
// keeps numbers that few positions say anything about where they were.
//
// This is fast because the evaluation is a sum: each position's score is
// (how many times each number was used) x (the number), blended by game
// phase. trace_evaluation() (evaluate.cpp) records those counts once per
// position, and from then on the tuner can work out the score for any choice
// of numbers with a few multiplications, without the engine.
//
// It also checks itself: before tuning, every position's score worked out
// from its counts must match the engine's own evaluation.
//
// A tenth of the games is set aside and never tuned on ("validation").
// If the error on those stops falling while the error on the rest still
// falls, the numbers have started to fit the quirks of these particular
// games rather than chess ("overfitting"). The tuner keeps the numbers that
// did best on the set-aside positions.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "evaluate.h"

namespace {

constexpr double LEARNING_RATE = 1.0;  // about how far (in centipawns) a number can move per epoch, at most
constexpr int REPORT_EVERY = 100;      // epochs
constexpr int PATIENCE = 500;          // stop after this many epochs without a better validation error

// --hold: how strongly each number is pulled back towards its starting value
// (the error being minimized is the usual one plus hold x the sum of
// (number - start)^2). A number then only moves far if many positions agree
// it should. Without it (--hold 0), numbers used in only a few positions
// (a white king on f7 in the middlegame) get fitted to those few games and
// swing by 300, and pairs of numbers the data can't tell apart (the queen's
// middlegame and endgame values) drift far in opposite directions; on games
// the tuner never saw, that predicted results hardly better than this.
// On 1.75 million positions 3e-9 played better than 1e-9 (+47 Elo against +33,
// each give or take 8), even though 1e-9 had the smaller error. So let matches
// decide, not the error. With more positions, a weaker hold may do better.
constexpr double DEFAULT_HOLD = 3e-9;

// The options the engine plays with: the tuner fits the evaluation the
// engine actually uses. (Numbers of terms that are off don't change.)
constexpr EvalOptions OPTIONS{};

// One number used `count` times (White's uses minus Black's).
struct Use {
    std::uint16_t index;
    std::int16_t count;
};

struct Position {
    std::uint32_t first;  // its uses are uses[first .. first + size)
    std::uint16_t size;
    std::uint8_t phase;
    std::uint8_t scaleDivisor;
    float result;
};

struct Data {
    std::vector<Use> uses;
    std::vector<Position> positions;
};

// The numbers as one flat list of doubles: weights[2i] is number i's
// middlegame half, weights[2i + 1] its endgame half.
using Weights = std::vector<double>;

Weights weights_from(const EvalParams& params) {
    Weights w;
    for_each_param(params, [&](const std::string&, const Score& s) {
        w.push_back(s.mg);
        w.push_back(s.eg);
    });
    return w;
}

EvalParams params_from(const Weights& w) {
    EvalParams params = EVAL_VALUES;
    std::size_t i = 0;
    for_each_param(params, [&](const std::string&, Score& s) {
        s = { int(std::lround(w[i])), int(std::lround(w[i + 1])) };
        i += 2;
    });
    return params;
}

// A position's score (White's view) for the numbers w.
double score_of(const Position& p, const Use* uses, const double* w) {
    double mg = 0, eg = 0;
    for (const Use* u = uses + p.first; u != uses + p.first + p.size; ++u) {
        mg += w[2 * u->index] * u->count;
        eg += w[2 * u->index + 1] * u->count;
    }
    return (mg * p.phase + eg * (PHASE_MAX - p.phase)) / PHASE_MAX / p.scaleDivisor;
}

double expected(double K, double score) { return 1.0 / (1.0 + std::pow(10.0, -K * score / 400.0)); }

// Splits [0, n) into one piece per thread and runs work(begin, end, thread) on each.
void in_parallel(std::size_t n, int threads, const std::function<void(std::size_t, std::size_t, int)>& work) {
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back(work, n * t / threads, n * (t + 1) / threads, t);
    for (std::thread& t : pool)
        t.join();
}

// The average of (result - expected)^2 over positions[begin, end).
double error(const Data& d, std::size_t begin, std::size_t end, const Weights& w, double K, int threads) {
    std::vector<double> sums(threads);
    in_parallel(end - begin, threads, [&](std::size_t from, std::size_t to, int t) {
        for (std::size_t i = begin + from; i < begin + to; ++i) {
            const Position& p = d.positions[i];
            const double e = p.result - expected(K, score_of(p, d.uses.data(), w.data()));
            sums[t] += e * e;
        }
    });
    double total = 0;
    for (double s : sums) total += s;
    return total / double(end - begin);
}

// The gradient: for each number, how fast the error grows as it grows.
//   error = average of (R - E)^2,   E = expected(K * score)
//   d error / d score = -2 (R - E) * E (1 - E) * K ln(10) / 400
//   d score / d number = its count x phase / 24 (middlegame half), or
//                        its count x (24 - phase) / 24 (endgame half),
//                        divided by the endgame scaling
Weights gradient(const Data& d, std::size_t count, const Weights& w, double K, int threads) {
    std::vector<Weights> parts(threads, Weights(w.size()));
    in_parallel(count, threads, [&](std::size_t from, std::size_t to, int t) {
        Weights& g = parts[t];
        for (std::size_t i = from; i < to; ++i) {
            const Position& p = d.positions[i];
            const double e = expected(K, score_of(p, d.uses.data(), w.data()));
            const double slope = -2.0 * (p.result - e) * e * (1.0 - e) * K * std::log(10.0) / 400.0 / p.scaleDivisor;
            const double mgPart = slope * p.phase / PHASE_MAX, egPart = slope * (PHASE_MAX - p.phase) / PHASE_MAX;
            for (const Use* u = d.uses.data() + p.first; u != d.uses.data() + p.first + p.size; ++u) {
                g[2 * u->index] += mgPart * u->count;
                g[2 * u->index + 1] += egPart * u->count;
            }
        }
    });
    Weights total(w.size());
    for (const Weights& g : parts)
        for (std::size_t i = 0; i < total.size(); ++i)
            total[i] += g[i] / double(count);
    return total;
}

// Reads "FEN [result]" lines and traces each position.
bool load(const std::string& path, Data& d) {
    std::ifstream in(path);
    if (!in) {
        std::cout << "could not read " << path << '\n';
        return false;
    }
    const Weights start = weights_from(EVAL_VALUES);
    long lines = 0, skipped = 0, mismatches = 0;
    for (std::string line; std::getline(in, line);) {
        const std::size_t open = line.rfind('[');
        if (open == std::string::npos)
            continue;
        ++lines;
        Board board;
        if (!board.set_fen(line.substr(0, open))) {
            ++skipped;
            continue;
        }
        const EvalTrace trace = trace_evaluation(board, OPTIONS);
        if (!trace.exact) {  // a dead draw: no numbers to tune in it
            ++skipped;
            continue;
        }
        Position p;
        p.first = std::uint32_t(d.uses.size());
        p.size = std::uint16_t(trace.uses.size());
        p.phase = std::uint8_t(trace.phase);
        p.scaleDivisor = std::uint8_t(trace.scaleDivisor);
        p.result = std::stof(line.substr(open + 1));
        for (const std::pair<int, int>& use : trace.uses)
            d.uses.push_back({ std::uint16_t(use.first), std::int16_t(use.second) });

        // The self-check: the counts must give the engine's own score (to
        // within rounding: the engine works in whole centipawns).
        const double rebuilt = score_of(p, d.uses.data(), start.data());
        const int engine = evaluate_details(board, OPTIONS).final;
        if (std::abs(rebuilt - engine) > 2.0 && ++mismatches <= 5)
            std::cout << std::format("  mismatch: counts give {:.1f}, the engine {}: {}\n", rebuilt, engine, line);
        d.positions.push_back(p);
    }
    std::cout << std::format("{} positions read, {} used ({} skipped: dead draws or unreadable)\n", lines,
                             d.positions.size(), skipped);
    if (mismatches) {
        std::cout << mismatches << " positions don't match the engine's evaluation: the tracing is wrong, stopping\n";
        return false;
    }
    return !d.positions.empty();
}

// Writes eval_values.h: the same layout as the file in src/, numbers replaced.
bool write_values(const std::string& path, const EvalParams& p, const std::string& howTuned) {
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;
    auto score = [](Score s) { return std::format("{{{}, {}}}", s.mg, s.eg); };
    auto list = [&](const Score* s, int n) {
        std::string text = "{ ";
        for (int i = 0; i < n; ++i)
            text += score(s[i]) + (i + 1 < n ? ", " : " ");
        return text + "}";
    };
    constexpr const char* PIECES[PIECE_TYPE_NB] = { "pawn", "knight", "bishop", "rook", "queen", "king" };
    out << "#pragma once\n\n"
           "// The evaluation's numbers (eval_params.h says what each one is).\n"
           "//\n"
        << howTuned
        << "//\n"
           "// The tuner (tools/tune.cpp) writes this file. Edit it by hand only to try\n"
           "// something out: the next tuning run replaces it.\n\n"
           "#include \"eval_params.h\"\n\n"
           "inline constexpr EvalParams EVAL_VALUES = {\n"
        << "    .pieceValue = " << list(p.pieceValue, PIECE_TYPE_NB) << ",\n"
        << "    .psq = {\n";
    for (int pt = 0; pt < PIECE_TYPE_NB; ++pt) {
        out << "        {   // " << PIECES[pt] << " (rank 8 first, as seen from White's side)\n";
        for (int rank = 0; rank < 8; ++rank) {
            out << "           ";
            for (int file = 0; file < 8; ++file)
                out << std::format(" {{{:4},{:4}}},", p.psq[pt][rank * 8 + file].mg, p.psq[pt][rank * 8 + file].eg);
            out << '\n';
        }
        out << "        },\n";
    }
    out << "    },\n"
        << "    .bishopPair = " << score(p.bishopPair) << ",\n"
        << "    .passedPawn = " << list(p.passedPawn, 8) << ",\n"
        << "    .doubledPawn = " << score(p.doubledPawn) << ",\n"
        << "    .isolatedPawn = " << score(p.isolatedPawn) << ",\n"
        << "    .mobility = " << list(p.mobility, PIECE_TYPE_NB) << ",\n"
        << "    .rookOpenFile = " << score(p.rookOpenFile) << ",\n"
        << "    .rookHalfOpenFile = " << score(p.rookHalfOpenFile) << ",\n"
        << "    .shieldNear = " << score(p.shieldNear) << ",\n"
        << "    .shieldFar = " << score(p.shieldFar) << ",\n"
        << "    .kingDanger = " << list(p.kingDanger, KING_DANGER_STEPS) << ",\n"
        << "};\n";
    return bool(out);
}

}  // namespace

int main(int argc, char* argv[]) {
    init_attack_tables();
    std::vector<std::string> plain;  // the arguments that aren't --options
    double hold = DEFAULT_HOLD;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--hold" && i + 1 < argc) hold = std::atof(argv[++i]);
        else plain.push_back(arg);
    }
    const std::string dataPath = plain.size() > 0 ? plain[0] : "positions.txt";
    const std::string outPath = plain.size() > 1 ? plain[1] : "eval_values.h";
    const int maxEpochs = plain.size() > 2 ? std::max(0, std::atoi(plain[2].c_str())) : 3000;
    const int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);

    Data d;
    if (!load(dataPath, d))
        return 1;

    // Set the last tenth of the file aside. Not a random tenth of the
    // positions: positions from one game look alike and share its result, so
    // with some of a game tuned on and the rest set aside, the set-aside
    // error would look better than it really is. datagen writes each game's
    // positions together, so cutting the file in two keeps games whole.
    const std::size_t all = d.positions.size(), train = all - all / 10;

    const Weights start = weights_from(EVAL_VALUES);
    Weights w = start;
    std::cout << w.size() / 2 << " numbers (each a middlegame and an endgame half), " << train
              << " positions to tune on, " << all - train << " set aside\n";

    // K: how sharply scores turn into results. It's chosen once, for the
    // starting numbers (the best fit, found by narrowing down a range), and
    // then kept fixed: otherwise the tuner could shrink every number and
    // raise K to match, which changes nothing.
    double low = 0.1, high = 5.0;
    for (int step = 0; step < 40; ++step) {
        const double a = low + (high - low) / 3, b = high - (high - low) / 3;
        if (error(d, 0, train, w, a, threads) < error(d, 0, train, w, b, threads)) high = b;
        else low = a;
    }
    const double K = (low + high) / 2;
    const double startTrain = error(d, 0, train, w, K, threads), startCheck = error(d, train, all, w, K, threads);
    std::cout << std::format("K = {:.3f}\n", K);
    std::cout << std::format("{:>6}  {:>12}  {:>12}\n", "epoch", "error", "set aside");
    std::cout << std::format("{:>6}  {:12.7f}  {:12.7f}\n", 0, startTrain, startCheck);

    // Adam: gradient descent that keeps, for each number, a running average
    // of its gradient (so steps keep going the same way through noise) and of
    // the gradient's size (so each number's step is scaled to its own
    // gradient: rarely used numbers move as readily as common ones).
    constexpr double BETA1 = 0.9, BETA2 = 0.999, EPSILON = 1e-8;
    Weights mean(w.size()), meanSquare(w.size()), best = w;
    double bestCheck = startCheck;
    int bestEpoch = 0;
    for (int epoch = 1; epoch <= maxEpochs; ++epoch) {
        Weights g = gradient(d, train, w, K, threads);
        // The hold: a pull back towards the starting numbers, growing with the
        // distance (the gradient of hold x (number - start)^2).
        for (std::size_t i = 0; i < w.size(); ++i)
            g[i] += 2 * hold * (w[i] - start[i]);
        for (std::size_t i = 0; i < w.size(); ++i) {
            mean[i] = BETA1 * mean[i] + (1 - BETA1) * g[i];
            meanSquare[i] = BETA2 * meanSquare[i] + (1 - BETA2) * g[i] * g[i];
            const double m = mean[i] / (1 - std::pow(BETA1, epoch)), v = meanSquare[i] / (1 - std::pow(BETA2, epoch));
            w[i] -= LEARNING_RATE * m / (std::sqrt(v) + EPSILON);
        }
        if (epoch % REPORT_EVERY == 0 || epoch == maxEpochs) {
            const double check = error(d, train, all, w, K, threads);
            std::cout << std::format("{:>6}  {:12.7f}  {:12.7f}\n", epoch, error(d, 0, train, w, K, threads), check)
                      << std::flush;
            if (check < bestCheck) {
                bestCheck = check;
                best = w;
                bestEpoch = epoch;
            } else if (epoch - bestEpoch >= PATIENCE) {
                std::cout << "the set-aside error stopped falling\n";
                break;
            }
        }
    }

    // Round to whole centipawns and show what changed.
    const EvalParams tuned = params_from(best);
    const Weights rounded = weights_from(tuned);
    std::cout << std::format("\nkept epoch {}: error {:.7f} (was {:.7f}), set aside {:.7f} (was {:.7f})\n", bestEpoch,
                             error(d, 0, train, rounded, K, threads), startTrain,
                             error(d, train, all, rounded, K, threads), startCheck);
    std::vector<std::string> names;
    for_each_param(EVAL_VALUES, [&](const std::string& name, const Score&) { names.push_back(name); });
    const Weights old = weights_from(EVAL_VALUES);
    std::cout << "\nthe numbers outside the square tables, before -> after:\n";
    for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i].rfind("psq", 0) != 0 && (old[2 * i] != 0 || old[2 * i + 1] != 0 || rounded[2 * i] != 0 || rounded[2 * i + 1] != 0))
            std::cout << std::format("  {:<22} {{{:5}, {:5}}} -> {{{:5}, {:5}}}\n", names[i], old[2 * i], old[2 * i + 1],
                                     rounded[2 * i], rounded[2 * i + 1]);

    const std::string howTuned = std::format(
        "// Tuned by tools/tune.cpp on {} positions from the engine's games against\n"
        "// itself (tools/datagen.cpp), starting from PeSTO's piece values and\n"
        "// square tables, by Ronald Friederich (author of the engine Rofchade), as\n"
        "// published on the Chess Programming Wiki page \"PeSTO's Evaluation\n"
        "// Function\". Error {:.5f} -> {:.5f} on the positions it tuned on, {:.5f} ->\n"
        "// {:.5f} on the tenth it set aside (K = {:.3f}).\n",
        train, startTrain, error(d, 0, train, rounded, K, threads), startCheck, error(d, train, all, rounded, K, threads), K);
    if (!write_values(outPath, tuned, howTuned)) {
        std::cout << "could not write " << outPath << '\n';
        return 1;
    }
    std::cout << "\nwrote " << outPath << " (copy it over src/eval_values.h to use it)\n";
    return 0;
}
