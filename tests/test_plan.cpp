// Tests for the game plan (plan.h): each kind of idea on a small position
// made for it, together with a line that comes close but isn't one; where a
// line is cut; and the builder, step by step. Prints "all checks passed", or
// each check that failed.
//
// How often the ideas are right in real positions is measured by
// tools/plan_check, not here.

#include <atomic>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "movegen.h"
#include "notation.h"
#include "plan.h"
#include "search.h"
#include "tt.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(text, expected) do { const std::string got_ = (text); if (got_ != (expected)) { \
    std::printf("FAIL line %d:\n  got      %s\n  expected %s\n", __LINE__, got_.c_str(), std::string(expected).c_str()); ++failures; } } while (0)

static Board position(const char* fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen); ++failures; }
    return b;
}

static std::vector<Move> moves(const Board& start, const char* text) {
    std::vector<Move> line;
    Board b = start;
    std::istringstream in(text);
    std::string word;
    while (in >> word) {
        std::string error;
        const Move m = parse_san(b, word, error);
        if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", word.c_str(), b.fen().c_str()); ++failures; break; }
        line.push_back(m);
        b.make_move(m);
    }
    return line;
}

// What the idea of this kind says in the line; "" if there is none.
static std::string idea(const char* fen, const char* line, IdeaKind kind) {
    const Board start = position(fen);
    for (const Idea& i : find_ideas(start, moves(start, line)))
        if (i.kind == kind) return i.text;
    return "";
}

int main() {
    init_attack_tables();
    using K = IdeaKind;

    // ---- Each idea, and something close to it ----
    const char* italian = "r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3";
    CHECK_TEXT(idea(italian, "Nf6 d3 Bc5 O-O O-O", K::DEVELOP), "Get your pieces into the game: 3... Nf6 and 4... Bc5.");
    CHECK_TEXT(idea(italian, "Nf6 d3 Bc5 O-O O-O", K::CASTLE), "Bring the king to safety by castling: 5... O-O.");
    CHECK_TEXT(idea(italian, "h6 O-O a6", K::CASTLE), "");  // the other side's castling is not our plan

    // A rook to the open file; not one that was there already.
    const char* open = "3r2k1/pp3ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 20";
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 20", "Rd1 Kf8", K::OPEN_FILE), "Put a rook on the open d-file: 20. Rd1.");
    CHECK_TEXT(idea(open, "Rc1 h6 Rc7 b6", K::OPEN_FILE), "Put a rook on the open c-file: 20. Rc1.");
    CHECK_TEXT(idea(open, "Rc1 h6 Rc7 b6", K::SEVENTH_RANK), "Get the rook to the seventh rank, behind the pawns: 21. Rc7.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/8/PP3PPP/3R2K1 w - - 0 20", "Rd2 Kf8", K::OPEN_FILE), "");
    CHECK_TEXT(idea("6k1/pp1p1ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 20", "Rd1 Kf8", K::OPEN_FILE),
               "Put a rook on the half-open d-file, against the pawn on d7: 20. Rd1.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/3P4/PP3PPP/R5K1 w - - 0 20", "Rd1 Kf8", K::OPEN_FILE), "");  // its own pawn is in the way

    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/8/PP3PPP/R2R2K1 w - - 0 20", "Rd2 h6 Rad1 Kf8", K::OPEN_FILE), "Double up on the open d-file: 21. Rad1.");
    // Traded off there: that was the point. Just passing by isn't.
    CHECK_TEXT(idea("3r2k1/pp3ppp/8/8/8/8/PP3PPP/R4RK1 w - - 0 20", "Rfd1 h6 Rxd8+ Kh7 h3", K::OPEN_FILE), "Put a rook on the open d-file: 20. Rfd1.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/P7/1P3PPP/R5K1 w - - 0 20", "Rd1 Kf8 Ra1 Ke7", K::OPEN_FILE), "");

    // A bishop that sees more; one that doesn't.
    CHECK_TEXT(idea("6k1/p4ppp/8/8/8/3P4/PP2BPPP/6K1 w - - 0 20", "Bf3 Kf8", K::DIAGONAL),
               "Give the bishop on e2 an open diagonal (5 squares to go to now, 9 then): 20. Bf3.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/3P4/PP2BPPP/6K1 w - - 0 20", "Bf1 Kf8", K::DIAGONAL), "");

    // A knight in the center, and one a pawn can take there.
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/5N2/PP3PPP/6K1 w - - 0 20", "Nd4 Kf8", K::KNIGHT_CENTER), "Bring the knight to the center, to d4: 20. Nd4.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/4p3/8/5N2/PP3PPP/6K1 w - - 0 20", "Nd4 Kf8", K::KNIGHT_CENTER), "");

    // An outpost: a pawn protects the knight, and no pawn can ever chase it.
    CHECK_TEXT(idea("6k1/pp3ppp/3p4/8/4P3/2N5/PP3PPP/6K1 w - - 0 20", "Nd5 Kf8", K::OUTPOST),
               "Put the knight on d5, where no pawn can chase it away: 20. Nd5.");
    CHECK_TEXT(idea("6k1/ppp2ppp/3p4/8/4P3/2N5/PP3PPP/6K1 w - - 0 20", "Nd5 Kf8", K::OUTPOST), "");  // ...c6 can
    CHECK_TEXT(idea("6k1/pp3ppp/3p4/8/8/2N5/PP3PPP/6K1 w - - 0 20", "Nd5 Kf8", K::OUTPOST), "");    // no pawn protects it

    // Passed pawns.
    CHECK_TEXT(idea("6k1/5ppp/8/3P4/8/8/5PPP/6K1 w - - 0 30", "d6 Kf8 d7", K::PUSH_PASSED), "Push the passed pawn on d5: 30. d6 and 31. d7.");
    CHECK_TEXT(idea("6k1/4pppp/8/3P4/8/8/5PPP/6K1 w - - 0 30", "d6 exd6", K::PUSH_PASSED), "");
    CHECK_TEXT(idea("6k1/2p2ppp/8/1P1P4/8/8/5PPP/6K1 w - - 0 30", "d6 cxd6 b6", K::MAKE_PASSED), "Get a passed pawn on the b-file: 31. b6.");
    CHECK_TEXT(idea("6k1/5ppp/2n5/8/3P4/8/5PPP/6K1 b - - 0 30", "Ne7 Kf1 Nd5", K::STOP_PASSED),
               "Block the passed pawn on d4 with the knight: 31... Nd5.");

    // A weak pawn: isolated, or backward. Not one that a neighbour can protect.
    CHECK_TEXT(idea("6k1/pp3ppp/8/3p4/8/8/PPP2PPP/R5K1 w - - 0 20", "Rd1 Kf8", K::TARGET_PAWN),
               "Go after the weak pawn on d5 (no pawn can protect it): 20. Rd1.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/3p4/8/8/PPP2PPP/3R2K1 w - - 0 20", "Rxd5 Kf8", K::TARGET_PAWN),
               "Win the weak pawn on d5 (no pawn can protect it): 20. Rxd5.");
    CHECK_TEXT(idea("6k1/pp2pppp/8/3p4/8/8/PPP2PPP/R5K1 w - - 0 20", "Rd1 Kf8", K::TARGET_PAWN), "");

    // Pawns.
    CHECK_TEXT(idea("6k1/pp3ppp/8/3p4/8/8/PPP2PPP/6K1 w - - 0 20", "c4 Kf8", K::PAWN_BREAK), "Challenge the pawn on d5 with the c-pawn: 20. c4.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/8/8/8/PPP2PPP/6K1 w - - 0 20", "c4 Kf8", K::PAWN_BREAK), "");
    CHECK_TEXT(idea("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", "d4 Nf6 c4 e6", K::CENTER), "Take space in the center: 1. d4.");
    CHECK_TEXT(idea("6k1/5ppp/p1p5/8/8/8/PP3PPP/6K1 w - - 0 20", "a4 Kf8 b4 Ke7", K::WING_PAWNS), "Gain space on the queenside: 20. a4 and 21. b4.");
    CHECK_TEXT(idea("6k1/5ppp/p1p5/8/8/8/PP3PPP/6K1 w - - 0 20", "h3 Kf8 g3 Ke7", K::WING_PAWNS), "");  // only small steps

    // Trades, when ahead; and a trade of queens.
    CHECK_TEXT(idea("3q2k1/5ppp/8/8/8/8/5PPP/3QR1K1 w - - 0 20", "Qxd8#", K::TRADE_QUEENS), "");  // a mate, not a trade
    CHECK_TEXT(idea("3qr1k1/5ppp/8/8/8/8/5PPP/3QR1K1 w - - 0 20", "Qxd8 Rxd8", K::TRADE_QUEENS), "Trade queens: 20. Qxd8.");
    CHECK_TEXT(idea("6k1/r4ppp/8/8/8/8/R4PPP/1N4K1 w - - 0 20", "Rxa7", K::TRADE_PIECES), "");    // won a rook
    CHECK_TEXT(idea("2r3k1/r4ppp/8/8/8/8/R4PPP/R1B3K1 w - - 0 20", "Rxa7 Rxc1+ Rxc1", K::WIN_MATERIAL), "Win material: 20. Rxa7 and 21. Rxc1.");

    // The endgame: the king comes along.
    CHECK_TEXT(idea("6k1/5ppp/8/8/8/8/5PPP/6K1 w - - 0 40", "Kf1 Kf8 Ke2 Ke7 Kd3", K::ACTIVE_KING),
               "Bring the king into the game, towards d3: 40. Kf1, 41. Ke2 and 42. Kd3.");
    CHECK_TEXT(idea("6k1/5ppp/8/8/8/8/5PPP/6K1 w - - 0 40", "Kh1 Kf8 Kg1", K::ACTIVE_KING), "");

    // ---- The same idea ----
    {
        const Board b = position("6k1/pp3ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 20");
        const auto one = find_ideas(b, moves(b, "Rd1 Kf8")), other = find_ideas(b, moves(b, "Kf1 Kf8 Rd1 h6")), third = find_ideas(b, moves(b, "Rc1 Kf8"));
        CHECK(!one.empty() && !other.empty() && !third.empty());
        CHECK(same_idea(one[0], other[0]));   // the same file, a move later
        CHECK(!same_idea(one[0], third[0]));  // another file
    }

    // ---- Where a line is cut ----
    {
        const Board b = position("3r1rk1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 20");
        CHECK(to_quiet_end(b, moves(b, "g3 g6 Rxd8")).size() == 2);  // the rook can still be taken back
        CHECK(to_quiet_end(b, moves(b, "Rxd8 Rxd8")).size() == 2);
        CHECK(to_quiet_end(b, moves(b, "Rxd8")).size() == 1);        // never quiet: all of it
        Board taken = b, back = b;
        for (Move m : moves(b, "Rxd8")) taken.make_move(m);
        for (Move m : moves(b, "Rxd8 Rxd8")) back.make_move(m);
        CHECK(!is_quiet(taken) && is_quiet(back));
    }

    // ---- Weak squares ----
    // Black's pawns have gone past d5. A pawn protects the knight there: an
    // outpost. Without the pawn it's a weak square; with a pawn on c7, none.
    CHECK_TEXT(idea("6k1/pp3ppp/3p4/2p1p3/4P3/2N5/PP3PPP/6K1 w - - 0 20", "Nd5 Kf8", K::OUTPOST), "Put the knight on d5, where no pawn can chase it away: 20. Nd5.");
    const char* hole = "6k1/pp3ppp/3p4/2p1p3/8/2N5/PP3PPP/6K1 w - - 0 20";
    CHECK_TEXT(idea(hole, "Nd5 Kf8", K::WEAK_SQUARE), "Settle the knight on d5, a weak square that no pawn can ever guard: 20. Nd5.");
    CHECK_TEXT(idea(hole, "Nd5 Kf8", K::KNIGHT_CENTER), "");  // said once
    CHECK_TEXT(idea("6k1/ppp2ppp/3p4/4p3/8/2N5/PP3PPP/6K1 w - - 0 20", "Nd5 Kf8", K::WEAK_SQUARE), "");
    CHECK_TEXT(idea(hole, "Nd5 Kf8 Nc3 Ke8", K::WEAK_SQUARE), "");  // it doesn't stay
    CHECK_TEXT(idea("6k1/pp3ppp/8/3p4/8/4PN2/PP3PPP/6K1 w - - 0 20", "Nd4 Kf8", K::OUTPOST), "Put the knight on d4, where no pawn can chase it away: 20. Nd4.");
    CHECK_TEXT(idea("6k1/pp3ppp/8/3p4/8/5NP1/PP2PP1P/6K1 w - - 0 20", "Nd4 Kf8", K::WEAK_SQUARE), "Settle the knight on d4, in front of the weak pawn on d5: 20. Nd4.");
    // Taking a piece there is something else.
    CHECK_TEXT(idea("6k1/pp3ppp/3p4/2pnp3/8/2N5/PP3PPP/6K1 w - - 0 20", "Nxd5 Kf8", K::WEAK_SQUARE), "");

    // Into their camp, and out again.
    CHECK_TEXT(idea("7k/p4ppp/8/8/8/8/P4PPP/2Q3K1 w - - 0 20", "Qc6 g6", K::INVADE), "Get the queen into Black's camp, to c6: 20. Qc6.");
    CHECK_TEXT(idea("7k/p4ppp/8/8/8/8/P4PPP/2Q3K1 w - - 0 20", "Qc6 g6 Qc1 h6", K::INVADE), "");

    // The bishop that guards the dark squares; but not when there's another
    // reason to take it: taking back.
    const char* guard = "r3rbk1/pp3p1p/4p1p1/3pP3/3P4/4B3/PP3PPP/R3R1K1 w - - 0 20";
    CHECK_TEXT(idea(guard, "Bh6 Rec8 Bxf8 Kxf8", K::TRADE_GUARD), "Trade off the bishop that guards the dark squares: d6 and f6 are weak: 21. Bxf8.");
    CHECK_TEXT(idea("r3rbk1/pp3p1p/4p1p1/3p4/3PP3/8/PP1B1PPP/R3R1K1 b - - 0 20", "Bb4 Bxb4 a5", K::TRADE_GUARD), "");  // that's White's trade

    // One's own weak pawn: gone, or looked after.
    const char* mine = "3r2k1/pp3ppp/3p4/2p1p3/2P1P3/8/PP1R1PPP/6K1 b - - 0 20";
    CHECK_TEXT(idea("3r2k1/pp3ppp/3p4/2p1p3/4P3/8/PP3PPP/6K1 b - - 0 20", "d5 exd5 Rxd5", K::FIX_PAWN), "Get rid of your weak pawn on d6 (it's backward), by trading it: 20... d5.");
    CHECK_TEXT(idea("r5k1/pp3ppp/3p4/2p1p3/2P1P3/8/PP3PPP/3R2K1 b - - 0 20", "Rd8 f3 Kf8", K::GUARD_PAWN), "Protect your weak pawn on d6 (it's backward): 20... Rd8.");
    CHECK_TEXT(idea(mine, "Kf8 f3 Ke7", K::FIX_PAWN), "");

    // A hole that comes with a pawn move, and that a knight looks at. On the
    // other side of the board it isn't worth a word.
    CHECK_TEXT(idea("r2qr1k1/pp3ppp/2pp4/4p3/4P3/2N5/PP3PPP/R2QR1K1 w - - 0 20", "f3 c5 Kf2 h6", K::MAKE_HOLE), "Leave Black with a weak square on d5, for your pieces to use.");
    CHECK_TEXT(idea("r2qr1k1/pp3ppp/2pp4/4p3/4P3/6N1/PP3PPP/R2QR1K1 w - - 0 20", "f3 c5 Kf2 h6", K::MAKE_HOLE), "");

    // ---- Weak points: which of them matter ----
    {
        const Board b = position("6k1/pp3ppp/3p4/2p1p3/4P3/2N5/PP3PPP/6K1 w - - 0 20");
        PlanLines lines;
        lines.expected = {{LineScore{50, 0}, moves(b, "Nd5 Kf8 Kf1 Ke8")}};
        lines.played = {moves(b, "Nd5 h6 Kf1"), moves(b, "Nd5 g6 g4 Kf8 h4"), moves(b, "Nd5 Kf8 g3")};
        std::vector<Weakness> found = find_weaknesses(b, lines, WHITE);
        CHECK(found.size() == 2);
        CHECK(!found[0].pawn && found[0].square == D5 && found[0].owner == BLACK && found[0].weight >= WEAKNESS_LIKELY);
        CHECK_TEXT(found[0].text, "Black's weak square d5: no pawn can guard it, so your knight can settle there.");
        CHECK(found[1].pawn && found[1].square == D6 && found[1].weight < WEAKNESS_LIKELY);
        CHECK_TEXT(found[1].text, "Black's pawn on d6 is backward: no pawn can protect it, and it can't safely move on.");
        CHECK_TEXT(find_weaknesses(b, lines, BLACK)[0].text, "Your weak square d5: no pawn can guard it, so White's knight can settle there.");
        // If no line goes there, only the pawn is left: that's a fact.
        lines.expected[0].moves = moves(b, "Kf1 h6");
        for (auto& line : lines.played) line = moves(b, "Kf1 h6");
        found = find_weaknesses(b, lines, WHITE);
        CHECK(found.size() == 1 && found[0].pawn);
    }

    // ---- Choosing: what more lines show is surer, and comes first ----
    {
        const Board b = position("6k1/pp3ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 20");
        PlanLines lines;
        lines.expected = {{LineScore{50, 0}, moves(b, "Rd1 Kf8 Kf1")}};
        lines.played = {moves(b, "Rd1 h6 Kf1"), moves(b, "Rd1 g6 g4 Kf8 h4"), moves(b, "Rd1 Kf8 g3")};
        const std::vector<Idea> ideas = choose_ideas(b, lines);
        CHECK(ideas.size() >= 2 && ideas[0].kind == K::OPEN_FILE);
        for (std::size_t i = 1; i < ideas.size(); ++i) CHECK(ideas[i].weight <= ideas[i - 1].weight);
        CHECK(ideas[0].weight >= IDEA_LIKELY);
        CHECK_TEXT(ideas[0].text, "Put a rook on the open d-file: 20. Rd1.");
        lines.played[0] = moves(b, "Kf1 h6 g3");  // now the rook moves only in lines that aren't shown: no numbers
        CHECK_TEXT(choose_ideas(b, lines)[0].text, "Put a rook on the open d-file: Rd1.");
        for (const Idea& i : ideas) if (i.kind == K::WING_PAWNS) CHECK(i.weight < IDEA_POSSIBLE);  // in one line of four
    }

    // ---- The builder, with a real (but quick) engine ----
    const auto build = [](const Board& b, Color side) {
        TranspositionTable tt(4);
        PlanBuilder p(b, side);
        double before = -1;
        for (int looks = 0; !p.done(); ++looks) {
            CHECK(looks < 200);
            CHECK(p.progress() >= before && p.progress() <= 1);
            before = p.progress();
            SearchLimits limits;
            limits.nodes = std::uint64_t(p.nodes()) / 50;
            SearchOptions options;
            options.multiPv = p.line_count();
            std::atomic<bool> stop{false};
            SearchReport last{};
            search(p.position(), limits, options, tt, stop, [&](const SearchReport& r) { last = r; });
            auto score = [](int v) { return is_mate_score(v) ? LineScore{0, mate_in_moves(v)} : LineScore{v, 0}; };
            std::vector<PlanLine> lines = {{score(last.score), last.pv}};
            for (const SearchLine& l : last.others) lines.push_back({score(l.score), l.pv});
            p.answer(lines);
        }
        return p.plan();
    };
    {
        // White can fork the king and the queen.
        const Board b = position("3q2k1/5ppp/8/8/3N4/8/5PPP/4R1K1 w - - 0 20");
        const GamePlan plan = build(b, WHITE);
        CHECK(!plan.over && plan.side == WHITE && plan.reply.is_null() && plan.start.fen() == b.fen());
        CHECK(!plan.line.empty());
        // For Black it's the plan after White's move.
        const GamePlan black = build(b, BLACK);
        CHECK(!black.over && !black.reply.is_null() && black.start.side_to_move() == BLACK && !black.replyText.empty());
    }
    {
        // Black to move threatens mate on the back rank; it's White's turn.
        const Board b = position("3r2k1/5ppp/8/8/8/8/R4PPP/6K1 w - - 0 20");
        const GamePlan plan = build(b, WHITE);
        CHECK_TEXT(plan.threat.sentence("Black"), "Black mates with 20... Rd1# (a back-rank mate).");
        CHECK(plan.threatLine.size() == 1);
    }
    {
        // A mate in one is the plan.
        const Board b = position("6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 20");
        const GamePlan plan = build(b, WHITE);
        CHECK(plan.tactic.mateIn == 1); CHECK(plan.score.mateIn == 1);
        CHECK_TEXT(plan_headline(plan), "White has a forced mate in 1.");
        CHECK(plan.threat.empty());
        // And for the one who gets mated there's nothing left to plan.
        CHECK(build(b, BLACK).over);
    }
    CHECK(build(position("6k1/8/8/8/8/8/8/6K1 w - - 0 1"), WHITE).over);  // a dead draw
    CHECK(!build(position("4k3/8/8/8/8/8/4r3/R3K3 w - - 0 1"), WHITE).over);  // in check: no passing, still a plan

    if (failures == 0) std::printf("all checks passed\n");
    else std::printf("%d FAILURES\n", failures);
    return failures != 0;
}
