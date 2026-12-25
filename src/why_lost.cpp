#include "why_lost.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "explain.h"
#include "notation.h"

namespace {
const char* word(PieceType t) {
    constexpr const char* WORDS[] = {"pawn", "knight", "bishop", "rook", "queen", "king"};
    return WORDS[t];
}
std::string the_piece_on(const Board& b, Square s) { return std::string("the ") + word(type_of(b.piece_on(s))) + " on " + square_to_string(s); }
std::string name_of(Color c) { return c == WHITE ? "White" : "Black"; }
std::string capital(std::string s) {
    s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
}  // namespace

Board passed_position(const Board& before) {
    // Set up anew: passing isn't a move that the engine could be told.
    Board b = before, result;
    b.make_null_move();
    result.set_fen(b.fen());
    return result;
}

Square lost_piece(const Board& start, const std::vector<Move>& line, int first) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};
    // Captures right after each other on one square are one trade. What does
    // each trade win, and which pieces does it take?
    struct Taken { int value; Square from; };
    struct Trade { Square on; int won = 0; std::vector<Taken> taken; std::vector<int> given; };
    std::vector<Trade> trades;
    Board b = start;
    bool going = false;
    for (int i = 0; i < int(line.size()); ++i) {
        const Move m = line[i];
        const bool ours = (i - first) % 2 == 0, some = m.is_capture() || m.is_promotion();
        if (some) {
            if (!going || trades.back().on != m.to()) trades.push_back({m.to()});
            Trade& t = trades.back();
            if (m.is_capture()) {
                const bool enPassant = m.flag() == EP_CAPTURE;
                const int value = VALUE[enPassant ? PAWN : type_of(b.piece_on(m.to()))];
                t.won += ours ? value : -value;
                if (ours) {
                    // Where did it come from?
                    Square s = enPassant ? Square(int(m.to()) + (b.side_to_move() == WHITE ? -8 : 8)) : m.to();
                    for (int j = i; j-- > first;) if (line[j].to() == s) s = line[j].from();
                    t.taken.push_back({value, s});
                } else t.given.push_back(value);
            }
            if (m.is_promotion()) t.won += (ours ? 1 : -1) * (VALUE[m.promotion_type()] - 100);
        }
        going = some;
        b.make_move(m);
    }
    // The first trade from which on the winning side stays ahead.
    int won = 0;
    std::vector<int> after;
    for (const Trade& t : trades) after.push_back(won += t.won);
    if (won < 100) return NO_SQUARE;
    int ahead = int(trades.size());
    while (ahead > 0 && after[ahead - 1] >= 100) --ahead;
    // A pawn that is taken before two knights are traded: it's about the pawn.
    // So what was given back for the same is left out, and the best remains.
    Trade& t = trades[ahead];
    for (int value : t.given) {
        const auto same = std::find_if(t.taken.begin(), t.taken.end(), [&](const Taken& x) { return x.value == value; });
        if (same != t.taken.end()) t.taken.erase(same);
    }
    const auto best = std::max_element(t.taken.begin(), t.taken.end(), [](const Taken& x, const Taken& y) { return x.value < y.value; });
    return best == t.taken.end() ? NO_SQUARE : best->from;
}

// Which move of the line takes the piece on `s`? -1 if none does.
static int when_taken(const Board& start, const std::vector<Move>& line, Square s) {
    Board b = start;
    const Color owner = color_of(b.piece_on(s));
    for (std::size_t i = 0; i < line.size(); ++i) {
        const Move m = line[i];
        if (b.side_to_move() == owner) { if (m.from() == s) s = m.to(); }
        else if (m.is_capture() && (m.flag() == EP_CAPTURE ? Square(int(m.to()) + (owner == WHITE ? 8 : -8)) : m.to()) == s) return int(i);
        b.make_move(m);
    }
    return -1;
}
bool is_taken(const Board& start, const std::vector<Move>& line, Square s) { return when_taken(start, line, s) >= 0; }

std::string how_won(const Board& before, Move last, const std::vector<Move>& line) {
    std::vector<Move> whole = {last};
    whole.insert(whole.end(), line.begin(), line.end());
    const LineStory story = tell(before, whole, 1);
    return story.how.empty() ? "" : capital(story.how[0]) + ".";
}

// All that can take on `s` in turn: also a rook behind a rook.
static Bitboard all_attackers(const Board& b, Square s) {
    Bitboard left = b.occupied(), found = 0;
    while (const Bitboard more = b.attackers_to(s, left) & left & ~found) {
        found |= more;
        left &= ~more;
    }
    return found;
}

std::string why_free(const Board& before, const std::vector<Move>& line) {
    if (line.empty() || !line[0].is_capture() || line[0].flag() == EP_CAPTURE) return "";
    constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
    const Square s = line[0].to();
    const Color us = before.side_to_move();
    const int guards = std::popcount(all_attackers(before, s) & before.pieces(opposite(us))), attackers = std::popcount(all_attackers(before, s) & before.pieces(us));
    const PieceType taken = type_of(before.piece_on(s)), by = type_of(before.piece_on(line[0].from()));
    if (!guards) return "Nothing protects " + the_piece_on(before, s) + ".";
    if (VALUE[by] < VALUE[taken]) return capital(the_piece_on(before, s)) + " can be taken by a " + word(by) + ".";
    if (attackers > guards) return capital(the_piece_on(before, s)) + " has more attackers than protectors.";
    return "";
}

std::optional<LossCause> why_possible(const Board& before, Move played, Move answer) {
    Board after = before;
    after.make_move(played);
    const Square goal = answer.to();
    if (played.flag() == KING_CASTLE || played.flag() == QUEEN_CASTLE || before.piece_on(goal) != NO_PIECE || after.piece_on(goal) != NO_PIECE) return std::nullopt;
    const Bitboard from = square_bb(played.from()), to = square_bb(played.to());
    const std::string moved = capital(the_piece_on(before, played.from())), piece = std::string("the ") + word(type_of(after.piece_on(answer.from())));
    if ((before.attackers_to(goal) & from) && !(after.attackers_to(goal) & to))
        return LossCause{LossCause::LEFT_SQUARE, NO_SQUARE, goal, moved + " was keeping " + piece + " out of " + square_to_string(goal) + "."};
    if (between_bb(answer.from(), goal) & from)
        return LossCause{LossCause::OPENED_WAY, NO_SQUARE, goal, moved + " was in the way of " + piece + " to " + square_to_string(goal) + "."};
    return std::nullopt;
}

std::optional<LossCause> why_lost(const Board& before, Move played, const std::vector<Move>& answer, const std::vector<std::vector<Move>>& passes) {
    Board after = before;
    after.make_move(played);
    const Color us = before.side_to_move(), them = opposite(us);
    std::vector<Move> whole = {played};
    whole.insert(whole.end(), answer.begin(), answer.end());
    const Square lost = lost_piece(before, whole, 1);
    if (lost == NO_SQUARE || after.piece_on(lost) == NO_PIECE) return std::nullopt;
    const bool moved = lost == played.to();
    const Square was = moved ? played.from() : lost;  // where it stood before
    const PieceType type = type_of(after.piece_on(lost));
    // What happens much later has more to do with the moves in between.
    constexpr int SOON = 4;
    if (when_taken(after, answer, lost) > SOON) return std::nullopt;

    // Would it be lost anyway, or something else?
    int anyway = 0, other = 0;
    bool soon = true;
    const Board passed = passes.empty() ? before : passed_position(before);
    for (const std::vector<Move>& line : passes) {
        const std::vector<Move> end = to_quiet_end(passed, line);
        if (material_won(passed, end, 0) < 100) continue;
        ++(lost_piece(passed, end, 0) == was ? anyway : other);
        soon = soon && when_taken(passed, end, was) <= SOON;
    }
    const bool always = !passes.empty() && anyway == int(passes.size());
    const auto cause = [&](LossCause::Kind kind, std::string text, Square other = NO_SQUARE) { return LossCause{kind, lost, other, text + "."}; };
    if (always) {
        if (!soon) return std::nullopt;
        const bool attacked = before.is_attacked(was, them);
        const std::string piece = the_piece_on(before, was);
        if (moved) return cause(LossCause::STILL_LOST, std::string("The ") + word(type) + (attacked ? " was under attack on " : " was in danger on ") + square_to_string(was) + ", but " + square_to_string(lost) + " isn't safe either");
        return cause(LossCause::IGNORED, attacked ? capital(piece) + " was already under attack" : name_of(them) + " was already threatening to win " + piece);
    }
    // Taken right where it went.
    if (moved && !answer.empty() && answer[0].to() == lost) {
        if (played.is_capture() && played.flag() != EP_CAPTURE) return cause(LossCause::TOOK_GUARDED, capital(the_piece_on(before, played.to())) + " was protected");
        return cause(LossCause::CAN_BE_TAKEN, std::string("The ") + word(type) + " can be taken on " + square_to_string(lost));
    }
    // The rest is only sure if passing would have kept it. And if passing loses
    // something else, there was a threat, and that may be what it's about.
    if (passes.empty() || anyway || other) return std::nullopt;
    if (moved) return cause(LossCause::NOT_SAFE, std::string("The ") + word(type) + " was safe on " + square_to_string(was) + ", but it isn't on " + square_to_string(lost));
    if (type_of(before.piece_on(lost)) != type) return std::nullopt;

    std::vector<LossCause> found;
    // (Castling moves the rook as well.)
    const bool castles = played.flag() == KING_CASTLE || played.flag() == QUEEN_CASTLE;
    const Square rook = !castles ? NO_SQUARE : Square(int(played.from()) + (played.flag() == KING_CASTLE ? 3 : -4));
    const Bitboard from = square_bb(played.from()) | (castles ? square_bb(rook) : 0), to = square_bb(played.to());
    const Bitboard guardsBefore = before.attackers_to(lost) & before.pieces(us), guardsAfter = after.attackers_to(lost) & after.pieces(us);
    if (const Bitboard left = guardsBefore & from; left && (castles || !(guardsAfter & to))) {
        const Square guard = Square(std::countr_zero(left));
        found.push_back(cause(LossCause::LEFT_GUARD, capital(the_piece_on(before, guard)) + " was protecting " + the_piece_on(before, lost), guard));
    }
    if (const Bitboard blocked = guardsBefore & ~guardsAfter & ~from) {
        const Square guard = Square(std::countr_zero(blocked));
        found.push_back(cause(LossCause::BLOCKED_GUARD, capital(the_piece_on(after, played.to())) + " now blocks " + the_piece_on(before, guard) + ", which was protecting " + the_piece_on(before, lost), guard));
    }
    if (const Bitboard opened = after.attackers_to(lost) & after.pieces(them) & ~before.attackers_to(lost)) {
        const Square attacker = Square(std::countr_zero(opened));
        found.push_back(cause(LossCause::OPENED_LINE, capital(the_piece_on(before, played.from())) + " was shielding " + the_piece_on(before, lost) + " from " + name_of(them) + "'s " + word(type_of(after.piece_on(attacker))) + " on " + square_to_string(attacker), attacker));
    }
    // What about the square that the answer goes to?
    if (found.empty() && !answer.empty())
        if (std::optional<LossCause> way = why_possible(before, played, answer[0])) {
            way->piece = lost;
            found.push_back(*way);
        }
    if (found.size() != 1) return std::nullopt;
    return found[0];
}
