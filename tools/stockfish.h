// Stockfish, the strongest engine there is, as a judge of what ours says. It
// isn't part of the project: https://stockfishchess.org, unpacked under
// data/stockfish.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "board.h"
#include "engine_process.h"
#include "movegen.h"
#include "notation.h"
#include "plan.h"

class Stockfish {
public:
    static constexpr const char* PROGRAM = "data/stockfish/unpacked/stockfish/stockfish-windows-x86-64-universal.exe";
    Stockfish() {
        if (!start_engine(engine, PROGRAM, {"Threads=1", "Hash=32"})) { std::printf("can't start %s\n", PROGRAM); std::exit(1); }
    }
    void forget() { engine.send("ucinewgame"); }  // between positions

    // Its best lines, as `look` gives ours. Its scores are about twice ours,
    // so they are halved: then win_chances() is the same for both.
    std::vector<PlanLine> look(const Board& b, std::uint64_t nodes, int count = 1) {
        if (count != lineCount) engine.send("setoption name MultiPV value " + std::to_string(lineCount = count));
        engine.send("position fen " + b.fen());
        engine.send("go nodes " + std::to_string(nodes));
        std::map<int, PlanLine> found;
        std::string text;
        while (true) {
            if (!engine.read_line(text, 120000)) { std::printf("Stockfish stopped answering at %s\n", b.fen().c_str()); std::exit(1); }
            if (text.rfind("bestmove", 0) == 0) break;
            if (text.find(" pv ") == std::string::npos || text.find("bound ") != std::string::npos) continue;
            std::istringstream words(text);
            std::string w;
            int number = 1;
            PlanLine line;
            while (words >> w) {
                if (w == "multipv") words >> number;
                else if (w == "cp") { words >> line.score.cp; line.score.cp /= 2; }
                else if (w == "mate") words >> line.score.mateIn;
                else if (w == "pv") {
                    Board at = b;
                    while (words >> w) {
                        const Move m = parse_uci(at, w);
                        if (m.is_null()) break;
                        line.moves.push_back(m);
                        at.make_move(m);
                    }
                }
            }
            if (!line.moves.empty()) found[number] = line;
        }
        std::vector<PlanLine> lines;
        for (auto& [n, line] : found) lines.push_back(line);
        return lines;
    }

private:
    EngineProcess engine;
    int lineCount = 1;
};
