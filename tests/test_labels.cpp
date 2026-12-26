// Tests for the words on pieces and squares: the facts (board_labels.h), and
// what the engine tries out (board_study.h). Prints "all checks passed", or
// each check that failed.
//
// How often they are right is measured by tools/label_check, not here.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "bitboard.h"
#include "board_labels.h"
#include "board_study.h"
#include "movegen.h"
#include "notation.h"
#include "plan_story.h"
#include "../tools/play_out.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static const BoardLabel* find(const std::vector<BoardLabel>& all, BoardLabel::Kind kind, const char* square) {
    for (const BoardLabel& l : all) if (l.kind == kind && l.square == square_from_string(square)) return &l;
    return nullptr;
}
static bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
static BoardStudy study(const std::string& fen, const std::vector<Move>& planned = {}) {
    TranspositionTable tt(16);
    BoardStudent s(position(fen), planned);
    int looks = 0;
    while (!s.done() && looks < 500) { s.answer(plan_lines(look(s.position(), s.nodes(), s.line_count(), tt))); ++looks; }
    CHECK(s.done());
    CHECK(s.progress() == 1);
    return s.result();
}

// The same position with the colors swapped and the board turned over.
static std::string mirrored(const std::string& fen) {
    const std::size_t end = fen.find(' ');
    std::string board = fen.substr(0, end), rows, row;
    std::vector<std::string> all;
    for (char c : board + "/") { if (c == '/') { all.push_back(row); row.clear(); } else row += char(std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c) : std::toupper(c)); }
    std::reverse(all.begin(), all.end());
    for (const std::string& r : all) rows += (rows.empty() ? "" : "/") + r;
    return rows + (fen[end + 1] == 'w' ? " b" : " w") + " - - 0 30";
}

int main() {
    init_attack_tables();

    // ---- A pinned pawn protects only on paper ----
    {
        const std::string fen = "3q1rk1/pp3p2/6p1/8/8/1B4Q1/PP3PPP/6K1 w - - 0 1";
        const auto all = board_labels(position(fen));
        const BoardLabel* pin = find(all, BoardLabel::PINNED, "f7");
        CHECK(pin); if (pin) { CHECK(pin->good == WHITE); CHECK(has(pin->here, "bishop on b3")); CHECK(has(pin->hidden, "g6")); CHECK(has(pin->hidden, "only on paper")); }
        Bitboard shown = 0;
        CHECK(has(paper_guard(position(fen), square_from_string("g6"), &shown), "pinned to the king")); CHECK(shown & square_bb(square_from_string("b3")));
        // The engine takes it: by counting it's safe, but it isn't.
        const BoardStudy s = study(fen);
        const BoardLabel* bad = find(s.labels, BoardLabel::BADLY_GUARDED, "g6");
        CHECK(bad); if (bad) { CHECK(has(bad->hidden, "The pawn on f7 seems to protect it")); CHECK(bad->tried); CHECK(!bad->moves.empty() && bad->moves[0].to() == square_from_string("g6")); }
        // Without the bishop the pawn does its job.
        const std::string held = "3q1rk1/pp3p2/6p1/8/8/6Q1/PP3PPP/6K1 w - - 0 1";
        CHECK(!find(board_labels(position(held)), BoardLabel::PINNED, "f7"));
        CHECK(paper_guard(position(held), square_from_string("g6")).empty());
        CHECK(!find(study(held).labels, BoardLabel::BADLY_GUARDED, "g6"));
    }
    // A square that a pinned pawn only seems to guard.
    {
        const BoardStudy s = study("2r3k1/pp3p2/8/8/5N2/1B6/PP3PPP/6K1 w - - 0 1");
        const BoardLabel* l = find(s.labels, BoardLabel::WEAK_SQUARE, "g6");
        CHECK(l); if (l) { CHECK(has(l->hidden, "pinned to the king on g8 by the bishop on b3")); CHECK(l->good == WHITE); }
        CHECK(!find(study("2r3k1/pp3p2/8/8/5N2/8/PP3PPP/6K1 w - - 0 1").labels, BoardLabel::WEAK_SQUARE, "g6"));
    }

    // ---- As many attackers as protectors ----
    {
        const auto all = board_labels(position("4k3/8/3p4/4n3/8/5N2/8/4K3 w - - 0 1"));
        const BoardLabel* l = find(all, BoardLabel::TARGET, "e5");
        CHECK(l); if (l) { CHECK(has(l->here, "attacked once and protected once")); CHECK(l->good == WHITE); }
        // Two protectors: there's one to spare.
        CHECK(!find(board_labels(position("4k3/8/3p1p2/4n3/8/5N2/8/4K3 w - - 0 1")), BoardLabel::TARGET, "e5"));
    }
    // ---- One piece, two jobs ----
    {
        const BoardLabel* l = nullptr;
        const auto all = board_labels(position("1r2n1k1/8/8/8/1b6/8/8/1R2R1K1 w - - 0 1"));
        CHECK((l = find(all, BoardLabel::OVERWORKED, "b8"))); if (l) { CHECK(has(l->here, "knight")); CHECK(has(l->here, "bishop")); }
        CHECK(!find(board_labels(position("1r2n1k1/8/8/8/1b6/8/8/1R4K1 w - - 0 1")), BoardLabel::OVERWORKED, "b8"));
    }
    // ---- No safe square ----
    CHECK(find(board_labels(position("8/B1k5/1p6/8/8/8/8/4K3 w - - 0 1")), BoardLabel::TRAPPED, "a7"));
    CHECK(!find(board_labels(position("8/B1k5/8/1p6/8/8/8/4K3 w - - 0 1")), BoardLabel::TRAPPED, "a7"));
    // ---- Pawns, and a piece without a protector ----
    {
        const auto all = board_labels(position("4k3/8/8/3p4/8/7n/P7/3RK3 w - - 0 1"));
        CHECK(find(all, BoardLabel::PASSED_PAWN, "a2")); CHECK(find(all, BoardLabel::LOOSE, "h3")); CHECK(!find(all, BoardLabel::LOOSE, "d1"));
    }

    // ---- It looks free, but it's mate ----
    {
        const std::string fen = "3r2k1/5ppp/8/8/8/8/3P1PPP/4R1K1 b - - 0 1";
        const BoardStudy s = study(fen);
        const BoardLabel* l = find(s.labels, BoardLabel::POISONED, "d2");
        CHECK(l); if (l) { CHECK(l->good == WHITE); CHECK(has(l->hidden, "White mates")); CHECK(l->moves.size() == 2); }
        CHECK(!find(s.labels, BoardLabel::HANGING, "d2"));
        // The same as an idea of Black's.
        const auto a = std::find_if(s.attempts.begin(), s.attempts.end(), [](const Attempt& x) { return x.kind == Attempt::TAKE && !x.works; });
        CHECK(a != s.attempts.end()); if (a != s.attempts.end()) { CHECK(a->idea == "Take the pawn on d2 with the rook"); CHECK(a->loses); CHECK(has(a->why, "White mates")); }
        // With a way out for the king it's just a pawn.
        const BoardStudy free = study("3r2k1/5pp1/7p/8/8/8/3P1PPP/4R1K1 b - - 0 1");
        CHECK(!find(free.labels, BoardLabel::POISONED, "d2")); CHECK(find(free.labels, BoardLabel::HANGING, "d2"));
    }
    // Nobody can wait while in check: only the facts.
    {
        const BoardStudy s = study("rnb4r/ppk2Bp1/2pBPn1p/7Q/4P2P/2q5/P1P2PP1/R2R2K1 b - - 0 16");
        CHECK(s.attempts.empty()); CHECK(!s.labels.empty());
        CHECK(std::none_of(s.labels.begin(), s.labels.end(), [](const BoardLabel& l) { return l.tried; }));
    }
    // An idea of the plan that comes too early: 23. f3 would allow a fork.
    {
        const Board b = position("rn3rk1/4b2p/1p1q2p1/3p1p2/1P2nP2/P2BP2P/1B2QP2/1KR4R w - - 3 23");
        std::string error;
        const Move early = parse_san(b, "f3", error);
        const BoardStudy s = study(b.fen(), {early});
        const auto a = std::find_if(s.attempts.begin(), s.attempts.end(), [&](const Attempt& x) { return x.move == early; });
        CHECK(a != s.attempts.end());
        if (a != s.attempts.end()) { CHECK(!a->works); CHECK(has(a->why, "Ng3 forks the queen on e2 and the rook on h1")); CHECK(a->line.size() >= 2 && a->line[0] == early); }
        // And how it's told: not more than fits.
        GamePlan plan;
        plan.start = b;
        plan.side = WHITE;
        plan.line = {parse_san(b, "Rhd1", error)};
        const PlanStory told = tell_plan(plan, nullptr, &s);
        CHECK(told.labels.size() <= 4);
        CHECK(!told.sections.empty() && told.sections.back().heading == "Looks good, but fails");
        std::set<int> squares;
        for (const BoardLabel& l : told.labels) CHECK(squares.insert(l.square).second);  // one sign on each
        CHECK(tell_plan(plan, nullptr).labels.empty());
    }

    // ---- Every word has a meaning, and every label a reason ----
    for (int k = 0; k < BoardLabel::COUNT; ++k) { CHECK(*label_name(BoardLabel::Kind(k))); CHECK(*label_meaning(BoardLabel::Kind(k))); }
    {
        std::mt19937 random(5);
        int seen = 0;
        for (int game = 0; game < 60; ++game) {
            Board b;
            for (int i = 0; i < 70; ++i) {
                MoveList legal;
                generate_legal_moves(b, legal);
                if (legal.size() == 0) break;
                b.make_move(*(legal.begin() + int(random() % legal.size())));
                if (i % 7) continue;
                // (Castling and the move number count for some of the facts: without them.)
                std::string fen = b.fen();
                fen = fen.substr(0, fen.find(' ') + 2) + " - - 0 30";
                const auto one = board_labels(position(fen)), two = board_labels(position(mirrored(fen)));
                std::set<std::tuple<int, int, int>> here, there;
                for (const BoardLabel& l : one) {
                    ++seen;
                    here.insert({l.kind, l.square, l.good});
                    if (l.here.empty() || l.here.back() != '.' || !(l.squares & square_bb(l.square)) || (l.kind != BoardLabel::WEAK_SQUARE && position(fen).piece_on(l.square) == NO_PIECE)) { std::printf("FAIL: %s on %s in %s: \"%s\"\n", label_name(l.kind), square_to_string(l.square).c_str(), fen.c_str(), l.here.c_str()); ++failures; }
                }
                // The same for the other side, with the colors swapped.
                for (const BoardLabel& l : two) there.insert({l.kind, l.square ^ 56, 1 - l.good});
                if (here != there) { std::printf("FAIL: other labels with the colors swapped: %s\n", fen.c_str()); ++failures; }
            }
        }
        CHECK(seen > 1000);
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
