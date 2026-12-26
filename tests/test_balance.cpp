// Tests for why somebody is better: the imbalances (imbalance.h), and how they
// are weighed and used (balance_story.h). Prints "all checks passed", or each
// check that failed.
//
// How often the reasons are right is measured by tools/balance_check, not here.

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "balance_story.h"
#include "bitboard.h"
#include "imbalance.h"
#include "movegen.h"
#include "notation.h"
#include "plan_story.h"
#include "setup.h"
#include "../tools/play_out.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
static const Imbalance* find(const Balance& all, Imbalance::Kind kind, Color good) {
    for (const Imbalance& i : all.all) if (i.kind == kind && i.good == good) return &i;
    return nullptr;
}
static std::vector<Move> moves(const Board& start, const std::vector<const char*>& line) {
    Board b = start;
    std::vector<Move> all;
    std::string error;
    for (const char* san : line) {
        all.push_back(parse_san(b, san, error));
        CHECK(!all.back().is_null());
        if (all.back().is_null()) break;
        b.make_move(all.back());
    }
    return all;
}
// What the line does with the imbalance of this kind.
static std::string use(const std::string& fen, const std::vector<const char*>& line, Imbalance::Kind kind, Color good) {
    const Board b = position(fen);
    const Balance all = balance_of(b);
    const Imbalance* i = find(all, kind, good);
    if (!i) { std::printf("no %s in %s\n", imbalance_name(kind), fen.c_str()); ++failures; return ""; }
    return use_of(b, moves(b, line), *i).use;
}
static BalanceStory story(const Board& b, const std::vector<Move>& line, LineScore score) {
    TranspositionTable tt(16);
    BalanceStudent s(b, line, score);
    int looks = 0;
    while (!s.done() && looks < 100) { CHECK(s.progress() < 1); s.answer(plan_lines(look(s.position(), s.nodes(), s.line_count(), tt))); ++looks; }
    CHECK(s.done()); CHECK(s.progress() == 1);
    return s.result();
}
static BalanceStory story(const std::string& fen) {
    const Board b = position(fen);
    TranspositionTable tt(16);
    const auto best = plan_lines(look(b, 500000, 1, tt));
    CHECK(!best.empty());
    return best.empty() ? BalanceStory() : story(b, best[0].moves, best[0].score);
}
// The same position with the colors changed.
static std::string flipped(const Board& b) {
    Setup from = setup_of(b), to = from;
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece p = from.squares[s ^ 56];
        to.squares[s] = p == NO_PIECE ? NO_PIECE : make_piece(opposite(color_of(p)), type_of(p));
    }
    to.sideToMove = opposite(from.sideToMove);
    to.castling = 0;
    to.epSquare = NO_SQUARE;
    return setup_fen(to);
}
static std::string swapped(std::string text) {
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (text.compare(at, 5, "White") == 0) text.replace(at, 5, "Black");
        else if (text.compare(at, 5, "Black") == 0) text.replace(at, 5, "White");
    }
    return text;
}

int main() {
    init_attack_tables();

    // ---- Nothing to tell ----
    {
        const Balance start = balance_of(position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"));
        CHECK(start.all.empty()); CHECK(start.sum > 0 && start.sum < 40);  // only the first move
    }

    // ---- Who has what ----
    {
        const Balance pair = balance_of(position("r3k1n1/ppp2ppp/2n5/8/8/8/PPP2PPP/R1B1KB2 w - - 0 15"));
        const Imbalance* i = find(pair, Imbalance::BISHOP_PAIR, WHITE);
        CHECK(i && i->name == "White's two bishops" && i->many && i->detail == "Black has none" && i->worth > 5);
        CHECK(!find(pair, Imbalance::LONE_BISHOP, WHITE));  // that's in it already
        CHECK(!find(pair, Imbalance::MATERIAL, WHITE) && !find(pair, Imbalance::MATERIAL, BLACK));
        const Balance exchange = balance_of(position("4k3/ppp2ppp/2n5/8/8/8/PPP2PPP/4K2R w - - 0 15"));
        i = find(exchange, Imbalance::MATERIAL, WHITE);
        CHECK(i && i->name == "White's rook for a knight" && !i->many && i->worth > 60);
        i = find(balance_of(position("4k3/pppp1ppp/8/8/8/8/PPP2PPP/4K3 w - - 0 15")), Imbalance::MATERIAL, BLACK) ? &exchange.all[0] : nullptr;
        CHECK(i);
        const Balance pawn = balance_of(position("4k3/pppp1ppp/8/8/8/8/PPP2PPP/4K3 w - - 0 15"));
        i = find(pawn, Imbalance::MATERIAL, BLACK);
        CHECK(i && i->name == "Black's extra pawn"); CHECK(pawn.sum < 0);
        const Balance piece = balance_of(position("4k3/pppp1ppp/8/8/8/5N2/PPP2PPP/4K3 w - - 0 15"));
        i = find(piece, Imbalance::MATERIAL, WHITE);
        CHECK(i && i->name == "White's extra knight (for a pawn)");
        const Balance rooks = balance_of(position("r4rk1/ppp1pppp/8/8/8/8/PPP1PPPP/2KR3R w - - 0 15"));
        i = find(rooks, Imbalance::BETTER_ROOKS, WHITE);
        CHECK(i && i->name == "White's better rooks" && has(i->detail, "the rook on d1 has the open d-file"));
        const Balance weak = balance_of(position("3r2k1/5ppp/3p4/8/8/8/5PPP/3R2K1 w - - 0 20"));
        CHECK(!weak.all.empty());
        const Balance king = balance_of(position("r2q1rk1/pp3p1p/8/8/8/8/PP3PPP/R2Q1RK1 w - - 0 20"));
        i = find(king, Imbalance::KING, WHITE);
        CHECK(i && i->name == "Black's unsafe king" && has(i->detail, "no pawn covers it on the g-file"));
        const Balance lone = balance_of(position("r2qk1nr/p1p2p1p/1p1p2p1/8/8/8/PPP2PPP/R1BQK2R w - - 0 20"));
        i = find(lone, Imbalance::LONE_BISHOP, WHITE);
        CHECK(i && i->name == "White's dark-squared bishop" && (i->color & square_bb(square_from_string("f6"))) && !(i->color & square_bb(square_from_string("e6"))));
    }

    // ---- What the plan does with it ----
    {
        const std::string rooks = "r4rk1/ppp1pppp/8/8/8/8/PPP1PPPP/2KR3R w - - 0 15";
        CHECK(use(rooks, {"Rd7"}, Imbalance::BETTER_ROOKS, WHITE) == "15. Rd7 brings the rook in");
        CHECK(use(rooks, {"h3", "h6", "Rd7"}, Imbalance::BETTER_ROOKS, WHITE) == "then 16. Rd7 brings the rook in");
        CHECK(use(rooks, {"h3", "h6", "g3", "g6", "Rd7"}, Imbalance::BETTER_ROOKS, WHITE).empty());  // too far off
        CHECK(use(rooks, {"h3", "Rad8"}, Imbalance::BETTER_ROOKS, WHITE).empty());
        CHECK(use("r4rk1/ppp1pppp/8/8/8/8/PPP1PPPP/2KR3R b - - 0 15", {"Rad8"}, Imbalance::BETTER_ROOKS, WHITE) == "15... Rad8 puts a rook against it on the d-file");
        const std::string king = "r2q1rk1/pp3p1p/8/8/8/8/PP3PPP/R2Q1RK1 w - - 0 20";
        CHECK(use(king, {"Qg4+"}, Imbalance::KING, WHITE) == "20. Qg4+ gives check");
        CHECK(use("r2q1rk1/pp3p1p/8/8/8/8/PP3PPP/R2Q1RK1 b - - 0 20", {"Qxd1", "Rfxd1"}, Imbalance::KING, WHITE) == "20... Qxd1 trades the queens, and the danger is gone");
        CHECK(use("4k3/pp3ppp/2n5/8/8/2N5/PPP2PPP/4K3 w - - 0 15", {"Nd5"}, Imbalance::MATERIAL, WHITE).empty());
        CHECK(use("4k3/1p3ppp/2n5/3N4/8/P7/1PP2PPP/4K3 w - - 0 15", {"Nb4", "Nxb4"}, Imbalance::MATERIAL, WHITE) .rfind("15. Nb4 offers to trade pieces", 0) == 0);
        // The dark squares, and the bishop that nobody can oppose there.
        const std::string dark = "rq2k2r/p1p2p1p/1p1p2p1/8/8/2N5/PPP2PPP/R1BQK1R1 w - - 0 20";
        CHECK(use(dark, {"Ne4", "h6", "Nf6+"}, Imbalance::LONE_BISHOP, WHITE) == "then 21. Nf6+ puts the knight on a dark square, where no bishop can chase it");
    }

    // ---- Without it ----
    {
        const Board b = position("r4rk1/ppp1pppp/8/8/8/8/PPP1PPPP/2KR3R w - - 0 15");
        const Balance all = balance_of(b);
        const std::vector<Board> gone = without(b, *find(all, Imbalance::BETTER_ROOKS, WHITE));
        CHECK(gone.size() == 1 && !gone[0].pieces(ROOK) && std::popcount(gone[0].occupied()) == std::popcount(b.occupied()) - 4);
        // Not if one side has more of them: that would change the material.
        const Board more = position("5rk1/ppp1pppp/8/8/8/8/PPP1PPPP/2KR3R w - - 0 15");
        for (const Imbalance& i : balance_of(more).all) if (i.kind == Imbalance::BETTER_ROOKS) CHECK(without(more, i).empty());
    }

    // ---- The verdict ----
    {
        const BalanceStory s = story("4k3/pppp1ppp/8/8/8/5N2/PPP2PPP/4K3 w - - 0 15");
        CHECK(has(s.verdict, "White is winning") && has(s.verdict, "White's extra knight (for a pawn)")); CHECK(s.explained); CHECK(s.counted.empty());
        CHECK(!s.reasons.empty() && s.reasons[0].what.kind == Imbalance::MATERIAL);
        const BalanceStory even = story("4k3/ppp2ppp/8/8/8/8/PPP2PPP/4K3 w - - 0 15");
        CHECK(has(even.verdict, "equal"));
        // In the middle of an exchange: what counts is what's there afterwards.
        const Board taking = position("4k3/ppp2ppp/2p5/3n4/4P3/8/PPP2PPP/4K3 w - - 0 15");
        const BalanceStory after = story(taking, moves(taking, {"exd5", "cxd5", "Kd2", "Kd7"}), {120, 0});
        CHECK(after.first.size() == 2); CHECK(after.counted == "after 15. exd5 cxd5");
        // A mate needs no other reason, and a game that is over none at all.
        const Board mate = position("6k1/5ppp/8/8/8/8/5PPP/4R1K1 w - - 0 1");
        CHECK(story(mate, moves(mate, {"Re8#"}), {0, 1}).verdict.empty());
        CHECK(BalanceStudent(position("R5k1/5ppp/8/8/8/8/8/6K1 b - - 0 1"), {}, {}).done());
    }

    // ---- In the plan: rows, and shorter if it doesn't fit ----
    {
        const Board b = position("r4rk1/ppp1pppp/8/8/8/8/PPP1PPPP/2KR3R w - - 0 15");
        GamePlan plan;
        plan.start = b;
        plan.side = WHITE;
        plan.line = moves(b, {"Rd7", "Rac8"});
        plan.score = {60, 0};
        const Balance all = balance_of(b);
        BalanceStory why;
        why.verdict = "White is a little better because of White's better rooks.";
        why.reasons = {use_of(b, plan.line, *find(all, Imbalance::BETTER_ROOKS, WHITE))};
        PlanStory told = tell_plan(plan, nullptr, nullptr, &why);
        CHECK(told.score == why.verdict); CHECK(told.assets.size() == 1);
        CHECK(!told.assets.empty() && told.assets[0].answer && told.assets[0].good && told.assets[0].text == "15. Rd7 brings the rook in.");
        why.reasons[0].because = "without the rooks, 15. Rd7 wouldn't be good";
        told = tell_plan(plan, nullptr, nullptr, &why);
        CHECK(!told.assets.empty() && told.assets[0].text == "15. Rd7 brings the rook in: without the rooks, 15. Rd7 wouldn't be good.");
        why.reasons[0].use.clear();
        told = tell_plan(plan, nullptr, nullptr, &why);
        CHECK(!told.assets.empty() && told.assets[0].text == "15. Rd7 works because of that: without the rooks, it wouldn't be good.");
        CHECK(tell_plan(plan, nullptr).assets.empty()); CHECK(tell_plan(plan, nullptr).score == "White is a little better.");
        int steps = 0;
        while (shorten(told) && steps < 50) ++steps;
        CHECK(steps < 50); CHECK(told.labels.size() == told.links.size()); CHECK(!told.title.empty());
    }

    // ---- Any position: the same for both colors, and everything has its words ----
    std::mt19937 random(5);
    int positions = 0;
    for (int game = 0; game < 300; ++game) {
        Board b = position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        for (int ply = 0; ply < 80 && !over(b); ++ply) {
            MoveList legal;
            generate_legal_moves(b, legal);
            b.make_move(*(legal.begin() + random() % legal.size()));
            if (ply % 7 || b.in_check()) continue;
            ++positions;
            Setup plain = setup_of(b);
            plain.castling = 0, plain.epSquare = NO_SQUARE;
            const Board one = position(setup_fen(plain)), other = position(flipped(b));
            const Balance x = balance_of(one), y = balance_of(other);
            CHECK(std::abs(x.sum + y.sum) < 1e-6);
            CHECK(x.all.size() == y.all.size());
            for (const Imbalance& i : x.all) {
                CHECK(i.worth >= 1); CHECK(!i.name.empty() && (has(i.name, "White's ") || has(i.name, "Black's "))); CHECK(*imbalance_name(i.kind) && *imbalance_advice(i.kind));
                const Imbalance* same = find(y, i.kind, opposite(i.good));
                CHECK(same && std::abs(same->worth - i.worth) < 1e-6 && same->many == i.many);
                for (const Board& o : without(one, i)) { CHECK(!o.in_check()); CHECK(o.side_to_move() == one.side_to_move()); }
            }
            CHECK(swapped(swapped("White and Black")) == "White and Black");
        }
    }
    std::printf("%d positions both ways\n", positions);

    if (failures == 0) { std::printf("all checks passed\n"); return 0; }
    std::printf("%d FAILURES\n", failures);
    return 1;
}
