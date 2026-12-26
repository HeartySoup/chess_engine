// The positions that plan_lines wrote, with all their lines, and what the plan
// would tell about them: for the tools that measure the plan.
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "notation.h"
#include "plan.h"

struct Case {
    std::string id;
    Board start;
    std::vector<PlanLine> expected, played;
    std::vector<std::vector<Move>> again;  // the best move played out twice more
    std::vector<std::vector<Move>> extra;  // and five times more, if no target was clear
    std::vector<Move> reference;  // for the suite: its best move, played out
};

inline std::vector<Case> read_cases(const std::string& file) {
    std::vector<Case> cases;
    std::ifstream in(file);
    std::string text;
    while (std::getline(in, text)) {
        std::istringstream words(text);
        std::string what;
        words >> what;
        if (what == "P") {
            Case c;
            words >> c.id;
            std::string fen;
            std::getline(words, fen);
            if (!c.start.set_fen(fen.substr(1))) { std::printf("bad position %s\n", fen.c_str()); std::exit(1); }
            cases.push_back(std::move(c));
            continue;
        }
        std::string kind, score, uci;
        words >> kind >> score;
        PlanLine line;
        if (score[0] == '#') line.score.mateIn = std::atoi(score.c_str() + 1);
        else line.score.cp = std::atoi(score.c_str());
        Board b = cases.back().start;
        while (words >> uci) {
            line.moves.push_back(parse_uci(b, uci));
            b.make_move(line.moves.back());
        }
        if (kind == "pv") cases.back().expected.push_back(line);
        else if (kind == "play") cases.back().played.push_back(line);
        else if (kind == "again") cases.back().again.push_back(line.moves);
        else if (kind == "extra") cases.back().extra.push_back(line.moves);
        else cases.back().reference = line.moves;
    }
    // The file may still be being written: only whole cases count.
    std::erase_if(cases, [](const Case& c) { return c.reference.empty() || c.played.empty(); });
    return cases;
}

inline bool among(const std::vector<Idea>& ideas, const Idea& idea) {
    for (const Idea& i : ideas) if (same_idea(i, idea)) return true;
    return false;
}

inline std::vector<std::vector<Move>> lines_of(const Case& c) {
    std::vector<std::vector<Move>> lines = {c.played[0].moves};
    lines.insert(lines.end(), c.again.begin(), c.again.end());
    lines.insert(lines.end(), c.extra.begin(), c.extra.end());
    for (std::size_t i = 1; i < c.played.size(); ++i)
        if (win_chances(c.played[0].score) - win_chances(c.played[i].score) < 0.2) lines.push_back(c.played[i].moves);
    return lines;
}

// The ideas the plan would tell, as the app makes it.
inline std::vector<Idea> told_ideas(const Case& c, double from) {
    PlanLines lines;
    lines.expected = c.expected;
    lines.played = {c.played[0].moves};
    lines.played.insert(lines.played.end(), c.again.begin(), c.again.end());
    lines.played.insert(lines.played.end(), c.extra.begin(), c.extra.end());
    for (std::size_t i = 1; i < c.played.size(); ++i)
        if (win_chances(c.played[0].score) - win_chances(c.played[i].score) < 0.2) lines.others.push_back(c.played[i].moves);
    std::vector<Idea> ideas = choose_ideas(c.start, lines);
    std::erase_if(ideas, [&](const Idea& i) { return i.weight < from; });
    return ideas;
}

// The suite's themes that the plan has ideas for.
struct SuiteTheme { const char* name; std::vector<IdeaKind> ideas; };
inline const std::vector<SuiteTheme> THEMES = {
    {"Undermine", {IdeaKind::PAWN_BREAK}},
    {"Open_Files_and_Diagonals", {IdeaKind::OPEN_FILE, IdeaKind::DIAGONAL}},
    {"Knight_Outposts", {IdeaKind::OUTPOST, IdeaKind::WEAK_SQUARE, IdeaKind::KNIGHT_CENTER}},
    {"Square_Vacancy", {IdeaKind::OUTPOST, IdeaKind::WEAK_SQUARE, IdeaKind::INVADE, IdeaKind::SEVENTH_RANK}},
    {"Bishop_vs_Knight", {IdeaKind::BISHOP_PAIR}},
    {"Offer_of_Simplification", {IdeaKind::TRADE_QUEENS, IdeaKind::TRADE_PIECES}},
    {"Simplification", {IdeaKind::TRADE_QUEENS, IdeaKind::TRADE_PIECES}},
    {"AKPC", {IdeaKind::WING_PAWNS, IdeaKind::PAWN_STORM, IdeaKind::PAWN_BREAK}},  // the f-, g- and h-pawns advance
    {"Advancement_of_a/b/c_pawns", {IdeaKind::WING_PAWNS, IdeaKind::PAWN_BREAK, IdeaKind::PUSH_PASSED, IdeaKind::MAKE_PASSED}},
    {"King_Activity", {IdeaKind::ACTIVE_KING}},
    {"Center_Control", {IdeaKind::CENTER, IdeaKind::PAWN_BREAK, IdeaKind::KNIGHT_CENTER}},
    {"Pawn_Play_in_the_Center", {IdeaKind::CENTER, IdeaKind::PAWN_BREAK}},
    {"7th_Rank", {IdeaKind::SEVENTH_RANK}},
};
