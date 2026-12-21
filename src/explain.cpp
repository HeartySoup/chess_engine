#include "explain.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>

#include "movegen.h"
#include "notation.h"

int explain_variant = 0;
double explain_margin = 0.7;
double explain_scale = 1.0;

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

double win_chances(LineScore s) {
    if (s.mateIn) return s.mateIn > 0 ? 1 : -1;
    return wc_cp(s.cp * explain_scale);
}

bool is_only_move(LineScore best, const std::optional<LineScore>& second) {
    if (!second) return true;
    // A mate in one: whatever else there is, it doesn't matter much (and
    // several mates in one are all fine to name).
    if (best.mateIn == 1) return true;
    if (best.mateIn || second->mateIn || explain_variant == 1) return win_chances(best) > win_chances(*second) + explain_margin;
    // Lichess's test is for positions where the winner has 2 pawns or more.
    // Ours come from any game, so it's taken around the middle of the two
    // scores: the gap that counts is the same wherever the game stands.
    // (Lichess's own range, +2 to +6, asks for a gap of 4 to 5.5 pawns.)
    const double middle = (best.cp + second->cp) / 2.0;
    return wc_cp(best.cp - middle) > wc_cp(second->cp - middle) + explain_margin;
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

// "the knight on f6", or "the queen" / "the king" (there's only one, as a rule).
std::string the_piece(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    if (p == NO_PIECE) return "the piece on " + square_to_string(s);
    const PieceType t = type_of(p);
    std::string text = std::string("the ") + piece_word(t);
    if (t != KING && !(t == QUEEN && std::popcount(b.pieces(color_of(p), QUEEN)) == 1))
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
    return "wins " + won;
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

    if (is_mate(end)) {
        story.mateIn = (int(line.size()) - firstAttackerMove + 1) / 2;
    } else {
        // What each side lost of each kind of piece; the difference is what
        // was won (a pawn that promoted counts as lost, its new piece as won).
        int net[6] = {};
        for (int t = PAWN; t <= QUEEN; ++t) {
            const int theirs = std::popcount(start.pieces(defender, PieceType(t))) - std::popcount(end.pieces(defender, PieceType(t)));
            const int ours = std::popcount(start.pieces(attacker, PieceType(t))) - std::popcount(end.pieces(attacker, PieceType(t)));
            net[t] = theirs - ours;
        }
        if (material_won(start, line, firstAttackerMove) < 100) return story;
        std::string gains, losses;
        for (int t = QUEEN; t >= PAWN; --t) {
            if (net[t] > 0) gains += (gains.empty() ? "" : " and ") + count_of(PieceType(t), net[t]);
            if (net[t] < 0) losses += (losses.empty() ? "" : " and ") + count_of(PieceType(t), -net[t]);
        }
        if (gains.empty()) return story;
        story.won = losses.empty() ? gains : gains + " for " + losses;
    }

    std::vector<Tactic> found = find_tactics(start, line, firstAttackerMove);
    std::stable_sort(found.begin(), found.end(), [](const Tactic& a, const Tactic& c) { return a.ply < c.ply; });
    auto move_text = [&](int ply) { return line_to_san(before[ply], {line[ply]}); };
    auto has = [&](Motif m, int ply) {
        return std::any_of(found.begin(), found.end(), [&](const Tactic& t) { return t.motif == m && t.ply == ply; });
    };
    for (const Tactic& t : found) {
        if (t.ply < 0 || t.ply >= int(line.size())) continue;
        const std::string m = move_text(t.ply);
        const Board& after = before[t.ply + 1];
        const Board& next = before[std::min<int>(t.ply + 2, int(line.size()))];
        std::string text;
        switch (t.motif) {
            case Motif::FORK: text = m + " forks " + the_pieces(after, t.targets); break;
            case Motif::PIN: {
                const Square king = after.king_square(defender);
                const Bitboard pinned = t.targets & ~square_bb(king);
                if (pinned) text = "after " + m + ", " + the_pieces(after, pinned) + " is pinned to the king";
                break;
            }
            case Motif::SKEWER: text = m + " skewers " + the_pieces(after, t.targets); break;
            case Motif::DISCOVERED_CHECK:
                if (!has(Motif::DOUBLE_CHECK, t.ply)) text = m + " uncovers a check from " + the_piece(after, t.piece);
                break;
            case Motif::DISCOVERED_ATTACK:
                if (t.targets != square_bb(after.king_square(defender)))
                    text = m + " gets out of the way of " + the_piece(after, t.piece) + ", which now attacks " + the_pieces(after, t.targets);
                break;
            case Motif::DOUBLE_CHECK: text = m + " is a double check: the king has to move"; break;
            case Motif::HANGING_PIECE: text = m + " takes " + the_pieces(before[t.ply], t.targets) + ", which was left undefended"; break;
            case Motif::TRAPPED_PIECE: text = "after " + m + ", " + the_pieces(after, t.targets) + " is trapped: it has no safe square"; break;
            case Motif::SACRIFICE: text = m + " gives up material on purpose"; break;
            case Motif::DEFLECTION: text = m + " lures " + the_pieces(after, t.targets) + " away from what it guards"; break;
            case Motif::ATTRACTION:
                text = m + " draws " + the_pieces(next, t.targets) + " onto " + square_to_string(Square(std::countr_zero(t.targets)));
                break;
            case Motif::CAPTURING_DEFENDER: text = m + " takes the piece that guarded " + the_pieces(next, t.targets); break;
            case Motif::INTERFERENCE: text = m + " cuts off the defence of " + the_pieces(next, t.targets); break;
            case Motif::CLEARANCE: text = m + " clears the way for another piece"; break;
            case Motif::X_RAY: text = m + " takes back through the enemy piece (an x-ray)"; break;
            case Motif::INTERMEZZO: text = m + " is an in-between move, played before taking back"; break;
            case Motif::PROMOTION:
                if (!has(Motif::UNDER_PROMOTION, t.ply)) text = m + " makes a new queen";
                break;
            case Motif::UNDER_PROMOTION:
                text = m + " promotes to a " + piece_word(line[t.ply].promotion_type()) + ", not a queen";
                break;
            default:
                if (int(t.motif) > int(Motif::MATE) && int(t.motif) < int(Motif::FORK) && motif_is_reliable(t.motif)) {
                    std::string name = motif_name(t.motif);
                    name[0] = char(std::tolower(static_cast<unsigned char>(name[0])));
                    if (story.mateName.empty()) story.mateName = (name.find("'s") != std::string::npos ? "" : "a ") + name;
                }
                break;
        }
        if (text.empty()) continue;
        if (story.how.size() < 3) {
            story.how.push_back(text);
            story.named.push_back(t);
        }
    }
    return story;
}
