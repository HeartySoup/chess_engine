// Patterns of the whole position (src/patterns.h): are they there when they
// should be, not there when they shouldn't, and the same for both colors?
#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "bitboard.h"
#include "notation.h"
#include "patterns.h"

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
const Pattern* find(const std::vector<Pattern>& all, Pattern::Kind k) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const Pattern& p) { return p.kind == k; });
    return it == all.end() ? nullptr : &*it;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
// The use of a pattern by one move, or none.
std::optional<PatternUse> use(const Board& b, Pattern::Kind k, const std::string& san) {
    const std::vector<Pattern> all = patterns_of(b);
    std::string error;
    const Move m = parse_san(b, san, error);
    CHECK(!m.is_null());
    for (const Pattern& p : all) if (p.kind == k) if (const auto u = use_of(b, m, p)) return u;
    return {};
}
// The same position with the colors changed.
std::string flipped(const std::string& fen) {
    std::istringstream s(fen);
    std::string rows, side, castling, ep, half, full, row, out;
    s >> rows >> side >> castling >> ep >> half >> full;
    const auto other = [](std::string t) { for (char& c : t) c = char(std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c) : std::toupper(c)); return t; };
    std::istringstream r(other(rows));
    while (std::getline(r, row, '/')) out = out.empty() ? row : row + "/" + out;
    std::string rights;
    for (const char c : std::string("KQkq")) if (castling.find(other(std::string(1, c))) != std::string::npos) rights += c;
    if (ep != "-") ep[1] = ep[1] == '3' ? '6' : '3';
    return out + (side == "w" ? " b " : " w ") + (rights.empty() ? "-" : rights) + " " + ep + " " + half + " " + full;
}
}  // namespace

int main() {
    init_attack_tables();
    {   // At the start there's nothing to say.
        Board b;
        CHECK(patterns_of(b).empty());
        CHECK(lines_of(b) == Lines::CLOSED);
    }
    {   // The French defence: d4 against d5, and e5 against e6.
        const Board b = board("r1bqkbnr/pp3ppp/2n1p3/2ppP3/3P4/2P2N2/PP3PPP/RNBQKB1R b KQkq - 2 5");
        const auto all = patterns_of(b);
        const Pattern* p = find(all, Pattern::LOCKED);
        CHECK(p && has(p->detail, "d4 and e5") && has(p->detail, "d5 and e6"));
    }
    {   // King's Indian: c4, d5 and e4 against c5, d6 and e5.
        const Board b = board("rnbq1rk1/pp1n1pbp/3p2p1/2pPp3/2P1P3/2N2N2/PP2BPPP/R1BQ1RK1 b - - 1 9");
        const auto all = patterns_of(b);
        const Pattern* p = find(all, Pattern::LOCKED);
        CHECK(p && p->both && has(p->detail, "c4, e4 and d5") && has(p->detail, "c5, e5 and d6"));
        CHECK(lines_of(b) == Lines::CLOSED);
        const auto f5 = use(b, Pattern::LOCKED, "f5");
        CHECK(f5 && f5->how == PatternUse::BREAK && has(f5->text, "e4"));
        const auto a5 = use(b, Pattern::LOCKED, "a5");
        CHECK(a5 && a5->how == PatternUse::WING_PAWN && has(a5->text, "queenside"));
        CHECK(!use(b, Pattern::LOCKED, "Nf6"));
        // White can open it with b2-b4 or f2-f4 (both hit a pawn of the center).
        const auto breaks = breaks_of(b, WHITE);
        CHECK(std::any_of(breaks.begin(), breaks.end(), [](Move m) { return square_to_string(m.to()) == "b4"; }));
        CHECK(std::any_of(breaks.begin(), breaks.end(), [](Move m) { return square_to_string(m.to()) == "f4"; }) == false);  // the knight on f3 is in its way
    }
    {   // No pawns on the d- and e-file: the lines are open.
        CHECK(lines_of(board("r4rk1/ppp2ppp/2n2n2/8/8/2N2N2/PPP2PPP/R4RK1 w - - 0 12")) == Lines::OPEN);
    }
    {   // A bishop behind its own pawns, and one in front of them.
        const Board in = board("r4rk1/3b1ppp/p3p3/1p1pP3/2p2P2/2P2N2/PP4PP/R4RK1 b - - 0 20");
        const Pattern* p = nullptr;
        const auto all = patterns_of(in);
        p = find(all, Pattern::OWN_COLOR);
        CHECK(p && p->good == WHITE && has(p->name, "bishop on d7"));
        const Board out = board("r4rk1/5ppp/p3p3/1p1pPb2/2p2P2/2P2N2/PP4PP/R4RK1 b - - 0 20");
        CHECK(!find(patterns_of(out), Pattern::OWN_COLOR));
        // A pawn makes way for a shut-in bishop, that had no square at all.
        const auto way = use(board("r4rk1/1ppqbpp1/p1n4p/3pP3/3P1P2/4B2P/PPRN1RP1/3Q2K1 w - - 1 24"), Pattern::OWN_COLOR, "f5");
        CHECK(way && way->how == PatternUse::FREES && has(way->text, "three squares now, before it had none"));
        // White's knight on squares that bishop can't reach.
        const auto away = use(board("r4rk1/3b1ppp/p3p3/1p1pP3/2p2P2/2P2N2/PP4PP/R4RK1 w - - 0 20"), Pattern::THEIR_BISHOP, "Nd4");
        CHECK(away && away->how == PatternUse::OUT_OF_REACH);
    }
    {   // A pawn leaves the bishop's color.
        const Board b = board("6k1/5ppp/8/8/4P3/2BP4/5PPP/6K1 w - - 0 30");
        CHECK(!use(b, Pattern::BISHOP_COLOR, "g3"));
        const Board c = board("6k1/5ppp/8/8/3P4/2B1P3/5PPP/6K1 w - - 0 30");
        const auto u = use(c, Pattern::BISHOP_COLOR, "e4");
        CHECK(u && u->how == PatternUse::LEAVES);
        CHECK(!use(c, Pattern::BISHOP_COLOR, "Kf1"));
    }
    // Real positions: the same for both colors, nothing empty, and nothing said twice.
    const char* FENS[] = {"r1bq1rk1/pp1nbppp/2n1p3/2ppP3/3P4/2PB1N2/PP3PPP/RNBQ1RK1 w - - 0 9", "r4rk1/pp2ppbp/2np1np1/q7/2PNP1b1/2N1B3/PP2BPPP/R2Q1RK1 w - - 0 11", "r2q1rk1/1b1nbppp/pp1ppn2/8/2PNP3/1PN1BP2/P2Q2PP/2RR1BK1 b - - 0 14", "8/1k2b1p1/3p1p1p/Pp1PpP2/1P1pP1PP/3P4/3BK3/8 b - - 1 46",
                          "rqr3k1/1bp2ppp/p3p2n/3pP3/3P4/1PN2N1P/P2Q1PP1/R4RK1 w - - 3 15", "r2q1rk1/pppb2pp/4p3/1P1pPp2/P3nP2/4P3/2P1Q1PP/RNB2RK1 w - - 1 17", "1r3rk1/p2b1ppp/2p5/2P1p1b1/N2pP3/P2B1P1P/1PK2P2/3R3R b - - 2 19"};
    for (const char* fen : FENS) {
        const Board b = board(fen), f = board(flipped(fen));
        const auto one = patterns_of(b), two = patterns_of(f);
        CHECK(one.size() == two.size());
        for (const Pattern& p : one) {
            CHECK(!p.name.empty() && !p.detail.empty() && p.detail.back() != '.');
            CHECK(std::count_if(one.begin(), one.end(), [&](const Pattern& q) { return q.name == p.name && q.detail == p.detail; }) == 1);
            CHECK(std::any_of(two.begin(), two.end(), [&](const Pattern& q) { return q.kind == p.kind && (p.both || q.good == opposite(p.good)) && q.strength == p.strength; }));
        }
        CHECK(lines_of(b) == lines_of(f));
        for (const Color c : {WHITE, BLACK}) {
            const int w = std::popcount(aimed_at(b, c)), k = std::popcount(aimed_at(f, opposite(c)));
            CHECK(w == k);
        }
    }
    std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
    return failures != 0;
}
