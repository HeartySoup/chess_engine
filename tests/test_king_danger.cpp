// Tests for whose king is in more danger, and for the pawn right next to a king
// (king_danger.h). Prints "all checks passed", or what went wrong.
#include <algorithm>
#include <cstdio>
#include <string>

#include "bitboard.h"
#include "board_labels.h"
#include "imbalance.h"
#include "king_danger.h"
#include "move_facts.h"
#include "notation.h"
#include "recap.h"
#include "sights.h"
#include "whole_plan.h"

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (false)
#define SAME(x, y) do { const std::string a = (x), b_ = (y); if (a != b_) { std::printf("FAIL line %d\n  is     %s\n  should %s\n", __LINE__, a.c_str(), b_.c_str()); ++failures; } } while (false)
Board position(const char* fen) { Board b; if (!b.set_fen(fen)) { std::printf("bad FEN %s\n", fen); ++failures; } return b; }
Move move(const Board& b, const char* san) { std::string error; const Move m = parse_san(b, san, error); if (m.is_null()) { std::printf("bad move %s: %s\n", san, error.c_str()); ++failures; } return m; }
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
// The other way round: White and Black change places.
std::string mirrored(const std::string& fen) {
    std::string board = fen.substr(0, fen.find(' ')), rest = fen.substr(fen.find(' ') + 1), rows, row;
    for (char& c : board) c = c >= 'a' && c <= 'z' ? char(c - 32) : c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    for (std::size_t i = 0; i <= board.size(); ++i) {
        if (i == board.size() || board[i] == '/') rows = row + (rows.empty() ? "" : "/") + rows, row.clear();
        else row += board[i];
    }
    return rows + (rest[0] == 'w' ? " b - - 0 20" : " w - - 0 20");
}
}  // namespace

int main() {
    init_attack_tables();

    // ---- The signs ----
    const char* games[] = {"r3rnkb/3q1p1p/3p1npP/1p1pp1B1/2P1PP2/pP4N1/P2Q2PN/4RRK1 w - - 0 20", "r2q1rk1/pp3p1p/8/8/8/8/PP3PPP/R2Q1RK1 w - - 0 20",
                           "2k3r1/ppp1qp2/3b4/3P3Q/1P1p1P2/P2P1RP1/4PK2/2R5 w - - 3 28", "5r1r/6kn/p2q2nR/1ppp4/5PQ1/2P1P3/PP1NBP2/2K4R b - - 2 27"};
    for (const char* fen : games) {
        const Board b = position(fen), m = position(mirrored(fen).c_str());
        for (const Color c : {WHITE, BLACK}) {
            const KingDanger x = king_danger(b, c), y = king_danger(m, opposite(c));
            CHECK(x.signs == y.signs && std::abs(x.sum - y.sum) < 1e-9);
            const std::string text = danger_text(b, c);
            CHECK(text.size() <= 130 && !has(text, "**") && (text.empty() || text.back() != '.'));
        }
    }
    // Without their queen there is no danger.
    CHECK(king_danger(position("r4rk1/pp3p1p/8/8/8/8/PP3PPP/R4RK1 w - - 0 20"), BLACK).sum == 0);
    // An open file in front of it, and nothing else different.
    const Board open = position("r2q1rk1/pp3p1p/8/8/8/8/PP3PPP/R2Q1RK1 w - - 0 20");
    CHECK(king_danger(open, BLACK).sum > king_danger(open, WHITE).sum + KingDanger::CLEAR);
    CHECK(safer_king(open) == std::optional(WHITE));
    // The engine's test decides: it can agree, not care, or say the opposite.
    CHECK(safer_king(open, 0.1) == std::optional(WHITE));
    CHECK(!safer_king(open, 0.0) && !safer_king(open, -0.2));
    // About the same on the board? Then it can say so by itself, if it's clear enough.
    const Board game = position(games[0]);
    CHECK(!safer_king(game) && !safer_king(game, 0.05));
    CHECK(safer_king(game, 0.17) == std::optional(WHITE));

    // The row about the king goes, comes, or changes sides with it.
    const auto king = [](const Balance& all) { const Imbalance* found = nullptr; for (const Imbalance& i : all.all) if (i.kind == Imbalance::KING) found = &i; return found; };
    Balance now = balance_of(open);
    CHECK(king(now) && king(now)->good == WHITE);
    judge_kings(now, open, 0.0);
    CHECK(!king(now));
    Balance then = balance_of(game);
    judge_kings(then, game, 0.17);
    CHECK(king(then) && king(then)->good == WHITE && has(king(then)->detail, "the pawn on h6 takes g7 away from it"));

    // ---- The pawn on h6 ----
    const auto h6 = king_clamp(game, square_from_string("h6"));
    CHECK(h6 && h6->takes == square_from_string("g7") && h6->mate && h6->guards == square_bb(square_from_string("h8")));
    if (h6) SAME(clamp_text(game, *h6), "it takes g7 away from Black's king, and a queen there would be mate. Only the bishop on h8 guards that square");
    CHECK(!king_clamp(game, square_from_string("f4")) && !king_clamp_of(game, BLACK));
    // Not if a pawn can just take it, or if the king can step out, and not without a queen.
    CHECK(!king_clamp(position("5rk1/5pp1/7P/8/8/8/8/3Q2K1 w - - 0 30"), square_from_string("h6")));
    const auto out = king_clamp(position("5k2/8/7P/8/8/8/8/3Q2K1 w - - 0 30"), square_from_string("h6"));
    CHECK(out && !out->mate);
    CHECK(!king_clamp(position("5rk1/5p1p/6pP/8/8/8/8/3R2K1 w - - 0 30"), square_from_string("h6")));
    CHECK(king_clamp(position("3q2k1/8/8/8/8/7p/5P1P/5RK1 b - - 0 30"), square_from_string("h3")).has_value());

    // A pawn that is about to be taken is no strength.
    const Board falls = position("5rk1/5p1p/5P2/7q/8/8/5PPP/3Q2K1 b - - 0 30"), held = position("5rk1/5p1p/5P2/7q/8/5Q2/5PPP/6K1 b - - 0 30"), lost = position("5rk1/5p1p/5Pq1/8/8/8/5PPP/3Q2K1 b - - 0 30");
    CHECK(king_clamp(falls, square_from_string("f6")) && !king_clamp(falls, square_from_string("f6"))->loose && king_clamp_of(falls, WHITE));
    CHECK(king_clamp(held, square_from_string("f6")) && !king_clamp(held, square_from_string("f6"))->loose);
    CHECK(king_clamp(lost, square_from_string("f6")) && king_clamp(lost, square_from_string("f6"))->loose && !king_clamp_of(lost, WHITE));
    for (const BoardLabel& l : board_labels(lost)) CHECK(l.kind != BoardLabel::AT_KING);

    // It isn't overextended, and the label says what it does.
    bool seen = false;
    for (const BoardLabel& l : board_labels(game)) {
        if (l.square != square_from_string("h6")) continue;
        CHECK(l.kind != BoardLabel::OVEREXTENDED);
        if (l.kind != BoardLabel::AT_KING) continue;
        seen = true;
        CHECK(l.good == WHITE);
        SAME(l.here, "It takes g7 away from Black's king, and a queen there would be mate. Only the bishop on h8 guards that square.");
    }
    CHECK(seen);

    // What a move does about it.
    const Board later = position("r3rnkb/3q1p1p/3p3P/1p1P2Bp/2P2Q2/pP6/P5PN/4RRK1 w - - 0 23");
    SAME(clamp_move(later, move(later, "Bf6")), "goes after the bishop on h8, the only piece that keeps a queen from giving mate on g7");
    SAME(clamp_move(later, move(later, "Kh1")), "");
    const Board free = position("5rk1/5p1p/6pP/8/8/8/8/3Q2K1 w - - 0 30"), before = position("5rk1/5p1p/6p1/7P/8/8/8/3Q2K1 w - - 0 30");
    SAME(clamp_move(free, move(free, "Qd4")), "aims the queen at g7, where she would give mate");
    SAME(clamp_move(before, move(before, "h6")), "takes g7 away from the king, where a queen would now be mate");
    bool told = false;
    for (const MoveFact& f : move_facts(later, move(later, "Bf6"))) told |= f.kind == MoveFact::KING_SQUARE;
    CHECK(told);

    // A king with few pawns in front of it that isn't the one in danger is no fact worth showing.
    for (const Sight& s : sights_of(game, WHITE)) CHECK(s.kind != Sight::KING_OPEN || s.good == WHITE);

    // Little room: the king that the plan goes for stays longer than why it's urgent, and in
    // another plan it's the other way round.
    for (const int kind : {int(PlanText::KING), int(PlanText::USE)}) {
        using P = Recap::Part;
        Recap r;
        r.start = game, r.wholeKind = kind;
        const auto row = [&](P::Kind k, const char* name, const char* had) { P p{k, k == P::PLAN ? "The longer plan" : Recap::BOARD, "Something.", 0, {}}; p.name = name, p.has = had, p.detail = had, p.whole = true; r.parts.push_back(p); };
        row(P::LINK, "Your lead in development", "Lead in development"), row(P::LINK, "Black's king in danger", "Safer king");
        row(P::PLAN, "", ""), row(P::PLAN, "What it's built on", ""), row(P::PLAN, "How", ""), row(P::PLAN, "Why now", "");
        const auto there = [&](const std::string& name) { return std::any_of(r.parts.begin(), r.parts.end(), [&](const P& p) { return p.name == name; }); };
        int steps = 0;
        while (there("Why now") && there("Black's king in danger") && steps < 20 && shorten(r)) ++steps;
        CHECK(there("Black's king in danger") == (kind == PlanText::KING) && there("Why now") != there("Black's king in danger"));
        CHECK(there("What it's built on") && there("How") && there(""));
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
