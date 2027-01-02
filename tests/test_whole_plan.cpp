// Tests for the whole plan (whole_plan.h): what happens in the engine's own games, what
// lasts, and the plan in words. Prints "all checks passed", or each check that failed.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "imbalance.h"
#include "key_target.h"
#include "notation.h"
#include "../tools/play_out.h"
#include "setup.h"
#include "tt.h"
#include "whole_plan.h"

static std::atomic<int> failures{0};
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
std::vector<Move> moves(Board b, const std::vector<std::string>& san) {
    std::vector<Move> all;
    std::string error;
    for (const std::string& s : san) { const Move m = parse_san(b, s, error); CHECK(!m.is_null()); if (m.is_null()) break; all.push_back(m); b.make_move(m); }
    return all;
}
const PlanRow* row(const PlanText& t, const char* name) {
    for (const PlanRow& r : t.rows) if (r.name == name) return &r;
    return nullptr;
}
// Whole sentences, nothing twice, nothing left open.
void check_text(const Board& b, const PlanText& t) {
    std::set<std::string> names;
    for (const PlanRow& r : t.rows) {
        std::string s = r.text;
        while (has(s, "... ")) s.erase(s.find("... "), 4);  // (a move of Black's)
        int stars = 0;
        for (std::size_t i = 0; i + 1 < s.size(); ++i) if (s[i] == '*' && s[i + 1] == '*') ++stars, ++i;
        const bool good = !s.empty() && s.back() == '.' && stars % 2 == 0 && !has(s, "  ") && !has(s, "..") && !has(s, " .") && !has(s, " ,") && !has(s, "the .") && !has(s, ": .") && s.size() < 520 && names.insert(r.name).second;
        if (!good) std::printf("FAIL words: <%s> %s\n   in %s\n", r.name.c_str(), r.text.c_str(), b.fen().c_str()), ++failures;
    }
    CHECK(t.rows.empty() == (t.kind == PlanText::NONE));
    if (!t.rows.empty()) CHECK(t.rows[0].name.empty());
}
// The whole way: the best line, the free move and the games.
struct Result { std::vector<Move> line; WholePlan plan; PlanText text; bool found = false; };
Result plan_for(const Board& b) {
    Result r;
    TranspositionTable tt(32);
    const auto best = plan_lines(look(b, 1000000, 1, tt));
    if (best.empty() || best[0].moves.empty() || best[0].score.mateIn) return r;
    r.line = best[0].moves;
    WholePlanner planner(b, r.line, best[0].score.cp);
    int asked = 0;
    double before = 0;
    while (!planner.done() && ++asked < 400) {
        if (planner.fresh()) tt.clear();
        planner.answer(plan_lines(look(planner.position(), planner.nodes(), planner.line_count(), tt)));
        CHECK(planner.progress() >= before); before = planner.progress();
    }
    CHECK(planner.done());
    if (!planner.result()) return r;
    r.found = true, r.plan = *planner.result();
    r.text = plan_text(r.plan, {r.line.begin() + std::min<std::ptrdiff_t>(r.plan.first, std::ptrdiff_t(r.line.size())), r.line.end()});
    return r;
}
// The same position with the colors changed.
Board mirrored(const Board& b) {
    Setup s = setup_of(b), m = s;
    for (int q = 0; q < 64; ++q) { const Piece p = s.squares[q ^ 56]; m.squares[q] = p == NO_PIECE ? p : make_piece(opposite(color_of(p)), type_of(p)); }
    m.sideToMove = opposite(s.sideToMove), m.castling = 0, m.epSquare = NO_SQUARE;
    return board(setup_fen(m));
}
Move mirrored(Move m) { return Move(Square(int(m.from()) ^ 56), Square(int(m.to()) ^ 56), m.flag()); }
std::vector<std::vector<Move>> mirrored(std::vector<std::vector<Move>> games) {
    for (auto& g : games) for (Move& m : g) m = mirrored(m);
    return games;
}
const char* const KNIGHTS = "1rb2rk1/p1qnp1b1/1p3npp/2p1p3/2P5/2N1BNPP/PP3PB1/R2QR1K1 w - - 0 17";
const char* const TWO = "1r3nk1/1bq3b1/1p3n1p/1Pp3p1/8/4B1PP/PPQ2PB1/3RR1K1 w - - 0 26";
}  // namespace

int main() {
    init_attack_tables();

    // ---- What happens in the games ----
    {
        const Board b = board(TWO);
        const auto g = moves(b, {"Bxb7", "Rxb7", "b4", "cxb4", "Qc6", "g4", "h4", "Kh7", "Kg2", "Qf7"});
        const WholePlan w = read_games(b, std::vector<std::vector<Move>>(6, g));
        const Happening* push = w.find(Happening::BREAK);
        CHECK(push && push->times == 6 && push->about == B4 && push->when == 2);
        CHECK(w.find(Happening::OPENS, C1)); CHECK(!w.find(Happening::OPENS, E1));  // (the e-file is open already)
        CHECK(w.find(Happening::QUEENS_STAY)); CHECK(!w.find(Happening::QUEENS_GO)); CHECK(!w.find(Happening::CASTLES));
        // What comes in half of the games only isn't told.
        const auto other = moves(b, {"Bxb7", "Qxb7", "Bd2", "Nd5"});
        CHECK(!read_games(b, {g, g, g, other, other, other}).find(Happening::BREAK));
        // Better rooks now, and in the end.
        const Asset* rooks = w.asset(Imbalance::BETTER_ROOKS, WHITE);
        CHECK(rooks && rooks->now);
        // It reads the same with the colors changed.
        const Board m = mirrored(b);
        const WholePlan v = read_games(m, mirrored(std::vector<std::vector<Move>>(6, g)));
        CHECK(v.yours.size() == w.yours.size() && v.theirs.size() == w.theirs.size() && v.net == w.net && v.atKing == w.atKing && v.assets.size() == w.assets.size());
        const Happening* again = v.find(Happening::BREAK);
        CHECK(again && again->about == B5);
    }
    // ---- A pawn that is won, and one that is only traded ----
    {
        const Board b = board("4k3/2p5/8/8/8/8/2R2PPP/6K1 w - - 0 1");
        const WholePlan w = read_games(b, std::vector<std::vector<Move>>(6, moves(b, {"Kf1", "Kd8", "Ke2", "Ke8", "Rxc7", "Kd8"})));
        CHECK(w.falls == square_bb(C7)); CHECK(w.net == 1);
        const Board t = board("4k3/2pr4/8/8/8/8/2R2PPP/6K1 w - - 0 1");
        CHECK(!read_games(t, std::vector<std::vector<Move>>(6, moves(t, {"Kf1", "Kd8", "Ke2", "Ke8", "Rxc7", "Rxc7"}))).falls);
    }
    // ---- Is it only a matter of time? ----
    {
        WholePlan w;
        w.now = 150, w.passed = 30; w.reply = {Move(B8, C6)};
        CHECK(is_head_start(w)); CHECK(!is_lasting(w));
        w.passed = 130; CHECK(!is_head_start(w)); CHECK(is_lasting(w));
        w.passed = 75; CHECK(!is_head_start(w)); CHECK(!is_lasting(w));
        w.now = 20, w.passed = -60; CHECK(!is_head_start(w)); CHECK(!is_lasting(w));
    }

    // ---- A piece that is attacked is saved first: the plan starts after that ----
    {
        const Board b = board("6k1/1b2qppp/p7/1P6/2B1pP2/1P1nP3/1Q2K1PP/3N4 w - - 1 28");
        const auto line = moves(b, {"Qc2", "axb5", "Bxb5", "Qh4", "Bxd3", "exd3+", "Kxd3", "Qxh2", "Qc7", "Ba6+", "Kc3"});
        const WholePlanner planner(b, line, 20);
        CHECK(!planner.done()); CHECK(planner.position().fen() == pass_from(played(b, {line.begin(), line.begin() + 8})).fen());
        // Nothing attacked: it starts right away.
        const Board calm = board("6k1/1b2qppp/p7/1P6/2B1pP2/1P2P3/1Q2K1PP/3N4 w - - 1 28");
        CHECK(WholePlanner(calm, moves(calm, {"Qc2", "axb5"}), 20).position().fen() == pass_from(calm).fen());
    }

    // ---- What lasts: how does it win? And not if there's a threat ----
    {
        const Board b = board("5rk1/p3bppp/1pp1p3/8/N1P5/1P2P1P1/P5KP/3R4 b - - 0 25");
        const auto line = moves(b, {"b5", "Nb2", "Bf6", "Nd3", "bxc4", "bxc4", "Rd8", "c5", "h5", "h4", "g6", "a4", "Kg7", "Kf3"});
        WholePlan w = read_games(b, std::vector<std::vector<Move>>(6, line));
        w.now = 115, w.passed = 100, w.reply = moves(pass_from(b), {"Rd7"});
        const PlanText calm = plan_text(w, line);
        check_text(b, calm);
        CHECK(calm.kind == PlanText::SIT_TIGHT && calm.waits && !calm.rows.empty());
        if (!calm.rows.empty()) CHECK(calm.rows[0].text == "Win with your extra pawn: it lasts. White's rook is better only for now: in about ten moves that's over.");
        const PlanRow* with = row(calm, "How");
        CHECK(calm.cashes_in && with && with->text == "On the kingside you have four pawns against three. Push them together, and one of them can get past. Then a piece has to stop it. **29... h5** starts that.");
        CHECK(!row(calm, "Why now"));
        w.passed = 10;
        const PlanText threat = plan_text(w, line);
        check_text(b, threat);
        CHECK(threat.kind == PlanText::SIT_TIGHT && !threat.waits && threat.complete && !threat.rows.empty());
        if (!threat.rows.empty()) CHECK(has(threat.rows[0].text, "Answer the threat of **26. Rd7** first."));
        const PlanRow *how = row(threat, "How"), *now = row(threat, "Why now");
        CHECK(how && how->text == "**25... b5** is the best answer."); CHECK(now && now->text == "If White gets to play it for free, your lead is gone.");
    }

    // ---- Extra pawns that aren't on the board yet: where do they come from, and which one wins? ----
    {
        const Board b = board("r4r2/p4pkp/2p1p1p1/qbPpN2P/3Pn3/1p2Q1P1/PP2PP2/R2N1K1R w - - 0 19");
        const auto line = moves(b, {"hxg6", "h5", "gxf7", "Qd2", "Rxh5", "bxa2", "Rg5+", "Kh7", "Rg4", "Qxe3", "Nxe3", "Nf6", "Rh4+", "Kg7", "Rxa2", "a5", "f3", "Rxf7", "Nxf7", "Kxf7", "Ra1", "a4", "g4", "Kg6"});
        const std::string from_where = "**19. hxg6**, **20. gxf7** and **21. Rxh5** win a pawn each, and Black gets one back with **21... bxa2**.";
        CHECK(origin_text(b, line, 6, true) == "Black can only stop the mate by giving something up. " + from_where);
        CHECK(origin_text(b, line, 6, false) == "You don't have that yet. " + from_where);
        CHECK(origin_text(b, line, 0, false).empty());
        const Board then = played(b, {line.begin(), line.begin() + 6});
        const std::vector<Move> rest(line.begin() + 6, line.end());
        // The pawn on f7 is further, but it falls. And the queens are traded.
        const CashIn in = cash_in(then, rest, std::vector<std::vector<Move>>(6, rest));
        CHECK(in.text == "First the queens come off, on e3 (**24. Nxe3**). Your pawn on g3 decides it: no pawn of Black's can stop it any more, so a piece has to, and that piece is missing elsewhere. (Not the one on f7: Black gets that one sooner or later.) **30. g4** sends it on its way.");
        CHECK(in.squares == square_bb(G3));
        // (Without games nobody knows which pawns last. And if they all do, it's the one on f7.)
        CHECK(cash_in(then, rest, {}).text.empty());
        const std::vector<Move> early(rest.begin(), rest.begin() + 6);
        CHECK(has(cash_in(then, early, std::vector<std::vector<Move>>(6, early)).text, "Your pawns on g3 and f7 decide it"));
        // More pawns for the other side: nothing to win with.
        CHECK(cash_in(pass_from(then), {}, std::vector<std::vector<Move>>(6)).text.empty());
    }

    // ---- A rook against two pieces wants open files ----
    {
        const Board b = board("1r3nk1/1q4b1/1p3n1p/1Pp3p1/8/4B1PP/PPQ2P2/3RR1K1 w - - 0 27");
        WholePlan w = read_games(b, std::vector<std::vector<Move>>(6, moves(b, {"Bd2", "Nd5", "Bc3", "Nxc3"})));
        w.now = 140, w.passed = 100;
        const auto line = moves(b, {"Bd2", "Nd5", "Bc3"});
        CHECK(plan_text(w, line).kind != PlanText::OPEN_UP);  // nobody has tried a push
        w.pushes = {{moves(b, {"b4"})[0], 2, 0.6}};
        const PlanText t = plan_text(w, line);
        check_text(b, t);
        CHECK(t.kind == PlanText::OPEN_UP && t.complete);
        CHECK(!t.rows.empty() && has(t.rows[0].text, "Try to open the c-file for your rooks with the pawn push to b4."));
        const PlanRow *built = row(t, "What it's built on"), *how = row(t, "How");
        CHECK(built && has(built->text, "You have one rook more, and Black has more knights and bishops for it."));
        CHECK(how && has(how->text, "**27. b4** is about as good as **27. Bd2**. It attacks the pawn on c5. If those pawns are traded, the c-file is open"));
        // If it happens in the long games, it's no try.
        const auto opens = moves(b, {"b4", "cxb4", "Bd4", "Qd5", "Qb2", "Ne6"});
        const PlanText sure = plan_text(read_games(b, std::vector<std::vector<Move>>(6, opens)), opens);
        CHECK(sure.kind == PlanText::OPEN_UP && has(sure.rows[0].text, "Open the c-file"));
        // The planner looks at such pushes itself. Not at those in front of the own king.
        WholePlanner planner(b, line, 140);
        TranspositionTable tt(32);
        while (!planner.done()) { if (planner.fresh()) tt.clear(); planner.answer(plan_lines(look(planner.position(), planner.nodes(), planner.line_count(), tt))); }
        CHECK(planner.result().has_value());
        if (planner.result()) for (const WholePlan::Push& p : planner.result()->pushes) CHECK(file_of(p.move.to()) < 5 && p.file < 5);
    }

    // ---- With the engine: the texts are whole, and the same for both colors ----
    std::vector<std::string> fens = {
        KNIGHTS, TWO,
        "rnbqk2r/pp3ppp/4p3/2b2n2/2N5/3BPN2/PP3PPP/R1BQK2R w KQkq - 0 9",
        "r4rk1/pppqbppb/n3pn1p/1N1p3P/3P1BP1/P3PP2/1PP5/R2QKBNR w KQ - 1 13",
        "2kr3r/pp3p1p/2q2n2/5p2/3Pp3/2B2P2/PP4PP/R2QR1K1 w - - 1 19",
        "8/5ppp/3k4/3Pp3/p3P1P1/P7/1r3PP1/R4K2 b - - 4 35",
        "3r1rk1/pp2qpp1/2n3bp/2p1p3/4P1P1/2P1Q2P/P1P2P1N/R1B2RK1 b - - 2 18",
        "r1b1k1nQ/ppp4p/2npq1p1/b7/8/2P1B3/P3NPPP/RN3RK1 w - - 0 14",
        "r7/1p6/p1b4p/4p1p1/2Pk4/3P4/PP3PPP/3R1RK1 b - - 1 29",
        "1r1q1rk1/4np2/p3p1pp/2Ppb3/8/2PB1PN1/P1Q2P1P/R1B3K1 b - - 0 19"};
    for (std::size_t i = 0, n = fens.size(); i < n; ++i) if (i % 3 == 0) fens.push_back(mirrored(board(fens[i])).fen());
    std::atomic<std::size_t> next{0};
    std::mutex lock;
    int found = 0;
    std::vector<std::thread> all;
    for (unsigned t = 0; t < std::clamp(std::thread::hardware_concurrency(), 2u, 8u); ++t)
        all.emplace_back([&] {
            for (std::size_t i; (i = next++) < fens.size();) {
                const Board b = board(fens[i]);
                const Result r = plan_for(b);
                const std::lock_guard guard(lock);
                if (!r.found) continue;
                ++found;
                check_text(r.plan.start, r.text);
                CHECK(int(r.plan.games.size()) == WholePlan::GAMES);
                for (const auto& g : r.plan.games) CHECK(!g.empty() && g[0] == r.plan.games[0][0]);
                if (i == 0) {
                    // The user's own game: down a pawn, but Black isn't ready.
                    CHECK(r.text.kind == PlanText::KING || r.text.kind == PlanText::TARGETS);
                    const PlanRow* built = row(r.text, "What it's built on");
                    CHECK(built && has(built->text, "You're down a pawn, but your pieces are ready, and Black's aren't: Black's bishop on c8 isn't developed yet"));
                    const PlanRow* now = row(r.text, "Why now");
                    CHECK(now && has(now->text, "Black needs only one free move"));
                }
            }
        });
    for (std::thread& t : all) t.join();
    CHECK(found >= 10);

    if (failures) { std::printf("%d checks failed\n", failures.load()); return 1; }
    std::puts("all checks passed");
    return 0;
}
