#include "explain.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>

#include "movegen.h"
#include "notation.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};  // by PieceType, as in tactics.cpp

// The material of `side` minus the other side's.
int material(const Board& b, Color side) {
    int sum = 0;
    for (int t = PAWN; t <= QUEEN; ++t)
        sum += VALUE[t] * (std::popcount(b.pieces(side, PieceType(t))) - std::popcount(b.pieces(opposite(side), PieceType(t))));
    return sum;
}

int legal_moves(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size();
}

bool is_mate(const Board& b) { return b.in_check() && legal_moves(b) == 0; }

// Nothing to go on with: no legal moves, a draw by the 50 moves, or a
// position seen before (the line goes round in circles).
bool game_over(const Board& b) {
    return legal_moves(b) == 0 || b.halfmove_clock() >= 100 || b.repetitions() >= 1;
}

double wc_cp(double cp) { return 2 / (1 + std::exp(-0.00368208 * cp)) - 1; }

}  // namespace

// Lichess's formula was made for Stockfish's scores, and ours fit it best
// doubled: then a margin of 0.5 makes our lines end where the puzzles' do
// most often (measured with tools/explain_check, on puzzles where the engine
// finds the solution). Undoubled, the margin had to drop to 0.3 for the
// lines to start at all, and then they ran on past the win.
constexpr double SCORE_SCALE = 2.0;
// How much better than the second best the best move must be: Lichess asks
// 0.7 with Stockfish's deeper look; 0.5 here. Smaller names more, but lets
// more lines run on past the point.
constexpr double ONLY_MOVE_MARGIN = 0.5;

double win_chances(LineScore s) {
    if (s.mateIn) return s.mateIn > 0 ? 1 : -1;
    return wc_cp(s.cp * SCORE_SCALE);
}

bool is_only_move(LineScore best, const std::optional<LineScore>& second) {
    if (!second) return true;
    // A mate in one: whatever else there is, it doesn't matter much (and
    // several mates in one are all fine to name).
    if (best.mateIn == 1) return true;
    // Win chances level off near -1 and 1: once a side is far ahead, nothing
    // stands out any more, and the line ends. That's where the puzzles end too:
    // after the fork, not after taking the rook.
    return win_chances(best) > win_chances(*second) + ONLY_MOVE_MARGIN;
}

WinningLine::WinningLine(const Board& start_, std::vector<Move> before)
    : start(start_), now(start_), moves(std::move(before)), firstAttackerMove(int(moves.size())) {
    for (Move m : moves) now.make_move(m);
    finished = game_over(now);
}

void WinningLine::answer(const std::vector<Move>& bestLine, LineScore best, const std::optional<LineScore>& second) {
    if (finished) return;
    if (bestLine.empty() || !is_only_move(best, second)) { finished = true; return; }

    // A forced mate: the engine's line is the line, to the mate.
    if (best.mateIn > 0) {
        Board b = now;
        std::vector<Move> rest;
        for (Move m : bestLine) {
            if (legal_moves(b) == 0) break;
            b.make_move(m);
            rest.push_back(m);
        }
        if (is_mate(b)) {
            for (std::size_t i = 0; i < rest.size(); i += 2) forced.push_back(false);
            moves.insert(moves.end(), rest.begin(), rest.end());
            finished = true;
            return;
        }
        // The line doesn't get there (the engine knew the rest from its
        // memory): go on one move at a time, like any other.
    }

    forced.push_back(!second);
    moves.push_back(bestLine[0]);
    now.make_move(bestLine[0]);
    if (game_over(now) || bestLine.size() < 2) { finished = true; return; }
    moves.push_back(bestLine[1]);
    now.make_move(bestLine[1]);
    if (game_over(now) || attacker_moves() >= 12) finished = true;
}

int WinningLine::attacker_moves() const { return int(forced.size()); }

std::vector<Move> WinningLine::line() const {
    std::vector<Move> result = moves;
    Board end = start;
    for (Move m : result) end.make_move(m);
    if (is_mate(end)) return result;
    // End with the attacker's move, and not with one that was the only legal
    // move (there was nothing to find): drop moves from the end until it does.
    int kept = attacker_moves();
    while (int(result.size()) > firstAttackerMove) {
        if ((result.size() - firstAttackerMove) % 2 == 0) result.pop_back();  // the defender's move
        else if (forced[kept - 1]) { result.pop_back(); --kept; }
        else break;
    }
    return result;
}

int material_won(const Board& start, const std::vector<Move>& line, int firstAttackerMove) {
    if (int(line.size()) <= firstAttackerMove) return 0;
    Board b = start;
    for (int i = 0; i < firstAttackerMove; ++i) b.make_move(line[i]);
    const Color attacker = b.side_to_move();
    Board end = start;
    for (Move m : line) end.make_move(m);
    return material(end, attacker) - material(start, attacker);
}

// ---------------------------------------------------------------------------
// The story.
// ---------------------------------------------------------------------------
namespace {

const char* piece_word(PieceType t) {
    switch (t) {
        case PAWN: return "pawn";
        case KNIGHT: return "knight";
        case BISHOP: return "bishop";
        case ROOK: return "rook";
        case QUEEN: return "queen";
        default: return "king";
    }
}

// "the knight on f6", or "the queen" / "the king".
std::string the_piece(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    if (p == NO_PIECE) return "the piece on " + square_to_string(s);
    const PieceType t = type_of(p);
    std::string text = std::string("the ") + piece_word(t);
    // The square, unless it's plain which piece it is: the king, or the only
    // queen on the board (with two, "the queen" could be either side's).
    if (t != KING && !(t == QUEEN && std::popcount(b.pieces(QUEEN)) == 1))
        text += " on " + square_to_string(s);
    return text;
}

// "the king and the rook on a8", most valuable first.
std::string the_pieces(const Board& b, Bitboard squares) {
    std::vector<Square> list;
    while (squares) {
        const Square s = Square(std::countr_zero(squares));
        squares &= squares - 1;
        if (b.piece_on(s) != NO_PIECE) list.push_back(s);
    }
    auto worth = [&](Square s) { const PieceType t = type_of(b.piece_on(s)); return t == KING ? 10000 : VALUE[t]; };
    std::stable_sort(list.begin(), list.end(), [&](Square a, Square c) { return worth(a) > worth(c); });
    std::string text;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (i) text += i + 1 == list.size() ? " and " : ", ";
        text += the_piece(b, list[i]);
    }
    return text;
}

// "a knight", "two pawns", "the queen".
std::string count_of(PieceType t, int n) {
    static const char* const NUMBERS[] = {"", "a", "two", "three", "four", "five", "six", "seven", "eight"};
    if (t == QUEEN && n == 1) return "the queen";
    if (n == 1) return std::string("a ") + piece_word(t);
    return std::string(NUMBERS[std::min(n, 8)]) + " " + piece_word(t) + "s";
}

}  // namespace

std::string LineStory::what() const {
    if (mateIn > 1) return "mates in " + std::to_string(mateIn);
    if (mateIn == 1) return "mates";
    return won;
}

std::string LineStory::sentence(const std::string& who) const {
    if (empty()) return std::string();
    std::string text = who + " " + what();
    if (how.empty()) text += (mateIn == 1 ? " with " : ", starting with ") + firstMove;
    if (!mateName.empty()) text += " (" + mateName + ")";
    if (how.empty()) return text + ".";
    for (std::size_t i = 0; i < how.size(); ++i) text += (i ? "; " : ": ") + how[i];
    return text + ".";
}

LineStory tell(const Board& start, const std::vector<Move>& line, int firstAttackerMove) {
    LineStory story;
    if (int(line.size()) <= firstAttackerMove) return story;
    std::vector<Board> before;  // before[i]: the position before line[i]; before[size]: at the end
    Board b = start;
    for (Move m : line) {
        before.push_back(b);
        b.make_move(m);
    }
    before.push_back(b);
    const Color attacker = before[firstAttackerMove].side_to_move(), defender = opposite(attacker);
    const Board& end = before.back();

    story.firstMove = line_to_san(before[firstAttackerMove], {line[firstAttackerMove]});
    if (is_mate(end)) {
        story.mateIn = (int(line.size()) - firstAttackerMove + 1) / 2;
    } else {
        if (material_won(start, line, firstAttackerMove) < 100) return story;
        // What each side took of the other's pieces, by kind; trades cancel
        // out. A new queen is a gain of its own: it wasn't taken from anyone.
        int net[6] = {}, made[6] = {};
        for (std::size_t i = 0; i < line.size(); ++i) {
            const Board& at = before[i];
            const Move m = line[i];
            const bool ours = at.side_to_move() == attacker;
            if (m.is_capture()) {
                const PieceType taken = m.flag() == EP_CAPTURE ? PAWN : type_of(at.piece_on(m.to()));
                net[taken] += ours ? 1 : -1;
            }
            if (m.is_promotion()) {
                if (ours) ++made[m.promotion_type()];
                else --net[m.promotion_type()];  // theirs: as if it had taken one of ours
            }
        }
        // A knight for a bishop is a trade too: the two are worth the same.
        for (int t : {KNIGHT, BISHOP}) {
            const int other = t == KNIGHT ? BISHOP : KNIGHT;
            const int both = std::min(std::max(net[t], 0), std::max(-net[other], 0));
            net[t] -= both;
            net[other] += both;
        }
        std::vector<std::string> gained, lost;
        for (int t = QUEEN; t >= PAWN; --t) {
            if (net[t] > 0) gained.push_back(count_of(PieceType(t), net[t]));
            if (net[t] < 0) lost.push_back(count_of(PieceType(t), -net[t]));
        }
        const auto listed = [](const std::vector<std::string>& parts) {  // "a, b and c"
            std::string s;
            for (std::size_t i = 0; i < parts.size(); ++i) s += (i == 0 ? "" : i + 1 == parts.size() ? " and " : ", ") + parts[i];
            return s;
        };
        const std::string gains = listed(gained), losses = listed(lost);
        std::string newPieces;
        for (int t = QUEEN; t >= KNIGHT; --t)
            if (made[t]) newPieces += (newPieces.empty() ? "" : " and ") + std::string(made[t] == 1 ? "a new " : "two new ") + piece_word(PieceType(t)) + (made[t] == 1 ? "" : "s");
        // "wins a rook", "gets a new queen", "wins a rook and gets a new queen", "... for a knight"
        if (!gains.empty()) story.won = "wins " + gains;
        if (!newPieces.empty()) story.won += (story.won.empty() ? "gets " : " and gets ") + newPieces;
        if (!story.won.empty() && !losses.empty()) story.won += " for " + losses;
        if (story.won.empty()) return story;
    }

    std::vector<Tactic> found = find_tactics(start, line, firstAttackerMove);
    std::stable_sort(found.begin(), found.end(), [](const Tactic& a, const Tactic& c) { return a.ply < c.ply; });
    auto move_text = [&](int ply) { return line_to_san(before[ply], {line[ply]}); };
    auto has = [&](Motif m, int ply) {
        return std::any_of(found.begin(), found.end(), [&](const Tactic& t) { return t.motif == m && t.ply == ply; });
    };
    struct Clause {
        int ply;
        bool after;
        std::string text;
        Tactic tactic;
    };
    std::vector<Clause> clauses;
    for (const Tactic& t : found) {
        if (t.ply < 0 || t.ply >= int(line.size())) continue;
        const Board& after = before[t.ply + 1];
        const Board& next = before[std::min<int>(t.ply + 2, int(line.size()))];
        std::string text;
        bool afterIt = false;  // "after 13. Nd5, the knight is pinned" rather than "13. Nd5 pins the knight"
        switch (t.motif) {
            case Motif::FORK: text = "forks " + the_pieces(after, t.targets); break;
            case Motif::PIN: {
                const Square king = after.king_square(defender);
                const Bitboard pinned = t.targets & ~square_bb(king);
                if (!pinned) break;
                if (t.piece == line[t.ply].to())  // the move itself pins
                    text = "pins " + the_pieces(after, pinned) + " to the king";
                else
                    { afterIt = true; text = the_pieces(after, pinned) + " is pinned to the king"; }
                break;
            }
            case Motif::SKEWER: text = "skewers " + the_pieces(after, t.targets); break;
            case Motif::DISCOVERED_CHECK:
                if (!has(Motif::DOUBLE_CHECK, t.ply)) text = "uncovers a check from " + the_piece(after, t.piece);
                break;
            case Motif::DISCOVERED_ATTACK:
                if (t.targets != square_bb(after.king_square(defender)))
                    text = "gets out of the way of " + the_piece(after, t.piece) + ", which now attacks " + the_pieces(after, t.targets);
                break;
            case Motif::DOUBLE_CHECK: text = "is a double check: the king has to move"; break;
            case Motif::HANGING_PIECE: text = "takes " + the_pieces(before[t.ply], t.targets) + ", which was left undefended"; break;
            case Motif::TRAPPED_PIECE: afterIt = true; text = the_pieces(after, t.targets) + " is trapped, with no safe square to go to"; break;
            case Motif::SACRIFICE: text = "gives up material on purpose"; break;
            case Motif::DEFLECTION: text = "lures " + the_pieces(after, t.targets) + " away from what it guards"; break;
            case Motif::ATTRACTION:
                text = "draws " + the_pieces(next, t.targets) + " onto " + square_to_string(Square(std::countr_zero(t.targets)));
                break;
            case Motif::CAPTURING_DEFENDER: text = "takes the piece that guarded " + the_pieces(next, t.targets); break;
            case Motif::INTERFERENCE: text = "cuts off the defence of " + the_pieces(next, t.targets); break;
            case Motif::CLEARANCE: text = "clears the way for another piece"; break;
            case Motif::X_RAY: text = "takes back through the enemy piece (an x-ray)"; break;
            case Motif::INTERMEZZO: text = "is an in-between move, played before taking back"; break;
            case Motif::PROMOTION:
                if (!has(Motif::UNDER_PROMOTION, t.ply)) text = "promotes the pawn";
                break;
            case Motif::UNDER_PROMOTION:
                text = std::string("promotes to a ") + piece_word(line[t.ply].promotion_type()) + ", not a queen";
                break;
            default:
                if (int(t.motif) > int(Motif::MATE) && int(t.motif) < int(Motif::FORK) && motif_is_reliable(t.motif)) {
                    if (story.mateName.empty()) {
                        // "a back-rank mate", "an Arabian mate", "Boden's mate": names
                        // after people and places keep their capital.
                        std::string name = motif_name(t.motif);
                        const bool proper = name.find("'s") != std::string::npos || t.motif == Motif::ARABIAN_MATE
                            || t.motif == Motif::VUKOVIC_MATE || t.motif == Motif::BALESTRA_MATE;
                        if (!proper) name[0] = char(std::tolower(static_cast<unsigned char>(name[0])));
                        const bool vowel = std::string("aeiouAEIOU").find(name[0]) != std::string::npos;
                        if (name.find("'s") == std::string::npos) name = (vowel ? "an " : "a ") + name;
                        story.mateName = name;
                        story.mateMotif = t.motif;
                    }
                }
                break;
        }
        if (text.empty()) continue;
        clauses.push_back({t.ply, afterIt, text, t});
    }

    // One sentence per move: "17. Rxf8+ gives up material on purpose and
    // draws the king onto f8". At most three.
    std::vector<bool> used(clauses.size());
    for (std::size_t i = 0; i < clauses.size() && story.how.size() < 3; ++i) {
        if (used[i]) continue;
        std::vector<std::string> parts;
        for (std::size_t j = i; j < clauses.size(); ++j)
            if (!used[j] && clauses[j].ply == clauses[i].ply && clauses[j].after == clauses[i].after) {
                used[j] = true;
                parts.push_back(clauses[j].text);
                story.named.push_back(clauses[j].tactic);
            }
        std::string joined;
        for (std::size_t k = 0; k < parts.size(); ++k)
            joined += (k == 0 ? "" : k + 1 == parts.size() ? " and " : ", ") + parts[k];
        const std::string m = move_text(clauses[i].ply);
        story.how.push_back(clauses[i].after ? "after " + m + ", " + joined : m + " " + joined);
    }
    return story;
}
