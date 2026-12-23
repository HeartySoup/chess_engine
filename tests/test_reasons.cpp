// Tests for the reasons behind the plan's ideas (reasons.h): that the table
// makes sense, that a reason is found where it is true and only there, and
// that it's about the pieces of the idea. Prints "all checks passed", or each
// check that failed.
//
// Whether they really are reasons is measured by tools/cause_test, not here.

#include <algorithm>
#include <cstdio>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "causes.h"
#include "movegen.h"
#include "notation.h"
#include "reasons.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(text, expected) do { const std::string got_ = (text); if (got_ != (expected)) { \
    std::printf("FAIL line %d:\n  got      %s\n  expected %s\n", __LINE__, got_.c_str(), std::string(expected).c_str()); ++failures; } } while (0)

static Idea idea(const Board& start, const char* text, IdeaKind kind) {
    std::vector<Move> line;
    Board b = start;
    std::istringstream in(text);
    for (std::string word; in >> word;) {
        std::string error;
        const Move m = parse_san(b, word, error);
        if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", word.c_str(), b.fen().c_str()); ++failures; break; }
        line.push_back(m);
        b.make_move(m);
    }
    for (const Idea& i : find_ideas(start, line)) if (i.kind == kind) return i;
    std::printf("FAIL: no such idea in %s\n", text); ++failures;
    return {};
}
static std::string why(const char* fen, const char* line, IdeaKind kind, int most = 3) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen); ++failures; return ""; }
    std::string all;
    for (const Reason& r : find_reasons(b, idea(b, line, kind), most)) all += (all.empty() ? "" : " | ") + r.text;
    return all;
}

int main() {
    init_attack_tables();
    using K = IdeaKind;

    // ---- The table ----
    std::map<std::string, const Cause*> causes;
    for (const Cause& c : all_causes()) causes[c.key] = &c;
    std::map<std::pair<int, std::string>, int> times;
    for (const ReasonRule& r : reason_rules()) {
        const std::string text = r.text;
        const auto c = causes.find(r.cause);
        if (c == causes.end()) { std::printf("FAIL: there's no cause %s\n", r.cause); ++failures; continue; }
        const Unit unit = c->second->unit;
        // A square can only be named if the cause is about squares, a file
        // only if it's about files.
        const bool squares = unit == Unit::PIECE || unit == Unit::SQUARE;
        if (text.find("{at}") != std::string::npos && !squares) { std::printf("FAIL: %s has no square\n", r.cause); ++failures; }
        if (text.find("{file}") != std::string::npos && unit != Unit::FILE) { std::printf("FAIL: %s has no file\n", r.cause); ++failures; }
        CHECK(r.about > 0 && r.about < 32); CHECK(!text.empty() && text.back() != '.');
        if (++times[{int(r.idea), r.cause}] > 1) { std::printf("FAIL: %s twice for %s\n", r.cause, idea_name(r.idea)); ++failures; }
    }

    // ---- Reasons that are there, and the same position without them ----
    // A knight one move from d5, which White's pawn on e4 protects.
    CHECK_TEXT(why("6k1/5ppp/3p4/4p3/4P3/2N5/5PPP/6K1 w - - 0 20", "Nd5 Kf8 Kf1 Ke8", K::OUTPOST),
               "Your knight on c3 can reach an outpost in one move | Your pawn protects d5, and their pawns can't guard it any more | You control d5 more than they do");
    // From b1 it takes two moves.
    CHECK_TEXT(why("6k1/5ppp/3p4/4p3/4P3/8/5PPP/1N4K1 w - - 0 20", "Nc3 Kf8 Nd5 Ke8", K::OUTPOST),
               "Your pawn protects d5, and their pawns can't guard it any more | You control d5 more than they do");
    CHECK(find_reasons(Board(), Idea{}, 0).empty());
    // Only as many as asked for, the first ones.
    CHECK_TEXT(why("6k1/5ppp/3p4/4p3/4P3/2N5/5PPP/6K1 w - - 0 20", "Nd5 Kf8 Kf1 Ke8", K::OUTPOST, 1), "Your knight on c3 can reach an outpost in one move");
    CHECK_TEXT(why("6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 0 20", "Rd1 Kf8 Kf1 Ke7", K::OPEN_FILE).substr(0, 47), "Your rook can go to the open d-file right away ");
    CHECK_TEXT(why("r3k2r/pppq1ppp/2npbn2/2b1p3/2B1P3/2NPBN2/PPPQ1PPP/R3K2R w KQkq - 0 9", "O-O O-O", K::CASTLE), "Nothing stands between your king and your rook");

    // A reason about another piece than the idea's is none: here the e-pawn
    // could challenge a pawn too, but it's the h-pawn that does.
    {
        const char* fen = "6k1/5pp1/8/3p3p/8/4P1P1/5P1P/6K1 b - - 0 20";
        const std::string text = why(fen, "h4 Kg2 Kf8", K::PAWN_BREAK);
        CHECK(text.find("h5") != std::string::npos); CHECK(text.find("d5") == std::string::npos);
    }
    // "It can take a pawn" is only told when it does.
    CHECK(why("8/5ppp/2k5/1p6/P7/8/5PPP/6K1 w - - 0 20", "axb5+ Kd6 Kf1 Ke7", K::MAKE_PASSED).find("a4 can take") != std::string::npos);
    CHECK(why("6k1/5ppp/8/1p6/P7/8/5PPP/6K1 w - - 0 20", "a5 Kf8 a6 Ke7", K::MAKE_PASSED).find("can take") == std::string::npos);

    // The king leaves the edge for the center, or goes along it: only then the
    // edge is a reason.
    CHECK(why("8/5k1p/6p1/8/8/6P1/7P/7K w - - 0 40", "Kg2 Kf6 Kf3 Kf5 Ke3 Ke5", K::ACTIVE_KING).find("on the edge") != std::string::npos);
    CHECK(why("8/p7/5k1K/6pP/6P1/b4P2/3p4/3B4 w - - 0 47", "Kh7 Kf7 Kh8 Kf8", K::ACTIVE_KING).find("on the edge") == std::string::npos);

    // A weak pawn: only "why now" is told, not that it's weak. The rook and the
    // bishop attack d5, and only the rook protects it.
    CHECK(why("3r2k1/pp3ppp/8/3p4/8/4PB2/PP2NPPP/3R2K1 w - - 0 20", "Bxd5 Kf8 Kf1 Ke7", K::TARGET_PAWN).find("d5 has more attackers than protectors") != std::string::npos);
    CHECK(why("3r2k1/pp3ppp/2n5/3p4/8/4PB2/PP2NPPP/3R2K1 b - - 0 20", "Ne7 Kf1 Kf8 Ke1", K::GUARD_PAWN).find("Your weak pawn on d5 has more attackers than protectors") != std::string::npos);

    // ---- The squares: only of pieces and squares, and what the text names ----
    {
        Board b; b.set_fen("6k1/5ppp/3p4/4p3/4P3/2N5/5PPP/6K1 w - - 0 20");
        const Idea outpost = idea(b, "Nd5 Kf8 Kf1 Ke8", K::OUTPOST);
        CHECK(outpost.actors == square_bb(C3)); CHECK_TEXT(outpost.goal + ": " + outpost.how + ".", outpost.text);
        const auto two = find_reasons(b, outpost, 2);
        CHECK(two.size() == 2 && two[0].squares == square_bb(C3) && two[1].squares == square_bb(D5));
        CHECK(!two[0].together && !two[1].together);
        CHECK(idea_where(b, WHITE, outpost) == (square_bb(C3) | square_bb(D5)));
    }

    // ---- Pairs that count together ----
    for (const ReasonPair& pair : reason_pairs()) {
        int at[2] = {}, group[2] = {-1, -1};
        for (const ReasonRule& rule : reason_rules())
            for (int k : {0, 1}) if (rule.idea == pair.idea && std::string(rule.cause) == (k ? pair.second : pair.first)) { ++at[k]; group[k] = rule.group; }
        // Both are in the table, and in different groups, or they'd never be told together.
        CHECK(at[0] == 1 && at[1] == 1 && group[0] != group[1]);
    }
    {
        // A pawn ahead, and the rooks can be traded: the pawn comes first,
        // though the table has it last.
        Board b; b.set_fen("3r2k1/5ppp/2n5/8/8/2N5/P4PPP/3R2K1 w - - 0 20");
        const Idea trade = idea(b, "Rxd8+ Nxd8 Kf1 Kf8", K::TRADE_PIECES);
        const auto both = find_reasons(b, trade);
        CHECK(both.size() >= 2 && both[0].text == "You're a pawn ahead" && both[1].text == "Their rook on d8 can be traded for yours");
        CHECK(both.size() >= 2 && !both[0].together && both[1].together);
        // Room for one only: then it's just the first of the table.
        CHECK_TEXT(find_reasons(b, trade, 1)[0].text, "Their rook on d8 can be traded for yours"); CHECK(!find_reasons(b, trade, 1)[0].together);
        // The pawn that can be won is the one that holds up yours.
        b.set_fen("6k1/5ppp/3p4/2P5/8/8/5PPP/6K1 w - - 0 20");
        const auto passed = find_reasons(b, idea(b, "cxd6 h6 Kf1 Kf8", K::MAKE_PASSED));
        CHECK(passed.size() >= 2 && passed[0].text == "Their pawn on d6 is attacked, and nothing protects it");
        CHECK(passed.size() >= 2 && passed[1].text == "Only one pawn of theirs stops your pawn on c5 from being passed" && passed[1].together);
        for (std::size_t k = 2; k < passed.size(); ++k) CHECK(!passed[k].together);
    }

    // ---- Both colors are told the same ----
    {
        const std::string white = why("6k1/5ppp/3p4/4p3/4P3/2N5/5PPP/6K1 w - - 0 20", "Nd5 Kf8 Kf1 Ke8", K::OUTPOST);
        std::string black = why("6k1/5ppp/2n5/4p3/4P3/3P4/5PPP/6K1 b - - 0 20", "Nd4 Kf1 Kf8 Ke1", K::OUTPOST);
        for (const auto& [from, to] : {std::pair<std::string, std::string>{"c6", "c3"}, {"d4", "d5"}})
            for (std::size_t k; (k = black.find(from)) != std::string::npos;) black.replace(k, 2, to);
        CHECK_TEXT(black, white);
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
