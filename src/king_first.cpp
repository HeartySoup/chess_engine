#include "king_first.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "line_words.h"
#include "plan_why.h"
#include "recap.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr int VALUE[] = {1, 3, 3, 5, 9, 0};
constexpr int AHEAD = 2;              // pawns
constexpr int PIECES = 3;             // theirs, that can go for the king
constexpr std::size_t STEP_BY = 9;       // plies: the king's first step comes within five moves

int material(const Board& b, Color c) {
    int n = 0;
    for (int t = 0; t < 5; ++t) n += VALUE[t] * std::popcount(b.pieces(c, PieceType(t)));
    return n;
}
// The pawns that stand in front of it or next to it.
Bitboard cover_of(const Board& b, Color c, Square k) {
    Bitboard all = 0;
    for (Bitboard p = b.pieces(c, PAWN) & (file_bb(file_of(k)) | neighbour_files(k)); p;) {
        const Square s = pop_lsb(p);
        if (const int up = relative_rank(c, s) - relative_rank(c, k); up >= 0 && up <= 2) all |= square_bb(s);
    }
    return all;
}
}  // namespace

std::vector<int> bare_files(const Board& b, Color side) {
    const Square k = b.king_square(side);
    const Bitboard cover = cover_of(b, side, k);
    std::vector<int> all;
    for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f)
        if (!(cover & file_bb(f))) all.push_back(f);
    return all;
}

std::optional<KingFirst> king_first(const Board& start, const std::vector<Move>& line) {
    const Color us = start.side_to_move(), them = opposite(us);
    const Square k = start.king_square(us);
    const int ahead = material(start, us) - material(start, them);
    const Bitboard force = start.pieces(them) & ~start.pieces(PAWN) & ~start.pieces(KING);
    const std::vector<int> bare = bare_files(start, us);
    if (ahead < AHEAD || std::popcount(force) < PIECES || bare.size() < 2 || start.in_check()) return std::nullopt;

    // The steps of the king in the line.
    std::vector<std::size_t> steps;
    bool castles = false;
    Board at = start;
    for (std::size_t i = 0; i < line.size() && i < STEP_BY + 4; ++i) {
        const Move m = line[i];
        if (i % 2 == 0 && type_of(at.piece_on(m.from())) == KING && (steps.empty() ? i < STEP_BY : i <= steps.back() + 4)) {
            if (m.is_capture()) return std::nullopt;  // it has something else in mind
            steps.push_back(i), castles |= m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE;
        }
        at.make_move(m);
    }
    if (steps.empty()) return std::nullopt;
    const Board then = played(start, {line.begin(), line.begin() + std::ptrdiff_t(steps.back()) + 1});
    const Square home = then.king_square(us);
    const Bitboard cover = cover_of(then, us, home);
    if (bare_files(then, us).size() >= bare.size() || std::popcount(cover) < 2) return std::nullopt;

    KingFirst t;
    const auto name = [&](std::size_t i) { return "**" + move_text(played(start, {line.begin(), line.begin() + std::ptrdiff_t(i)}), line[i]) + "**"; };
    // What you're ahead by, as it's called everywhere else: "You're up a knight".
    const std::string up = material_text(start, us).text;
    std::vector<std::string> walk;
    for (const std::size_t i : steps) walk.push_back(name(i));
    t.goal = std::string("Get your king to safety ") + (steps[0] == 0 ? "first" : steps[0] == 2 ? "next" : "soon") + ". " + listed(walk) + (castles && walk.size() == 1 ? " does that" : walk.size() > 1 ? " bring it to " + square_to_string(home) : " brings it to " + square_to_string(home));
    t.goal += std::string(castles && walk.size() == 1 ? ": there " : ", where ") + whats_on(then, cover) + " cover it.";
    std::vector<std::string> files;
    for (const int f : bare) files.push_back("the " + file_text(f));
    const bool rights = start.castling_rights() & (us == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
    t.why = up + (up.empty() || up.back() == '.' ? "" : ".") + " What can still go wrong is your king: on " + square_to_string(k) + " it has no pawn in front of it on " + listed(files) + (rights ? "" : file_of(k) >= 2 && file_of(k) <= 5 ? ", it can't castle any more" : "") +
            ", and " + name_of(them) + " still has ";
    // (Which pieces, and not where they stand.)
    std::vector<std::string> theirs;
    constexpr const char* NAMES[] = {"", "knight", "bishop", "rook", "queen"};
    for (const int p : {4, 3, 2, 1})
        if (const int n = std::popcount(start.pieces(them, PieceType(p)))) theirs.push_back(n == 1 ? std::string("a ") + NAMES[p] : number_text(n) + " " + NAMES[p] + "s");
    t.why += listed(theirs) + " to go after it.";
    // What the others do after that.
    std::vector<std::string> next;
    Board now = then;
    for (std::size_t i = steps.back() + 1; i < line.size() && i <= steps.back() + 6 && next.size() < 2; ++i) {
        const Move m = line[i];
        const PieceType p = type_of(now.piece_on(m.from()));
        if (i % 2 == 0 && p != PAWN && p != KING && !m.is_capture() && relative_rank(us, m.from()) == 0 && now.piece_on(m.from()) == start.piece_on(m.from())) next.push_back(name(i));
        now.make_move(m);
    }
    if (!next.empty()) t.then = "Once it's safe, " + std::string(next.size() > 1 ? "the other pieces join in: " : "the next piece joins in: ") + listed(next) + ".";
    t.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(steps.back()) + 1);
    t.squares = square_bb(k) | square_bb(home) | cover;
    return t;
}

std::optional<Trades> look_for_trades(const Board& start, const std::vector<Move>& line) {
    const Color us = start.side_to_move(), them = opposite(us);
    const auto count = [](const Board& b, Color c, PieceType t) { return std::popcount(b.pieces(c, t)); };
    const auto pieces = [&](const Board& b, Color c) { return count(b, c, KNIGHT) + count(b, c, BISHOP) + count(b, c, ROOK) + count(b, c, QUEEN); };
    const int pawns = count(start, us, PAWN) - count(start, them, PAWN);
    if (pieces(start, us) != pieces(start, them) + 1 || count(start, us, ROOK) != count(start, them, ROOK) || count(start, us, QUEEN) != count(start, them, QUEEN) ||
        pawns < -1 || pawns > 1 || pieces(start, them) < PIECES) return std::nullopt;
    const int knights = count(start, us, KNIGHT) - count(start, them, KNIGHT), bishops = count(start, us, BISHOP) - count(start, them, BISHOP);
    const std::string extra = knights == 1 && !bishops ? "knight" : bishops == 1 && !knights ? "bishop" : "piece";
    std::vector<std::string> left;
    for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT})
        if (const int n = count(start, them, t)) left.push_back((n == 1 ? "a" : number_text(n)) + " " + word_of(t) + (n > 1 ? "s" : ""));
    Trades out;
    out.text = "Look for trades" + std::string(count(start, us, QUEEN) ? ", above all of the queens" : "") + ". You're a " + extra + " up, and " + name_of(them) + " has " + listed(left) +
        " left: the fewer of them there are, the more your extra " + extra + " counts.";
    out.shortly = "Then look for trades: the fewer pieces " + name_of(them) + " has left, the more your extra " + extra + " counts.";
    // Does the line have one? One piece for one of the same worth, and ours takes first or last.
    Board at = start;
    for (std::size_t i = 0; i + 1 < line.size() && i < 7; ++i) {  // (later moves are only a guess)
        const Piece taken = at.piece_on(line[i].to()), takes = at.piece_on(line[i].from());
        const bool even = line[i].is_capture() && taken != NO_PIECE && type_of(taken) != PAWN && line[i + 1].to() == line[i].to() && VALUE[type_of(taken)] == VALUE[type_of(takes)];
        if (even && i % 2 == 0) {
            out.text += " **" + move_text(at, line[i]) + "** is one.";
            out.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(i) + 1);
            break;
        }
        at.make_move(line[i]);
    }
    return out;
}
