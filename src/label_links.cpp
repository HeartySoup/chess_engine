#include "label_links.h"

#include <algorithm>
#include <bit>

#include "back_rank.h"
#include "move_facts.h"
#include "movegen.h"
#include "sacrifice.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
constexpr int A_PAWN = 90;
int value_of(const Board& b, Square s) { return VALUE[int(type_of(b.piece_on(s)))]; }
Bitboard attacks_from(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
bool has(const Board& b, BoardLabel::Kind kind, Square s) {
    const std::vector<BoardLabel> all = board_labels(b);
    return std::any_of(all.begin(), all.end(), [&](const BoardLabel& l) { return l.kind == kind && l.square == s; });
}
// Where the king or a piece next to it could be hit.
Bitboard around(Square k) { return king_attacks(k) | square_bb(k); }

struct Step {
    const Board& at;      // before the move
    const Board& after;
    Move m;
    Color us;
};
struct Found { LabelLink::Kind kind = LabelLink::NONE; std::string does; bool weak = false; };  // weak: too little to be told about a later move

// What one own move does about the label, while its piece is still in place.
Found what_it_does(const Step& t, const BoardLabel& l) {
    const Square s = l.square, to = t.m.to();
    const Color us = t.us, them = opposite(us);
    const Bitboard at = square_bb(s);
    const bool empty = l.kind == BoardLabel::WEAK_SQUARE || l.kind == BoardLabel::FORK_SQUARE;
    const Color owner = empty ? opposite(l.good) : color_of(t.at.piece_on(s));
    const PieceType mover = type_of(t.at.piece_on(t.m.from()));
    const std::string piece = word_of(mover);

    const bool as_told = !l.moves.empty() && t.m == l.moves[0];
    if (l.kind == BoardLabel::FORK_SQUARE) {
        if (to == s) return l.good == us ? Found{as_told ? LabelLink::USES : LabelLink::GOES, as_told ? "attacks both at once" : "goes there"} : Found{LabelLink::GOES, "puts the " + piece + " there first", true};
        if (l.good == them) {
            if (square_bb(t.m.from()) & l.squares) return {LabelLink::MOVES, "gets the " + piece + " out of the fork", true};
            if (t.m.is_capture() && !l.moves.empty() && to == l.moves[0].from()) return {LabelLink::TAKES, "takes the piece that could go there", true};
            if (exchange_on_paper(t.at, s, us) == 0 && count_attackers(t.after, s, us) > count_attackers(t.at, s, us)) return {LabelLink::HELPS, "guards that square", true};
        }
        return {};
    }
    if (empty) {
        // To trade something off there isn't to use the square.
        if (t.m.is_capture() && (t.after.attackers_to(s) & t.after.pieces(them))) return {};
        if (l.good == us && to == s && mover != PAWN) return {LabelLink::GOES, "puts the " + piece + " there"};
        if (l.good == them && to == s && mover != PAWN) return {LabelLink::GOES, "puts the " + piece + " there first", true};
        return {};
    }

    // --- Theirs ---
    if (owner == them) {
        if (to == s) {
            const bool even = exchange_on_paper(t.after, s, them) >= value_of(t.at, s) - 10 && exchange_on_paper(t.after, s, them) > 0;
            if (gives_up(t.at, t.m)) return {LabelLink::TAKES, "gives up the " + piece + " for it"};
            return {LabelLink::TAKES, even ? "trades it off" : "takes it"};
        }
        // It should guard this square, and can't.
        if (l.kind == BoardLabel::PINNED || l.kind == BoardLabel::OVERWORKED) {
            const bool guards = (t.after.attackers_to(to) & at) != 0;
            const bool bound = !(t.after.pinned_pieces(them) & at) || !(line_bb(s, t.after.king_square(them)) & square_bb(to));
            if (guards && bound && exchange_on_paper(t.after, to, them) >= A_PAWN && exchange_on_paper(t.after, to, them, at) < A_PAWN) {
                if (l.kind == BoardLabel::PINNED) return {LabelLink::USES, "works because of that: the " + std::string(word_of(type_of(t.at.piece_on(s)))) + " can't take back" + ((t.after.pinned_pieces(them) & at) ? "" : " without losing what's behind it")};
                if (l.squares & square_bb(to)) return {LabelLink::USES, "takes one of the two things it guards"};
            }
            if (l.kind == BoardLabel::OVERWORKED && t.m.is_capture() && (l.squares & square_bb(to) & ~at)) return {LabelLink::USES, "takes one of the two things it guards"};
        }
        if (l.kind == BoardLabel::LINED_UP && as_told) return {LabelLink::USES, "attacks both"};
        if (l.kind == BoardLabel::UNSTABLE && as_told) return {LabelLink::ATTACKS, "chases it away"};
        if (l.kind == BoardLabel::FREE_FILE) {
            if ((mover == ROOK || mover == QUEEN) && !l.moves.empty() && file_of(to) == file_of(l.moves[0].to()) && file_of(t.m.from()) != file_of(to)) return {LabelLink::GOES, "takes that file first", true};
            return {};
        }
        if (l.kind == BoardLabel::PAWN_BREAK) {
            if (!l.moves.empty() && to == l.moves[0].to()) return {LabelLink::BLOCKS, "stands in its way", true};
            return {};
        }
        if (l.kind == BoardLabel::EXPOSED_KING) {
            if (t.after.in_check()) return {LabelLink::ATTACKS, "gives check"};
            const Bitboard ring = around(s);
            if (mover != PAWN && mover != KING && std::popcount(attacks_from(t.after, to) & ring) >= std::popcount(attacks_from(t.at, t.m.from()) & ring) + 2) return {LabelLink::ATTACKS, "brings the " + piece + " closer to it", true};
            return {};
        }
        if (l.kind == BoardLabel::BACK_RANK) {
            const Bitboard rank = them == WHITE ? RANK_1_BB : RANK_8_BB;
            if ((mover != ROOK && mover != QUEEN) || !(attacks_from(t.after, to) & rank)) return {};
            return t.after.in_check() ? Found{LabelLink::ATTACKS, "gives check there"} : (attacks_from(t.at, t.m.from()) & rank) ? Found{} : Found{LabelLink::ATTACKS, "aims at it"};
        }
        if (l.kind == BoardLabel::PASSED_PAWN && to == Square(int(s) + (them == WHITE ? 8 : -8))) return {LabelLink::BLOCKS, "stops it: the " + piece + " stands in its way"};
        // One attacker more (also from behind another piece).
        const int before = count_attackers(t.at, s, us), now = count_attackers(t.after, s, us);
        if (now > before) {
            const bool direct = (attacks_from(t.after, to) & at) != 0;
            const int guards = count_attackers(t.after, s, them);
            std::string does = direct ? (before ? "attacks it once more" : "attacks it") : "opens a line against it";
            if (l.kind == BoardLabel::TRAPPED && direct) does = "attacks it, and it has no safe square";
            else if (direct && value_of(t.after, to) < value_of(t.at, s)) does = l.kind == BoardLabel::STRONG ? "chases it away" : "attacks it with a " + piece;
            else if ((l.kind == BoardLabel::TARGET || l.kind == BoardLabel::WEAK_PAWN) && now > guards) does += ": " + std::to_string(now) + " against " + std::to_string(guards);
            // A line that opens somewhere is worth telling only about a real target.
            const bool aim = l.kind == BoardLabel::TARGET || l.kind == BoardLabel::PINNED || l.kind == BoardLabel::WEAK_PAWN || l.kind == BoardLabel::HANGING || l.kind == BoardLabel::BADLY_GUARDED;
            if (!direct && !aim) return {};
            return {LabelLink::ATTACKS, does, !direct};
        }
        // One protector less.
        if (t.m.is_capture() && (t.at.attackers_to(s) & square_bb(to))) return {LabelLink::ATTACKS, "takes a piece that protects it", true};
        return {};
    }

    // --- Its own ---
    const bool trouble = l.good == them;
    if (l.kind == BoardLabel::BACK_RANK) return back_rank(t.after, us) ? Found{} : Found{LabelLink::HELPS, mover == PAWN ? "gives the king a way out" : "ends that"};
    if (t.m.from() == s) {
        const int room = std::popcount(attacks_from(t.at, s) & ~t.at.pieces(us)), later = std::popcount(attacks_from(t.after, to) & ~t.after.pieces(us));
        if (l.kind == BoardLabel::TENSION) return t.m.is_capture() ? Found{LabelLink::MOVES, "takes with it"} : Found{LabelLink::MOVES, "moves it past", true};
        if (l.kind == BoardLabel::PAWN_BREAK) return as_told ? Found{LabelLink::USES, "plays it"} : Found{};
        if (l.kind == BoardLabel::FREE_FILE) return as_told || (!l.moves.empty() && file_of(to) == file_of(l.moves[0].to())) ? Found{LabelLink::USES, "takes the open file"} : Found{};
        if (l.kind == BoardLabel::LINED_UP) return {LabelLink::MOVES, "gets it off that line"};
        if (l.kind == BoardLabel::PASSED_PAWN || l.kind == BoardLabel::FUTURE_PASSER || l.kind == BoardLabel::CRAMPING || l.kind == BoardLabel::AT_KING) return {LabelLink::MOVES, "moves it forward"};
        if (l.kind == BoardLabel::EXPOSED_KING) return {LabelLink::MOVES, "moves the king away", true};
        if (!trouble && !t.m.is_capture() && !t.after.in_check()) return {};  // it just goes somewhere else
        if (!trouble) return {LabelLink::MOVES, t.m.is_capture() ? "uses it to take the " + (t.m.flag() == EP_CAPTURE ? std::string("pawn") : piece_on_text(t.at, to)) : "uses it to give check", true};
        if (t.m.is_capture()) return {LabelLink::MOVES, "takes on " + square_to_string(to) + " with it"};
        if (l.kind == BoardLabel::MISPLACED) {
            if (!l.moves.empty() && l.moves[0].to() == to) return {LabelLink::MOVES, "puts it on a better square"};
            return {LabelLink::MOVES, later > room ? "gives it more to do" : "moves it", later <= room};
        }
        if (l.kind == BoardLabel::STUCK) return later > room ? Found{LabelLink::MOVES, "gives it more to do"} : Found{LabelLink::MOVES, "moves it", true};
        if (l.kind == BoardLabel::PINNED) return {LabelLink::MOVES, "moves it out of the way"};
        if (l.kind == BoardLabel::WEAK_PAWN) return {LabelLink::MOVES, "moves it on", true};
        if (l.kind == BoardLabel::OVERWORKED || l.kind == BoardLabel::LOOSE) return {LabelLink::MOVES, "moves it", true};
        return {LabelLink::MOVES, "gets it away", l.kind == BoardLabel::UNSTABLE};
    }
    // Whoever attacks it is gone.
    if (trouble && t.m.is_capture() && t.m.flag() != EP_CAPTURE && (t.at.attackers_to(s) & t.at.pieces(them) & square_bb(to))) return {LabelLink::HELPS, "takes the " + std::string(word_of(type_of(t.at.piece_on(to)))) + " that attacks it", true};
    if (l.kind == BoardLabel::LINED_UP) {
        if ((l.squares & ~at & t.at.pieces(us)) & square_bb(t.m.from())) return {LabelLink::MOVES, "gets the " + piece + " behind it off that line", true};
        return {};
    }
    if (l.kind == BoardLabel::PAWN_BREAK) {
        if (!l.moves.empty() && count_attackers(t.after, l.moves[0].to(), us) > count_attackers(t.at, l.moves[0].to(), us)) return {LabelLink::HELPS, "prepares it", true};
        return {};
    }
    if (l.kind == BoardLabel::FREE_FILE || l.kind == BoardLabel::KINGS_GUARD || l.kind == BoardLabel::ATTACKER) return {};
    if (l.kind == BoardLabel::UNSTABLE) {
        if (!l.moves.empty() && t.at.piece_on(l.moves[0].to()) == NO_PIECE && t.after.piece_on(l.moves[0].to()) != NO_PIECE) return {LabelLink::HELPS, "keeps the pawn back", true};
        return {};
    }
    if (l.kind == BoardLabel::PASSED_PAWN || l.kind == BoardLabel::FUTURE_PASSER) {
        const Square next = Square(int(s) + (us == WHITE ? 8 : -8));
        if (to == next && t.m.is_capture()) return {LabelLink::HELPS, "takes what blocks it"};
        if (to == next || mover == KING) return {};
        if (!(t.after.pieces(us) & square_bb(next)) && count_attackers(t.after, next, us) > count_attackers(t.at, next, us)) return {LabelLink::HELPS, "supports its next step", true};
    }
    if (l.kind == BoardLabel::PINNED || l.kind == BoardLabel::OVERWORKED || l.kind == BoardLabel::TRAPPED) {
        if (!has(t.after, l.kind, s)) return {LabelLink::HELPS, l.kind == BoardLabel::PINNED ? "ends the pin" : l.kind == BoardLabel::OVERWORKED ? "takes one of its two jobs away" : "gives it a way out", true};
        return {};
    }
    if (l.kind == BoardLabel::STUCK) {
        if (std::popcount(attacks_from(t.after, s) & ~t.after.pieces(us)) >= std::popcount(attacks_from(t.at, s) & ~t.at.pieces(us)) + 2) return {LabelLink::HELPS, "gives it room", true};
        return {};
    }
    if (l.kind == BoardLabel::MISPLACED || l.kind == BoardLabel::EXPOSED_KING) return {};
    if (count_attackers(t.after, s, us) > count_attackers(t.at, s, us)) return {LabelLink::HELPS, "protects it", true};
    return {};
}

// "17. Nd4", at this point of the line.
std::string named(const Board& at, Move m) { return move_text(at, m); }

}  // namespace

LabelLink link_label(const Board& start, Color side, const std::vector<Move>& line, const BoardLabel& label, int moves) {
    LabelLink link;
    Board at = start;
    for (std::size_t i = 0; i < line.size() && int(i) < 2 * moves; ++i) {
        const Move m = line[i];
        Board after = at;
        after.make_move(m);
        if (at.side_to_move() == side) {
            if (const Found f = what_it_does({at, after, m, side}, label); f.kind != LabelLink::NONE && !(f.weak && i)) {
                link.kind = f.kind;
                link.when = int(i / 2);
                link.moves = {m};
                link.text = (i > 2 ? "Later " : i ? "Then " : "") + named(at, m) + " " + f.does + ".";
                // The best move may be the first step there.
                if (i && line[0].to() == m.from()) {
                    link.text = named(start, line[0]) + " is the first step, and " + (i > 2 ? "later " : "then ") + named(at, m) + " " + f.does + ".";
                    link.moves = {line[0], m};
                }
                return link;
            }
        }
        // It has left, or is gone.
        const Bitboard s = square_bb(label.square);
        if (label.kind != BoardLabel::WEAK_SQUARE && label.kind != BoardLabel::FORK_SQUARE && ((square_bb(m.from()) | square_bb(m.to())) & s)) break;
        at = after;
    }
    // Nothing is done about it: is there a reason?
    if (line.empty()) return link;
    const std::string best = named(start, line[0]), we = name_of(side);
    if (label.kind == BoardLabel::HANGING || label.kind == BoardLabel::BADLY_GUARDED) {
        link.text = label.good == side ? best + " is even better than taking it." : best + " is worth more than saving it.";
        link.kind = LabelLink::WAITS;
    }
    return link;
}

const char* link_name(LabelLink::Kind k) {
    constexpr const char* NAMES[] = {"none", "takes", "uses", "attacks", "blocks", "goes", "moves", "helps", "waits"};
    return NAMES[int(k)];
}
