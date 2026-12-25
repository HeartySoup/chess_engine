// The mistakes that mistake_lines saved, for the tools that judge what the
// review says about them.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "board.h"
#include "notation.h"

struct MistakeCase {
    using Line = std::vector<Move>;
    std::string id, tactic;       // tactic: "after", "instead" or nothing
    double lost = 0;
    Board before, after;
    std::optional<Board> earlier;
    Move played, last;
    Line tacticLine;
    std::vector<Line> my, their, pass;
    Line best, bad;
    Line sfBest, sfBad, sfPass;   // Stockfish's
    double sfBefore = 0, sfAfter = 0, sfPassPoints = -1;
    int told = 0;                 // QuietMistake::Told::Kind
    std::string text;
    bool idea = false, ideaMissed = false;
    int ideaKind = 0;
    double worth = 0, sfWorth = 0;
    int passing = 0;              // PassTest::Kind
    Move answer;
    double sfAnswer = 0, sfAnswerPassed = 0, sfPassed = 0;
    Line sfBest2, sfBad2;         // may be empty
};

inline std::vector<MistakeCase> read_mistakes(const std::string& file) {
    std::vector<MistakeCase> cases;
    std::ifstream in(file);
    if (!in) { std::printf("can't open %s\n", file.c_str()); std::exit(1); }
    MistakeCase c;
    for (std::string text; std::getline(in, text);) {
        std::istringstream words(text);
        std::string what, w;
        words >> what;
        const auto moves = [&](Board b) {
            MistakeCase::Line line;
            while (words >> w) {
                const Move m = parse_uci(b, w);
                if (m.is_null()) { std::printf("%s: bad move %s\n", c.id.c_str(), w.c_str()); std::exit(1); }
                line.push_back(m);
                b.make_move(m);
            }
            return line;
        };
        const auto rest = [&] { std::string r; std::getline(words >> std::ws, r); return r; };
        const auto passed = [&] { Board b = c.before, p; b.make_null_move(); p.set_fen(b.fen()); return p; };
        if (what == "M") {
            c = MistakeCase();
            words >> c.id >> c.lost;
            c.before.set_fen(rest());
        } else if (what == "played") {
            words >> w;
            c.played = parse_uci(c.before, w);
        } else if (what == "last") {
            words >> w;
            Board b;
            b.set_fen(rest());
            c.earlier = b;
            c.last = parse_uci(b, w);
            // The same position, but it knows the move before it.
            b.make_move(c.last);
            c.before = b;
        } else if (what == "tactic") {
            words >> c.tactic;
            c.tacticLine = moves(c.tactic == "after" ? c.before : *c.earlier);
        } else if (what == "my") c.my.push_back(moves(c.before));
        else if (what == "their") { Board b = c.before; b.make_move(c.played); c.their.push_back(moves(b)); }
        else if (what == "best") c.best = moves(c.before);
        else if (what == "bad") c.bad = moves(c.before);
        else if (what == "pass") c.pass.push_back(moves(passed()));
        else if (what == "sf_best") c.sfBest = moves(c.before);
        else if (what == "sf_bad") c.sfBad = moves(c.before);
        else if (what == "sf_pass") c.sfPass = moves(passed());
        else if (what == "sf_points") words >> c.sfBefore >> c.sfAfter >> c.sfPassPoints;
        else if (what == "told") { words >> c.told; c.text = rest(); }
        else if (what == "idea") { c.idea = true; words >> c.ideaMissed >> c.ideaKind >> c.worth >> c.sfWorth; }
        else if (what == "passing") { words >> c.passing >> w >> c.sfAnswer >> c.sfAnswerPassed >> c.sfPassed; Board b = c.before; b.make_move(c.played); c.answer = parse_uci(b, w); }
        else if (what == "sf_best2") c.sfBest2 = moves(c.before);
        else if (what == "sf_bad2") c.sfBad2 = moves(c.before);
        else if (what == "end") {
            c.after = c.before;
            c.after.make_move(c.played);
            cases.push_back(c);
        }
    }
    return cases;
}
