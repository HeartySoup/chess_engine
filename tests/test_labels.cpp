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
#include "back_rank.h"
#include "board_labels.h"
#include "board_study.h"
#include "label_links.h"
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

static BoardLabel label(BoardLabel::Kind kind, const char* square, Color good, const std::vector<Move>& moves = {}) {
    const Square s = square_from_string(square);
    return {kind, s, good, 10, "Because.", "", square_bb(s), moves, false};
}
// What the line does about it, for the side to move.
static LabelLink link(const std::string& fen, const std::vector<const char*>& line, const BoardLabel& l) {
    const Board start = position(fen);
    Board b = start;
    std::vector<Move> moves;
    std::string error;
    for (const char* san : line) {
        moves.push_back(parse_san(b, san, error));
        CHECK(!moves.back().is_null());
        b.make_move(moves.back());
    }
    return link_label(start, start.side_to_move(), moves, l);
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
        const auto all = board_labels(position("4r1k1/8/8/4n3/8/5N2/8/6K1 w - - 0 1"));
        const BoardLabel* l = find(all, BoardLabel::TARGET, "e5");
        CHECK(l); if (l) { CHECK(l->here == "It's attacked by the knight on f3 and protected only by the rook on e8. Without that rook, it's lost."); CHECK(l->good == WHITE); }
        // A pawn protects it: that's a trade, and no target.
        CHECK(!find(board_labels(position("4k3/8/3p4/4n3/8/5N2/8/4K3 w - - 0 1")), BoardLabel::TARGET, "e5"));
        // It hasn't moved yet: a bishop that looks at it only offers a trade.
        CHECK(!find(board_labels(position("r1bqk1nr/pp5p/3b2p1/5p2/2BnpP2/2N5/PPPP2PP/R1BQK1NR w KQkq - 4 10")), BoardLabel::TARGET, "g8"));
        // The queen that attacks it can just be taken.
        CHECK(!find(board_labels(position("r4rk1/4np1p/n1p1p1p1/1p2P3/4P3/pPP2P2/P3N1PP/R2q1RK1 w - - 0 18")), BoardLabel::TARGET, "a1"));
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
    {
        const auto all = board_labels(position("8/B1k5/1p6/8/8/8/8/4K3 w - - 0 1"));
        const BoardLabel* l = find(all, BoardLabel::TRAPPED, "a7");
        CHECK(l && l->here == "It has no safe square to go to, and the king on c7 can attack it from b7.");
        // Nobody can get at it soon: then it's only short of squares.
        CHECK(!find(board_labels(position("8/B7/1p6/8/8/6k1/8/4K3 w - - 0 1")), BoardLabel::TRAPPED, "a7"));
    }
    CHECK(!find(board_labels(position("8/B1k5/8/1p6/8/8/8/4K3 w - - 0 1")), BoardLabel::TRAPPED, "a7"));
    // ---- Pawns, and a piece without a protector ----
    {
        const auto all = board_labels(position("4k3/8/8/3p4/8/7n/P7/3RK3 w - - 0 1"));
        CHECK(find(all, BoardLabel::PASSED_PAWN, "a2")); CHECK(find(all, BoardLabel::LOOSE, "h3")); CHECK(!find(all, BoardLabel::LOOSE, "d1"));
    }

    // ---- Pawns that meet, or could; and rooks that wait ----
    {
        const auto labels = [](const char* fen) { return board_labels(position(fen)); };
        const auto meet = labels("4k3/8/2p5/3p4/4P3/3P4/8/4K3 w - - 0 1");
        const BoardLabel* l = find(meet, BoardLabel::TENSION, "d5");
        CHECK(l); if (l) { CHECK(l->good == WHITE); CHECK(has(l->here, "pawn on e4")); }
        CHECK(find(meet, BoardLabel::TENSION, "e4"));
        CHECK(!find(labels("4k3/8/2p5/3p4/4P3/8/8/4K3 w - - 0 1"), BoardLabel::TENSION, "e4"));  // it would just be lost

        const auto held = labels("4k3/3p1p2/8/4P3/3P4/8/8/4K3 w - - 0 1"), alone = labels("r3k3/3p1p2/8/4P3/8/8/8/4K3 w - - 0 1");
        CHECK((l = find(held, BoardLabel::CRAMPING, "e5"))); if (l) CHECK(l->good == WHITE);
        CHECK((l = find(alone, BoardLabel::OVEREXTENDED, "e5"))); if (l) CHECK(l->good == BLACK);
        CHECK(!find(labels("4k3/3p1p2/8/4P3/8/8/8/4K3 w - - 0 1"), BoardLabel::OVEREXTENDED, "e5"));  // nobody can attack it
        CHECK(!find(held, BoardLabel::OVEREXTENDED, "e5")); CHECK(!find(alone, BoardLabel::CRAMPING, "e5"));
        CHECK(!find(held, BoardLabel::FUTURE_PASSER, "e5"));  // two pawns to stop it, one to help
        CHECK(find(labels("4k3/5p2/8/8/3PP3/8/8/4K3 w - - 0 1"), BoardLabel::FUTURE_PASSER, "e4"));

        const auto chase = labels("4k3/8/8/4n3/8/8/3P1P2/4K3 w - - 0 1");
        CHECK((l = find(chase, BoardLabel::UNSTABLE, "e5"))); if (l) { CHECK(l->good == WHITE); CHECK(l->moves.size() == 1); }
        const auto push = labels("4k3/8/2p5/3p4/8/1P6/2P5/4K3 w - - 0 1");
        CHECK((l = find(push, BoardLabel::PAWN_BREAK, "c2"))); if (l) { CHECK(has(l->here, "On c4 it would attack the pawn on d5")); CHECK(l->moves[0].to() == square_from_string("c4")); }
        CHECK(!find(labels("4k3/8/2p5/3p4/8/8/2P5/4K3 w - - 0 1"), BoardLabel::PAWN_BREAK, "c2"));  // nothing would take back
        const auto wait = labels("4k3/ppp2ppp/8/8/8/8/PPP2PPP/R3K3 w - - 0 1");
        CHECK((l = find(wait, BoardLabel::FREE_FILE, "a1"))); if (l) CHECK(l->moves[0].to() == square_from_string("d1"));

        const auto kings = labels("r1bq1rk1/ppp2ppp/2np1n2/2b1p2Q/2B1P3/2NP1N2/PPP2PPP/R1B2RK1 w - - 0 1");
        CHECK((l = find(kings, BoardLabel::ATTACKER, "h5"))); if (l) CHECK(l->good == WHITE);
        CHECK((l = find(kings, BoardLabel::KINGS_GUARD, "f6"))); if (l) CHECK(l->good == BLACK);
    }
    // ---- Two things at once ----
    {
        // Whoever is to move: the square is there for White.
        for (const char* fen : {"r3k3/pp3ppp/8/1N6/8/8/PP3PPP/4K3 w - - 0 1", "r3k3/pp3ppp/8/1N6/8/8/PP3PPP/4K3 b - - 0 1"}) {
            const BoardStudy s = study(fen);
            const BoardLabel* l = find(s.labels, BoardLabel::FORK_SQUARE, "c7");
            CHECK(l); if (l) { CHECK(l->good == WHITE); CHECK(l->tried); CHECK(has(l->here, "at once")); CHECK(l->squares & square_bb(square_from_string("a8"))); }
        }
        CHECK(!find(study("r7/pp1k1ppp/8/1N6/8/8/PP3PPP/4K3 w - - 0 1").labels, BoardLabel::FORK_SQUARE, "c7"));  // the king guards it
        const BoardStudy s = study("4r3/8/8/4k3/8/8/1P6/R5K1 w - - 0 1");
        const BoardLabel* l = find(s.labels, BoardLabel::LINED_UP, "e5");
        CHECK(l); if (l) { CHECK(has(l->here, "rook on e8")); CHECK(l->moves[0].to() == square_from_string("e1")); }
    }

    // ---- What the plan does about it ----
    {
        const std::string rook = "4k3/8/3p4/8/8/8/8/R3K3 w - - 0 17";
        LabelLink l = link(rook, {"Rd1"}, label(BoardLabel::WEAK_PAWN, "d6", WHITE));
        CHECK(l.kind == LabelLink::ATTACKS); CHECK(l.when == 0); CHECK(l.text == "17. Rd1 attacks it: 1 against 0."); CHECK(l.moves.size() == 1);
        l = link(rook, {"Ke2", "Kd7", "Rd1"}, label(BoardLabel::WEAK_PAWN, "d6", WHITE));
        CHECK(l.when == 1); CHECK(has(l.text, "Then 18. Rd1 attacks it"));
        // Too far away to be told.
        CHECK(link(rook, {"Ke2", "Kd7", "Ke3", "Ke7", "Rd1"}, label(BoardLabel::WEAK_PAWN, "d6", WHITE)).kind == LabelLink::NONE);
        CHECK(link(rook, {"Ke2"}, label(BoardLabel::WEAK_PAWN, "d6", WHITE)).kind == LabelLink::NONE);
        CHECK(link(rook, {"Ke2"}, label(BoardLabel::WEAK_PAWN, "d6", WHITE)).text.empty());
        // Nothing takes it, though it could be taken: that has a reason.
        l = link("4k3/8/3p4/8/8/8/8/3RK3 w - - 0 17", {"Ke2"}, label(BoardLabel::HANGING, "d6", WHITE));
        CHECK(l.kind == LabelLink::WAITS); CHECK(has(l.text, "17. Ke2+ is even better") || has(l.text, "17. Ke2 is even better"));
        // The first step, and then the square.
        l = link("4k3/8/8/8/8/8/8/1N2K3 w - - 0 17", {"Nc3", "Kd7", "Nd5"}, label(BoardLabel::WEAK_SQUARE, "d5", WHITE));
        CHECK(l.kind == LabelLink::GOES); CHECK(l.when == 1); CHECK(l.moves.size() == 2);
        CHECK(l.text == "17. Nc3 is the first step, and then 18. Nd5 puts the knight there.");
        // A move that only works because of the pin.
        l = link("3q1rk1/pp3p2/6p1/8/8/1B4Q1/PP3PPP/6K1 w - - 0 17", {"Qxg6+"}, label(BoardLabel::PINNED, "f7", WHITE));
        CHECK(l.kind == LabelLink::USES); CHECK(has(l.text, "the pawn can't take back"));
        // One's own: saved, brought into play, pushed.
        l = link("4k3/8/8/3p4/4N3/8/8/4K3 w - - 0 17", {"Nc5"}, label(BoardLabel::HANGING, "e4", BLACK));
        CHECK(l.kind == LabelLink::MOVES); CHECK(has(l.text, "gets it away"));
        const Move c4(square_from_string("c2"), square_from_string("c4"));
        const auto breaks = board_labels(position("4k3/8/2p5/3p4/8/1P6/2P5/4K3 w - - 0 17"));
        const BoardLabel* push = find(breaks, BoardLabel::PAWN_BREAK, "c2");
        CHECK(push); if (push) { l = link("4k3/8/2p5/3p4/8/1P6/2P5/4K3 w - - 0 17", {"c4"}, *push); CHECK(l.kind == LabelLink::USES); CHECK(l.text == "17. c4 plays it."); CHECK(l.moves.size() == 1 && l.moves[0].to() == c4.to()); }
        // The piece is gone: what happens on its square later is another story.
        CHECK(link("3rk3/8/8/3n4/8/8/8/R3K3 b - - 0 17", {"Nf4", "Ra5", "Rd5"}, label(BoardLabel::TARGET, "d5", WHITE)).when <= 0);
    }
    // The target of the plan has a label in any case, and it comes first.
    {
        const Board b = position("4k1n1/pp3ppp/8/8/8/2N5/PP3PPP/4K1N1 w - - 0 17");
        std::string error;
        const BoardStudy s = study(b.fen());
        GamePlan plan;
        plan.start = b;
        plan.side = WHITE;
        plan.line = {parse_san(b, "Nd5", error)};
        Theme t;
        t.kind = Theme::SQUARE; t.side = WHITE; t.sure = 0.9; t.title = "Use the weak square d5"; t.because = "No black pawn can guard d5 any more."; t.target = square_bb(square_from_string("d5"));
        plan.themes = {t};
        const PlanStory told = tell_plan(plan, nullptr, &s);
        CHECK(told.labels.size() == told.links.size());
        CHECK(!told.labels.empty() && told.labels[0].kind == BoardLabel::WEAK_SQUARE && told.labels[0].square == square_from_string("d5"));
        CHECK(!told.links.empty() && has(told.links[0].text, "The plan is about this. 17. Nd5 puts the knight there."));
        if (!told.labels.empty()) CHECK(plan_link(plan, told.labels[0]).kind == LabelLink::GOES);
    }

    // ---- It looks free, but it's mate ----
    {
        const std::string fen = "3r2k1/5ppp/8/8/8/8/3P1PPP/4R1K1 b - - 0 1";
        const BoardStudy s = study(fen);
        CHECK(!find(s.labels, BoardLabel::HANGING, "d2"));
        // The same as an idea of Black's.
        const auto a = std::find_if(s.attempts.begin(), s.attempts.end(), [](const Attempt& x) { return x.kind == Attempt::TAKE && !x.works; });
        CHECK(a != s.attempts.end()); if (a != s.attempts.end()) { CHECK(a->idea == "Take the pawn on d2 with the rook"); CHECK(a->loses); CHECK(has(a->why, "White mates")); }
        // With a way out for the king it's just a pawn.
        const BoardStudy free = study("3r2k1/5pp1/7p/8/8/8/3P1PPP/4R1K1 b - - 0 1");
        CHECK(find(free.labels, BoardLabel::HANGING, "d2"));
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
        CHECK(told.labels.size() <= 3); CHECK(told.links.size() == told.labels.size());
        CHECK(!told.sections.empty() && told.sections.back().heading == "Looks good, but fails");
        std::set<int> squares;
        for (const BoardLabel& l : told.labels) CHECK(squares.insert(l.square).second);  // one sign on each
        CHECK(tell_plan(plan, nullptr).labels.empty());
    }

    // ---- The back rank ----
    {
        // heartysoup against Zprinc1104, move 23: three pawns in front of the king, and a rook on the open d-file.
        const Board b = position("4r1k1/p3rppp/2p5/3b4/1P6/P1B1PNP1/5K1P/3RR3 w - - 0 23");
        CHECK(!find(board_labels(b), BoardLabel::BACK_RANK, "g8"));  // but nothing hangs on it yet
        const auto shut = back_rank(b, BLACK);
        CHECK(shut); if (shut) CHECK(wall_text(b, *shut) == "the pawns on f7, g7 and h7 stand in front of it");
        CHECK(!back_rank(b, WHITE));  // that king is out already
        CHECK(!back_rank(position("4r1k1/p3rpp1/2p4p/3b4/1P6/P1B1PNP1/5K1P/3RR3 w - - 0 24"), BLACK));  // h6, and it has a way out
        // A way out that is covered is none.
        const auto covered = back_rank(position("4r1k1/5pp1/7p/8/8/3B4/5PPP/3R2K1 w - - 0 1"), BLACK);
        CHECK(covered); if (covered) CHECK(has(wall_text(position("4r1k1/5pp1/7p/8/8/3B4/5PPP/3R2K1 w - - 0 1"), *covered), "White covers h7"));
        CHECK(!back_rank(position("6k1/5ppp/8/8/8/3B4/5PPP/6K1 w - - 0 1"), BLACK));  // nobody there who could use it

        // The point of 23. Ne5 Rxe5 24. Bxe5 Rxe5 25. e4: the bishop can't leave the d-file.
        const Board tactic = position("6k1/p4ppp/2p5/3br3/1P2P3/P5P1/5K1P/3RR3 b - - 0 25");
        const auto t = tied(tactic, square_from_string("d5"));
        CHECK(t);
        if (t) {
            CHECK(t->shuts && t->backRank && !t->mate);
            const std::string text = tied_text(tactic, *t);
            if (text != "it can't move: it shuts the d-file, and without it **Rd8+** leads to mate on the back rank") { std::printf("FAIL line %d: %s\n", __LINE__, text.c_str()); ++failures; }
        }
        CHECK(!tied(position("6k1/p4pp1/2p4p/3br3/1P2P3/P5P1/5K1P/3RR3 b - - 0 25"), square_from_string("d5")));  // the king has a way out
        CHECK(!tied(tactic, square_from_string("e5")));
        const std::vector<BoardLabel> all = board_labels(tactic);
        const BoardLabel* l = find(all, BoardLabel::BACK_RANK, "g8");
        CHECK(l); if (l) { CHECK(l->good == WHITE); CHECK(has(l->hidden, "the bishop on d5 is stuck")); }
        CHECK(mate_by_checks(position("6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1"), 1).size() == 1);
        CHECK(mate_by_checks(position("4r1k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1"), 2).empty());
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
