// Tests for what lies behind the next move: why this way (ways.h), wishes
// (dream.h) and how both are told (vision.h). Prints "all checks passed", or
// each check that failed.
//
// How often they are right is measured by tools/ways_check and
// tools/dream_check, not here.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "clues.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "vision.h"
#include "../tools/play_out.h"

static std::atomic<int> failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define SAME(a, b) do { const std::string x = (a), y = (b); if (x != y) { std::printf("FAIL line %d: \"%s\" instead of \"%s\"\n", __LINE__, x.c_str(), y.c_str()); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
static std::vector<Move> moves_of(Board b, const std::vector<const char*>& names) {
    std::vector<Move> all;
    std::string error;
    for (const char* n : names) { all.push_back(parse_san(b, n, error)); CHECK(!all.back().is_null()); b.make_move(all.back()); }
    return all;
}
template <class Q>
static void run(Q& q, int part = 1) {
    TranspositionTable tt(64);
    int looks = 0;
    double last = 0;
    while (!q.done() && ++looks < 5000) {
        if constexpr (requires { q.progress(); }) { CHECK(q.progress() >= last - 1e-9 && q.progress() <= 1); last = q.progress(); }
        q.answer(plan_lines(look(q.position(), std::max(300, q.nodes() / part), q.line_count(), tt)));
    }
    CHECK(q.done());
}
static Dream wish(Dream::Kind kind, PieceType piece, Square from, Square to, int before, int after, double gain) {
    Dream d;
    d.kind = kind, d.piece = piece, d.from = from, d.to = to, d.before = before, d.after = after, d.gain = gain, d.reached = true, d.steps = kind == Dream::TRADE ? 1 : 2, d.special = gain;
    return d;
}

// Dreams with an engine that only cares about the rook on h1: at first sight it
// looks great on f1 next to its king, but going there at once looks bad, and
// castling is always best. So it's followed while the king castles.
static bool dream_of_castling(const Board& start, const std::vector<Move>& line) {
    Dreamer d(start, line);
    bool castled = false;
    for (int looks = 0; !d.done() && looks < 4000; ++looks) {
        const Board& b = d.position();
        MoveList legal;
        generate_legal_moves(b, legal);
        PlanLine best;
        for (Move m : legal) if (best.moves.empty() || m.flag() == KING_CASTLE) best.moves = {m};
        const bool there = b.piece_on(F1) == W_ROOK && b.piece_on(E1) == W_KING;
        const int white = there ? (d.nodes() == Dreamer::PLAY ? -100 : 100) : 0;
        best.score = {b.side_to_move() == WHITE ? white : -white, 0};
        castled = castled || b.piece_on(G1) == W_KING;
        d.answer({best});
    }
    CHECK(d.done()); CHECK(castled);
    return std::any_of(d.result().begin(), d.result().end(), [](const Dream& w) { return w.from == H1 && w.to == F1 && w.reached; });
}

int main() {
    init_attack_tables();

    // ---- A rook that is followed while the king castles ----
    {
        const Board b = position("r4rk1/p5pp/1pp1p3/2n1N3/1B6/P3P3/5PPP/3RK2R w K - 0 19");
        CHECK(dream_of_castling(b, moves_of(b, {"Nxc6", "Rf7", "O-O", "Ne4"})));  // castling brings it there, too
        CHECK(way_to(b, H4, H6, 4).empty());  // nothing stands there
    }

    // ---- What on the board points to the best move ----
    {
        const auto clues = [](const char* fen, const std::vector<const char*>& names) {
            const Board b = position(fen);
            std::vector<Move> best;
            for (const char* n : names) best.push_back(moves_of(b, {n})[0]);
            ClueFinder f(b, best);
            run(f);
            for (const Clue& c : f.result()) {
                CHECK(!c.text.empty()); CHECK(c.how != Clue::NONE); CHECK(c.lead <= -ClueFinder::TURNS && c.sure <= -ClueFinder::TURNS);
                CHECK(c.best == best[0] && c.rival != best[0]); CHECK(c.squares & square_bb(c.at));
                std::printf("%s\n", c.text.c_str());
            }
            return f.result();
        };
        const auto find = [](const std::vector<Clue>& all, Clue::How how, Square at) { return std::any_of(all.begin(), all.end(), [&](const Clue& c) { return c.how == how && c.at == at; }); };
        // The knight goes to f5, as the pawn on e5 can't take there any more.
        CHECK(find(clues("r1b1kb1r/p4ppp/1qp1p2n/2ppP3/8/P1NP1N2/1PP2PPP/R1BQK2R b KQkq - 0 8", {"Nf5", "Rb8", "Qc7"}), Clue::PAST, E5));
        // About as good as the others: then there's nothing to explain.
        CHECK(clues("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", {"e4", "d4", "Nf3"}).empty());
        CHECK(clues("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1", {"e4"}).empty());  // nothing to compare it with
    }

    // ---- Which wishes are told ----
    {
        Dream d = wish(Dream::PIECE, KNIGHT, D2, D5, 0, 60, 0.08);
        CHECK(is_sure(d)); CHECK(is_fair(d));
        d.gain = Dreamer::WORTH - 0.005; CHECK(!is_sure(d)); CHECK(is_fair(d));
        d.gain = Dreamer::FAIR - 0.01; CHECK(!is_fair(d));
        d.gain = 0.08, d.reached = false; CHECK(!is_sure(d)); CHECK(!is_fair(d));   // they don't let it
        d.reached = true, d.confirmed = 0.01; CHECK(!is_fair(d));                   // it only looked good
        d.confirmed = 0.06; CHECK(is_sure(d));
        d.cost = 0.1; CHECK(!is_sure(d)); CHECK(!is_fair(d));     // it can be done, but it's bad
        Dream t = wish(Dream::TRADE, BISHOP, C1, F6, 0, 90, 0.12);
        CHECK(is_sure(t));
        t.steps = 2; CHECK(!is_sure(t)); t.steps = 0; CHECK(is_sure(t));  // they won't meet for a long time
        t.gain = Dreamer::TRADE_WANTED - 0.01; CHECK(!is_sure(t));  // too little: often wrong
        t.gain = 0.12, t.special = 0; CHECK(!is_sure(t));                         // any trade would do
        t.special = -0.12; CHECK(!is_sure(t));
        t = wish(Dream::TRADE, BISHOP, C1, F6, 0, -90, -0.12); CHECK(is_sure(t));   // one to avoid
        t = wish(Dream::TRADE, KNIGHT, B1, B4, -50, 600, 0.45); CHECK(!is_sure(t));  // that's a tactic
    }

    // ---- What speaks for a wish ----
    {
        // A knight that goes to an outpost, where no pawn can ever chase it.
        const Board b = position("r2q1rk1/pp3ppp/3p1n2/4p3/4P3/2P5/PP1N1PPP/R2Q1RK1 w - - 0 14");
        const Dream d = wish(Dream::PIECE, KNIGHT, D2, D5, 0, 60, 0.08);
        const DreamWords w = dream_words(b, d, WHITE), other = dream_words(b, d, BLACK);
        SAME(w.goal, "Bring your knight on d2 to d5."); SAME(w.name, "Where your knight wants to be"); CHECK(w.strong);
        CHECK(has(w.gain, "No pawn can ever chase it away") || has(w.gain, "no pawn can ever chase it away"));
        CHECK(has(w.gain, "The engine puts that at about 0.6 pawns."));
        // A square more in the middle is nothing that a player would do it for.
        CHECK(dream_words(position("4k3/pppppppp/8/8/8/8/PPPPPPPP/4K2R w - - 0 1"), wish(Dream::PIECE, ROOK, H1, G1, 0, 60, 0.08), WHITE).goal.empty());
        // A game that's decided has no wishes.
        CHECK(dream_words(b, wish(Dream::PIECE, KNIGHT, D2, D5, 900, 990, 0.08), WHITE).goal.empty());
        CHECK(w.squares & square_bb(D5)); CHECK(w.squares & square_bb(D2));
        CHECK(!has(other.goal, "your")); CHECK(has(other.goal, "White's knight"));
        for (const DreamFact& f : dream_reasons(b, d)) { CHECK(f.worth > 0); CHECK(!f.text.empty()); }
        const auto there = dreamed(b, d);
        CHECK(there && there->piece_on(D5) == make_piece(WHITE, KNIGHT) && there->piece_on(D2) == NO_PIECE);
    }

    std::vector<std::thread> jobs;
    // ---- Taking back: the pawns would be doubled ----
    jobs.emplace_back([] {
        Board b = position("rn1q1rk1/pp2b1pp/2p2n2/3p4/3P2b1/1BN1BN1P/PPP2PP1/R2QK2R b KQ - 0 11");
        b.make_move(moves_of(b, {"Bxf3"})[0]);
        WayFinder f(b, moves_of(b, {"Qxf3"}), moves_of(pass_from(b), {"Bxd1"})[0]);
        run(f);
        CHECK(f.result().has_value());
        if (!f.result()) return;
        const Way& w = *f.result();
        CHECK(w.best == moves_of(b, {"Qxf3"})[0]); CHECK(w.job == Way::TAKE_BACK); CHECK(has(w.text, "**12. gxf3** takes back as well, but")); CHECK(has(w.text, "two pawns on the f-file"));
        CHECK(std::count(w.reasons.begin(), w.reasons.end(), Way::DOUBLED) == 1); CHECK(w.loss >= WayFinder::WORSE); CHECK(!has(w.text, "without a pawn next to")); CHECK(has(w.text, "Pawns never go back"));
    });
    // ---- One way only: nothing to compare ----
    jobs.emplace_back([] {
        const Board b = position("6k1/5ppp/8/8/8/8/5PPP/r5K1 w - - 0 1");  // mate: no move at all
        WayFinder f(b, {}, Move());
        run(f);
        CHECK(!f.result());
    });
    // ---- All of it: a forced start, and still a longer plan ----
    jobs.emplace_back([] {
        const Board b = position("r3kb1r/1p1q2p1/p2p1p1p/3np3/8/4QP2/PPPNN1PP/R4RK1 w kq - 0 16");
        Recap r;
        r.start = b, r.line = moves_of(b, {"Qb3", "Qb5", "Qxb5+", "axb5", "c4", "Ne3", "Rfc1", "d5", "cxd5", "Nxd5", "Ne4"});
        r.score = {-57, 0}, r.threat = moves_of(pass_from(b), {"Nxe3"})[0];
        VisionMaker v(r);
        run(v);
        const Vision& got = v.result();
        // (How soon it's calm depends on the looks: never at once, the queen is attacked.)
        CHECK(got.first > 0 && got.first % 2 == 0);
        if (got.first <= 0) return;
        CHECK(got.calm.fen() == played(b, {r.line.begin(), r.line.begin() + got.first}).fen());
        CHECK(got.later.has_value()); if (got.later) CHECK(got.later->start.fen() == got.calm.fen() && !got.later->line.empty());
        for (const auto* all : {&got.mine, &got.theirs}) for (std::size_t i = 0; i < all->size(); ++i) { CHECK(is_fair((*all)[i])); if (i) CHECK((*all)[i - 1].gain >= (*all)[i].gain); }
        for (const Dream& d : got.mine) CHECK(color_of(got.calm.piece_on(d.from)) == WHITE);
        for (const Dream& d : got.theirs) CHECK(color_of(got.calm.piece_on(d.from)) == BLACK);
    });
    // ---- Mate, or a game that's over: nothing further ahead ----
    {
        Recap r;
        r.start = position("6k1/5ppp/8/8/8/8/8/K6R w - - 0 1");
        r.over = true;
        CHECK(VisionMaker(r).done());
        r.over = false, r.line = moves_of(r.start, {"Rh4"}), r.score = {0, 3};
        CHECK(VisionMaker(r).done()); CHECK(VisionMaker(r).progress() == 1); CHECK(VisionMaker(r).result().first == -1);
    }
    for (std::thread& t : jobs) t.join();
    if (failures == 0) std::printf("all checks passed\n");
    return failures != 0;
}
