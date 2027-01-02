#include "recap.h"
#include "use_strength.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <optional>

#include "explain.h"
#include "king_first.h"
#include "king_danger.h"
#include "king_view.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "patterns.h"
#include "plan_story.h"
#include "plan_why.h"
#include "back_rank.h"
#include "build_up.h"
#include "sights.h"
#include "structures.h"
#include "swaps.h"
#include "sure_things.h"
#include "their_plan.h"
#include "trip.h"
#include "squares.h"
#include "vision.h"
#include "words.h"

namespace {


std::string bold(const std::string& move) { return "**" + move + "**"; }
std::string bold(const Board& b, Move m) { return bold(move_text(b, m)); }

const char* NUMBERS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};
std::string some(int n, const char* what) {
    if (n == 1) return std::string("a ") + what;
    return std::string(NUMBERS[std::min(n, 9)]) + " " + what + "s";
}

int count_of(Bitboard b) { return std::popcount(b); }
int count_of(const Board& b, Color c, PieceType t) { return count_of(b.pieces(c, t)); }

int value_of(PieceType t) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};
    return VALUE[int(t)];
}
int material_of(const Board& b, Color us) {
    int sum = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += value_of(t) * (count_of(b, us, t) - count_of(b, opposite(us), t));
    return sum;
}

// The move of the same piece to the same square, if it's still possible.
Move still(const Board& b, Move m) {
    MoveList legal;
    generate_legal_moves(b, legal);
    for (Move o : legal) if (o.from() == m.from() && o.to() == m.to()) return o;
    return Move();
}

std::string with_dot(std::string s) {
    if (!s.empty() && s.back() != '.' && s.back() != '!' && s.back() != '?') s += '.';
    return s;
}
bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }
void replace_all(std::string& s, const std::string& a, const std::string& b) {
    for (std::size_t at = 0; (at = s.find(a, at)) != std::string::npos; at += b.size()) s.replace(at, a.size(), b);
}

// "you'd be winning", "it would be about equal", "White would be winning".
std::string would_be(int state, const std::string& they) {
    if (state == 0) return "it would be about equal";
    if (state > 0) return std::string("you'd be ") + state_text(state);
    return they + " would be " + state_text(-state);
}
std::string is_now(int state, const std::string& they) {
    if (state == 0) return "it's about equal";
    if (state > 0) return std::string("you're ") + state_text(state);
    return they + " is " + state_text(-state);
}

// Is this worth telling as the idea of a move that isn't played (yet)? What it
// wins is told only where that is checked, and small preparations say nothing.
bool is_idea(const std::string& does) {
    for (const char* no : {"wins", "takes", "mates", "makes room for the", "opens a line", "brings the king closer", "gets the", "makes it harder", "clears the", "opens the"}) if (starts(does, no)) return false;
    return !does.empty() && does.find(" going to a") == std::string::npos && does.find(" going to h") == std::string::npos;
}

// Pieces of `c` that stand between their king and an attacker.
Bitboard pinned_of(const Board& b, Color c) {
    const Square k = b.king_square(c);
    Bitboard found = 0;
    for (const PieceType t : {BISHOP, ROOK, QUEEN})
        for (Bitboard p = b.pieces(opposite(c), t); p;) {
            const Square s = pop_lsb(p);
            if (!(piece_attacks(b.piece_on(s), s, 0) & square_bb(k))) continue;
            const Bitboard way = between_bb(s, k) & b.occupied();
            if (count_of(way) == 1) found |= way & b.pieces(c);
        }
    return found;
}

Bitboard squares_of(const std::vector<Move>& moves) {
    Bitboard s = 0;
    for (Move m : moves) s |= square_bb(m.to());
    return s;
}

// Is a piece traded in the first moves of the line? Which own move does it, and
// is it one of these pieces?
bool is_light(Square s) { return (file_of(s) + rank_of(s)) % 2 != 0; }
struct Trade { int when = -1; Move move; bool queens = false; };
Trade trade_in(const Board& start, const std::vector<Move>& line, std::size_t most) {
    Board at = start;
    for (std::size_t i = 0; i < line.size() && i < most; ++i) {
        const Move m = line[i];
        const PieceType gives = type_of(at.piece_on(m.from())), takes = m.is_capture() && m.flag() != EP_CAPTURE ? type_of(at.piece_on(m.to())) : PAWN;
        if (takes != PAWN && gives != PAWN && gives != KING && std::abs(value_of(gives) - value_of(takes)) < 100 && i + 1 < line.size() && line[i + 1].is_capture() && line[i + 1].to() == m.to())
            return {int(i), m, takes == QUEEN};
        at.make_move(m);
    }
    return {};
}

// What a move does, as the end of a sentence: "attacks the queen". Only what a
// player would say about it: opening a diagonal is rarely why a move is good.
std::string does_text(const Board& b, const std::vector<Move>& moves, Move last, std::size_t most, Bitboard* squares = nullptr) {
    std::vector<MoveFact> facts;
    for (const MoveFact& f : move_facts(b, moves[0], from(moves, 1), last))
        if (f.kind != MoveFact::OPENS && f.kind != MoveFact::MORE_ROOM && f.kind != MoveFact::CONNECTS && f.kind != MoveFact::HOLDS_BACK && f.text.find("opens the way") == std::string::npos) facts.push_back(f);
    // Not the same pawn twice: "attacks the pawn on e4 and challenges the pawn on e4".
    for (std::size_t i = 0; i < facts.size(); ++i) {
        if (facts[i].kind != MoveFact::ATTACKS || !starts(facts[i].text, "attacks the pawn on ") || facts[i].text.size() != 22) continue;
        const std::string pawn = facts[i].text.substr(8);
        const auto twice = std::find_if(facts.begin(), facts.end(), [&](const MoveFact& f) { return (f.kind == MoveFact::CHALLENGES || f.kind == MoveFact::OPEN_FILE) && f.text.find(pawn) != std::string::npos; });
        if (twice == facts.end()) continue;
        facts.erase(twice->kind == MoveFact::CHALLENGES ? twice : facts.begin() + i);
        break;
    }
    // To pin a piece is to attack it.
    if (const auto pin = std::find_if(facts.begin(), facts.end(), [](const MoveFact& f) { return f.kind == MoveFact::PINS && starts(f.text, "pins the "); }); pin != facts.end()) {
        const std::string attacked = "attacks " + pin->text.substr(5, pin->text.find(" to the ") - 5);
        std::erase_if(facts, [&](const MoveFact& f) { return f.kind == MoveFact::ATTACKS && f.text == attacked; });
    }
    std::string text = facts_text(facts, 30, most, squares);
    if (gives_up(b, moves[0])) {
        const std::string piece = word_of(type_of(b.piece_on(moves[0].from())));
        const bool taken = moves.size() < 2 || moves[1].to() == moves[0].to();
        // It isn't given up for nothing if it steps out of the way of a piece that attacks the queen.
        if (moves[0].is_capture() && moves[0].flag() != EP_CAPTURE)
            if (const Bitboard queen = b.pieces(opposite(b.side_to_move()), QUEEN)) {
                const Square at = lsb(queen);
                const Board after = played(b, {moves[0]});
                Bitboard by = after.piece_on(at) == b.piece_on(at) ? after.attackers_to(at) & ~b.attackers_to(at) & after.pieces(b.side_to_move()) : 0;
                while (by) if (const Square s = pop_lsb(by); s != moves[0].to())
                    return "takes the " + piece_on_text(b, moves[0].to()) + " and uncovers an attack on the " + piece_on_text(after, at) + " by the " + piece_on_text(after, s);
            }
        if (moves[0].is_capture() && moves[0].flag() != EP_CAPTURE) return (taken ? "gives up the " : "offers the ") + piece + " for the " + piece_on_text(b, moves[0].to());
    }
    for (const char* piece : {"queen", "rook", "bishop", "knight"}) {
        const std::string same = std::string("gets the ") + piece + " away from the " + piece;
        if (text == same || text == same + ", which was attacking it") text = std::string("gets the ") + piece + " to safety";
    }
    return text;
}
bool names_piece(const std::string& what) {
    for (const char* piece : {"queen", "rook", "bishop", "knight"}) if (const std::size_t at = what.find(piece); at != std::string::npos && at < what.find(" for ")) return true;
    return false;
}
std::vector<Move> first_of(const std::vector<Move>& moves, std::size_t most) { return {moves.begin(), moves.begin() + std::min(moves.size(), most)}; }
std::string comma(const std::string& s) { return s.empty() ? s : ", " + s; }

std::string either(Bitboard squares) {
    std::string s;
    for (int i = 0, n = count_of(squares); squares; ++i) s += (i == 0 ? "" : i + 1 == n ? " or " : ", ") + square_to_string(pop_lsb(squares));
    return s;
}

// A king move after which it can never castle.
bool ends_castling(const Board& b, Move m) {
    const int rights = b.side_to_move() == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO;
    return type_of(b.piece_on(m.from())) == KING && m.flag() != KING_CASTLE && m.flag() != QUEEN_CASTLE && (b.castling_rights() & rights);
}

// What a check leaves them.
std::string check_reply(const Board& after) {
    MoveList legal;
    generate_legal_moves(after, legal);
    Bitboard goes = 0;
    bool takes = false, blocks = false;
    for (Move m : legal) {
        if (type_of(after.piece_on(m.from())) == KING) goes |= square_bb(m.to());
        else if ((after.checkers() & square_bb(m.to())) || m.flag() == EP_CAPTURE) takes = true;
        else blocks = true;
    }
    if (legal.size() == 1) return "gives check, and there's only one answer: " + bold(after, *legal.begin());
    if (!takes && !blocks && count_of(goes) <= 3) return "gives check, and the king can only go to " + either(goes);
    std::string can = takes ? "take it" : "";
    if (blocks) can += can.empty() ? "block it" : goes ? ", block it" : " or block it";
    if (goes) can += std::string(can.empty() ? "" : " or ") + "move the king";
    return "gives check, and " + name_of(after.side_to_move()) + " has to " + can;
}

// What a king does where it goes: what it attacks there, and what it protects
// that needs it.
std::string king_step(const Board& b, Move m, Bitboard* squares) {
    const Color us = b.side_to_move();
    const Board after = played(b, {m});
    const Bitboard near = king_attacks(m.to());
    for (Bitboard p = near & after.pieces(opposite(us)) & ~after.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        if (count_attackers(after, s, opposite(us))) continue;
        *squares |= square_bb(s);
        return ", and it attacks the " + piece_on_text(after, s);
    }
    for (Bitboard p = near & after.pieces(us) & ~king_attacks(m.from()); p;) {
        const Square s = pop_lsb(p);
        if (count_attackers(after, s, opposite(us)) < count_attackers(after, s, us) || !count_attackers(after, s, opposite(us))) continue;
        *squares |= square_bb(s);
        return ", and it protects the " + piece_on_text(after, s);
    }
    return "";
}

// The last resort for a quiet move: what is different on the board after it, if
// that can be pointed at. Or nothing.
std::string bare_text(const Board& b, Move m, Bitboard* squares) {
    const Color us = b.side_to_move(), them = opposite(us);
    const Board after = played(b, {m});
    const Square from = m.from(), to = m.to();
    const Piece piece = after.piece_on(to);
    const PieceType type = type_of(piece);
    const Square king = after.king_square(us);
    // How many pieces stand between, and what a line leads to behind one of them.
    const auto between = [&](const Board& at, Square x, Square y) { return between_bb(x, y) & at.occupied(); };
    const auto looks = [](PieceType t, Square x, Square y) { return t != KNIGHT && t != PAWN && t != KING && (piece_attacks(make_piece(WHITE, t), x, 0) & square_bb(y)); };
    if (type == PAWN) {
        const Bitboard covers = pawn_attacks(us, to) & ~pawn_attacks_of(b, us) & ~b.pieces(us);
        for (Bitboard p = covers; p;) {
            const Square s = pop_lsb(p);
            const Bitboard by = b.attackers_to(s) & b.pieces(them) & ~b.pieces(PAWN) & ~b.pieces(KING);
            if (!by || b.piece_on(s) != NO_PIECE) continue;
            *squares |= square_bb(s) | by;
            return "takes " + square_to_string(s) + " away from " + whats_on(b, by);
        }
        // Air for the king.
        const Bitboard near = piece_attacks(make_piece(us, KING), king, 0), out = near & (us == WHITE ? RANK_1_BB << 8 : RANK_8_BB >> 8);
        const auto safe = [&](const Board& at) { Bitboard free = 0; for (Bitboard p = out & ~at.pieces(us); p;) { const Square s = pop_lsb(p); if (!(at.attackers_to(s) & at.pieces(them))) free |= square_bb(s); } return free; };
        if (rank_of(king) == (us == WHITE ? 0 : 7) && (out & square_bb(from)) && !safe(b) && safe(after)) {
            *squares |= square_bb(from);
            return "gives your king a way out on " + square_to_string(from) + ", so no check on the back rank can be mate";
        }
    }
    // Something that they attack gets one more protector.
    for (Bitboard p = piece_attacks(piece, to, after.occupied()) & after.pieces(us) & ~after.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        if ((b.attackers_to(s) & square_bb(from)) || !(after.attackers_to(s) & after.pieces(them))) continue;
        *squares |= square_bb(s);
        return b.attackers_to(s) & b.pieces(us) ? "gives the " + piece_on_text(after, s) + " another protector" : "protects the " + piece_on_text(after, s);
    }
    // Out of a line that is only blocked by one piece.
    if (type == KING || type == QUEEN)
        for (Bitboard p = b.pieces(them) & (type == KING ? b.pieces(QUEEN) | b.pieces(ROOK) | b.pieces(BISHOP) : b.pieces(ROOK) | b.pieces(BISHOP)); p;) {
            const Square s = pop_lsb(p);
            if (!looks(type_of(b.piece_on(s)), s, from) || count_of(between(b, s, from)) != 1 || looks(type_of(b.piece_on(s)), s, to)) continue;
            *squares |= square_bb(s) | between_bb(s, from);
            return "gets the " + std::string(word_of(type)) + " out of the line of the " + piece_on_text(b, s) + ", before the " + piece_on_text(b, lsb(between(b, s, from))) + " moves out of the way";
        }
    // Into a line with something big behind one piece.
    if (type == ROOK || type == BISHOP || type == QUEEN)
        for (Bitboard p = after.pieces(them, KING) | (type != QUEEN ? after.pieces(them, QUEEN) : 0); p;) {
            const Square s = pop_lsb(p);
            if (!looks(type, to, s) || looks(type, from, s) || count_of(between(after, to, s)) != 1) continue;
            *squares |= square_bb(s) | between_bb(to, s);
            return "lines up with the " + piece_on_text(after, s) + ", with only the " + piece_on_text(after, lsb(between(after, to, s))) + " in between";
        }
    if (type == ROOK)
        for (Bitboard p = after.pieces(us, PAWN) & file_bb(file_of(to)); p;) {
            const Square s = pop_lsb(p);
            if (file_of(from) == file_of(to) || (us == WHITE ? s < to : s > to) || between(after, to, s) || after.piece_on(Square(int(s) + (us == WHITE ? 8 : -8))) != NO_PIECE) continue;
            *squares |= square_bb(s);
            return "gets behind the pawn on " + square_to_string(s) + ", to support it when it goes forward";
        }
    // The way between the rooks is free.
    if (const Bitboard rooks = after.pieces(us, ROOK); count_of(rooks) == 2 && type != KING) {
        const Square x = lsb(rooks), y = Square(63 - std::countl_zero(rooks));
        if (rank_of(x) == rank_of(y) && (between_bb(x, y) & square_bb(from)) && !between(after, x, y)) { *squares |= rooks; return "clears the way between your rooks, so now they protect each other"; }
    }
    return "";
}
// What of ours needs watching: attacked at least as often as it's protected.
std::string needs_watching(const Board& after, Color us, Bitboard* squares) {
    Square worst = NO_SQUARE;
    for (Bitboard p = after.pieces(us) & ~after.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        const int hits = count_attackers(after, s, opposite(us));
        if (!hits || hits < count_attackers(after, s, us) || (worst != NO_SQUARE && value_of(type_of(after.piece_on(s))) <= value_of(type_of(after.piece_on(worst))))) continue;
        worst = s;
    }
    if (worst == NO_SQUARE) return "";
    *squares |= square_bb(worst);
    const Bitboard by = after.attackers_to(worst) & after.pieces(opposite(us));
    return "is a quiet move. What needs watching is your " + piece_on_text(after, worst) + ": " + whats_on(after, by) + (count_of(by) > 1 ? " attack it" : " attacks it") + ", and " + who_protects(after, worst);
}

// A move that does nothing big: the small thing it does, or where the piece is
// going. If there's neither, it says so.
std::string quiet_text(const Board& b, const std::vector<Move>& line, Move last, int state, Bitboard* squares) {
    const Move m = line[0];
    const PieceType piece = type_of(b.piece_on(m.from()));
    if (!b.in_check() && played(b, {m}).in_check()) {
        const Board after = played(b, {m});
        // (What such a check is often for.)
        return check_reply(after) + (line.size() > 1 && ends_castling(after, line[1]) ? ". After " + bold(after, line[1]) + " the king can't castle any more" : "");
    }
    if (b.in_check()) return piece == KING ? "simply steps out of the check" + king_step(b, m, squares) : m.is_capture() ? "takes the piece that gives check" : "blocks the check";
    // (A piece that is only chased on isn't on its way somewhere.)
    const bool chased = line.size() > 1 && (played(b, {m, line[1]}).attackers_to(m.to()) & played(b, {m, line[1]}).pieces(opposite(b.side_to_move())));
    if (line.size() > 2 && !chased && line[2].from() == m.to() && !line[2].is_capture() && line[2].to() != m.from()) {
        *squares |= square_bb(line[2].to());
        if (piece == PAWN) return "gets ready to push on to " + square_to_string(line[2].to());
        return "is the first half of a longer trip: the " + std::string(word_of(piece)) + " is on its way to " + square_to_string(line[2].to()) + comma(arrival_text(b, played(b, first_of(line, 3)), line[2].to()));
    }
    // Chased, but it wanted to go on anyway, and does something big there.
    if (line.size() > 2 && chased && line[2].from() == m.to() && !line[2].is_capture() && line[2].to() != m.from())
        if (const std::string there = arrival_text(b, played(b, first_of(line, 3)), line[2].to()); starts(there, "where it attacks")) {
            *squares |= square_bb(line[2].to());
            return "is on the way to " + square_to_string(line[2].to()) + ", " + there;
        } else if (played(b, first_of(line, 3)).in_check()) {
            *squares |= square_bb(line[2].to());
            return "is on the way to " + square_to_string(line[2].to()) + ", where it gives check";
        }
    std::vector<MoveFact> facts = move_facts(b, m, from(line, 1), last);
    std::erase_if(facts, [](const MoveFact& f) { return f.kind == MoveFact::MORE_ROOM; });
    const std::string small = facts_text(facts, 0, 1, squares);
    if (!small.empty()) return small;
    // (The small facts say more, and whoever asks looks at them next.)
    if (!small_facts(b, m).empty()) return "is a quiet move";
    if (const std::string bare = bare_text(b, m, squares); !bare.empty()) return bare;
    if (state < 0) if (const std::string watch = needs_watching(played(b, {m}), b.side_to_move(), squares); !watch.empty()) return watch;
    if (state <= -2) return "is a quiet move. You're the one under pressure, so the job is to hold everything together";
    return "is a quiet move. There's nothing to win right now, so you just make sure your pieces stand well";
}

// Three ways out of a check, and which of them are there.
std::string check_text(const Board& b) {
    MoveList legal;
    generate_legal_moves(b, legal);
    const Bitboard by = b.checkers();
    int takes = 0, blocks = 0;
    Bitboard goes = 0;
    for (Move m : legal) {
        if (type_of(b.piece_on(m.from())) == KING) goes |= square_bb(m.to());
        else if (by & square_bb(m.to()) || m.flag() == EP_CAPTURE) ++takes;
        else ++blocks;
    }
    std::string text = count_of(by) > 1 ? "It's a double check: only the king can move." : "The " + piece_on_text(b, lsb(by)) + " gives check.";
    if (legal.size() < 2) return text;
    std::vector<std::string> ways;
    if (takes) ways.push_back("take it");
    if (blocks) ways.push_back("put something in between");
    if (goes) ways.push_back("move the king to " + either(goes));
    if (count_of(by) > 1) return text + " It can go to " + either(goes) + ".";
    std::string can;
    for (std::size_t i = 0; i < ways.size(); ++i) can += (i == 0 ? "" : i + 1 == ways.size() ? " or " : ", ") + ways[i];
    return text + (ways.size() == 1 ? " All you can do is " : " You can ") + can + ".";
}

// The king is mated: who gives check, why can't it be taken, and what about the
// squares next to the king?
std::string mate_text(const Board& b) {
    const Color lost = b.side_to_move(), us = opposite(lost);
    const Square k = b.king_square(lost);
    const Bitboard by = b.checkers();
    if (!by || !is_over(b)) return "";
    if (count_of(by) > 1) return "it's a double check, so only moving the king would help, and it has no square left";
    const Square at = lsb(by);
    const std::string piece = piece_on_text(b, at);
    std::string text = "the " + piece + " gives check";
    if (king_attacks(k) & square_bb(at))
        if (const Bitboard guards = b.attackers_to(at) & b.pieces(us)) text += ", and the king can't take it, because the " + piece_on_text(b, lsb(guards)) + " protects it";
    const Bitboard own = king_attacks(k) & b.pieces(lost), covered = king_attacks(k) & ~b.pieces(lost) & ~square_bb(at);
    std::string rest;
    if (own) rest = name_of(lost) + "'s own " + (count_of(own) > 1 ? "pieces and pawns stand" : std::string(word_of(type_of(b.piece_on(lsb(own))))) + " stands") + " in the king's way on " + squares_text(own);
    if (covered) rest += (rest.empty() ? "" : ", and ") + std::string("your pieces cover ") + (count_of(covered) > 3 ? "all the other squares" : squares_text(covered));
    return rest.empty() ? text : text + ". " + capital(rest);
}

// A mate is the plan, and the only one: why the king is caught, what the moves are for, and
// how it ends. (In one move there's nothing to plan.)
std::vector<Recap::Part> mate_rows(const Board& start, const std::vector<Move>& line, int n) {
    std::vector<Recap::Part> rows;
    if (n < 2 || line.empty()) return rows;
    const Color us = start.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const Square k = start.king_square(them);
    const auto row = [&](const std::string& name, const std::string& text, Bitboard squares, const std::vector<Move>& moves) {
        if (text.empty()) return;
        Recap::Part p{Recap::Part::PLAN, "The longer plan", text, squares, moves};
        p.name = name, p.whole = true;
        rows.push_back(std::move(p));
    };
    // Where it could still go, as long as nobody does anything.
    const auto ways_out = [&](const Board& b) {
        const Square king = b.king_square(them);
        Bitboard out = 0;
        for (Bitboard t = king_attacks(king) & ~b.pieces(them); t;)
            if (const Square s = pop_lsb(t); !(b.attackers_to(s, b.occupied() & ~square_bb(king)) & b.pieces(us) & ~square_bb(s))) out |= square_bb(s);
        return out;
    };
    row("", "Checkmate " + they + "'s king on " + square_to_string(k) + ": it's mate in " + std::to_string(n) + ". Nothing else on the board matters any more, not even material.", square_bb(k), {});
    const Bitboard out = ways_out(start), own = king_attacks(k) & start.pieces(them);
    std::string caught = "The king has " + (out ? "only " + squares_text(out) + " to go to" : std::string("no safe square to go to"));
    if (count_of(out) > 2) caught = "Your pieces cover " + squares_text(king_attacks(k) & ~out & ~own) + " next to the king";
    if (count_of(own) > 1) caught += ", and " + they + "'s own pieces and pawns stand in its way on " + squares_text(own);
    if (count_of(out) <= 2 || count_of(king_attacks(k) & ~out & ~own) > 1) row("What it's built on", caught + ".", out | square_bb(k), {});
    // Each of your moves: a check, or what else it's good for?
    const std::size_t most = std::min(line.size(), std::size_t(2 * n - 1));
    std::vector<Board> at{start};
    for (std::size_t i = 0; i < most; ++i) at.push_back(played(at.back(), {line[i]}));
    std::size_t checks = most + (most % 2);  // from this move on there are only checks
    while (checks >= 2 && at[checks - 1].in_check()) checks -= 2;
    std::vector<std::string> steps, given;
    std::vector<Move> moves;
    for (std::size_t i = 0; i < most; i += 2) {
        // (What they put in the way only to live a little longer.)
        const Move m = line[i];
        if (i && m.is_capture() && line[i - 1].to() == m.to()) {
            if (const PieceType type = type_of(at[i].piece_on(m.to())); type != PAWN && (!line[i - 1].is_capture() || (line[i - 1].flag() != EP_CAPTURE && value_of(type) >= value_of(type_of(at[i - 1].piece_on(m.to()))) + 200))) given.push_back(word_of(type));
            continue;
        }
        if (i < checks && steps.size() < 2) {
            std::string does;
            if (m.is_capture() && type_of(at[i].piece_on(m.to())) != PAWN && m.flag() != EP_CAPTURE) does = "takes the " + piece_on_text(at[i], m.to());
            else if (const Bitboard gone = ways_out(at[i]) & ~ways_out(at[i + 1]) & ~square_bb(m.to()); !at[i + 1].in_check() && gone && at[i].king_square(them) == at[i + 1].king_square(them)) does = "gives no check, but it takes " + squares_text(gone) + " away from the king";
            if (!does.empty()) steps.push_back(bold(at[i], m) + " " + does + "."), moves.push_back(m);
        }
    }
    std::string how;
    for (const std::string& s : steps) how += (how.empty() ? "" : " ") + s;
    const bool ends = most == std::size_t(2 * n - 1) && is_over(at.back()) && at.back().in_check();
    if (checks + 2 < most) {
        const std::string never = "every move is a check, so " + they + " never gets time for anything else.";
        how += (how.empty() ? "" : " ") + (checks ? "From " + bold(at[checks], line[checks]) + " on " + never : capital(never));
        for (std::size_t i = checks; i < most; i += 2) moves.push_back(line[i]);
    }
    if (!given.empty() && given.size() < 3) {
        for (std::string& g : given) g = (g == "queen" ? "the " : "a ") + g;
        if (given.size() == 2 && given[0] == given[1]) given = {"two " + given[0].substr(2) + "s"};
        how += (how.empty() ? "" : " ") + they + " can only put it off by giving up " + listed(given) + ".";
    }
    if (n <= 4 && ends) how += (how.empty() ? "" : " ") + std::string("The whole way: ") + bold(line_to_san(start, first_of(line, most))) + ".";
    row("How", how, 0, moves);
    if (ends) if (const std::string why = mate_text(at.back()); !why.empty()) row("Where it leads", bold(at[most - 1], line[most - 1]) + " is mate: " + why + ".", square_bb(at.back().king_square(them)) | square_bb(line[most - 1].to()), {});
    return rows;
}

// Why a move that they wanted to play isn't possible after ours. The end of a
// sentence: " because your queen covers f1". Or nothing.
std::string why_not(const Board& after, Move wish, Move best) {
    const Color them = after.side_to_move();
    const Square to = wish.to();
    if (wish.flag() == KING_CASTLE || wish.flag() == QUEEN_CASTLE) {
        const Square k = wish.from();
        for (Bitboard way = between_bb(k, to) | square_bb(to); way;) {
            const Square s = pop_lsb(way);
            if (after.piece_on(s) != NO_PIECE && color_of(after.piece_on(s)) != them) return ", because your " + std::string(word_of(type_of(after.piece_on(s)))) + " stands in the way on " + square_to_string(s);
            if (const Bitboard by = after.attackers_to(s) & after.pieces(opposite(them))) return ", because your " + std::string(word_of(type_of(after.piece_on(lsb(by))))) + " covers " + square_to_string(s) + ", and a king can't castle across an attacked square";
        }
        return "";
    }
    const PieceType mover = type_of(after.piece_on(wish.from()));
    if (mover == PAWN && !wish.is_capture() && best.to() == to) return ", because your " + std::string(word_of(type_of(after.piece_on(to)))) + " stands there now";
    if (wish.is_capture() && best.from() == to) return ", because there's nothing left to take on " + square_to_string(to);
    if (between_bb(wish.from(), to) & square_bb(best.to())) return ", because your " + std::string(word_of(type_of(after.piece_on(best.to())))) + " stands in the way";
    if (pinned_of(after, them) & square_bb(wish.from())) return ", because that " + std::string(word_of(mover)) + " is pinned now";
    if (mover == KING && (after.attackers_to(to) & after.pieces(opposite(them)))) return ", because your " + std::string(word_of(type_of(after.piece_on(lsb(after.attackers_to(to) & after.pieces(opposite(them))))))) + " covers " + square_to_string(to);
    return "";
}

}  // namespace

int state_of(LineScore s) {
    if (s.mateIn) return s.mateIn > 0 ? 5 : -5;
    const int size = std::abs(s.cp), state = size < 30 ? 0 : size < 75 ? 1 : size < 150 ? 2 : size < 300 ? 3 : 4;
    return s.cp < 0 ? -state : state;
}
const char* state_text(int state) {
    constexpr const char* NAMES[] = {"about equal", "a bit better", "clearly better", "winning", "completely winning", "mating"};
    constexpr const char* BAD[] = {"about equal", "a bit worse", "clearly worse", "losing", "completely lost", "getting mated"};
    return state >= 0 ? NAMES[std::min(state, 5)] : BAD[std::min(-state, 5)];
}

std::string to_you(std::string text, Color us) {
    const std::string we = name_of(us);
    const bool first = starts(text, we.c_str());
    constexpr const char* PAIRS[][2] = {{" has ", " have "}, {" is ", " are "}, {" wants ", " want "}, {" plays ", " play "}, {" wins ", " win "}, {" gets ", " get "}, {" needs ", " need "}, {" can ", " can "}};
    replace_all(text, "pawn of " + we + "'s own ", "pawn of your own ");
    replace_all(text, "pawn of " + we + "'s ", "pawn of yours ");
    replace_all(text, we + "'s on ", "yours on ");
    // Compared with a number, or with all of them: "White's 7, yours 6", "both of yours together".
    for (char n = '0'; n <= '9'; ++n) replace_all(text, we + "'s " + n, std::string("yours ") + n);
    replace_all(text, we + "'s together ", "yours together ");
    replace_all(text, we + "'s ", "your ");
    for (const auto& p : PAIRS) replace_all(text, we + p[0], std::string("you") + p[1]);
    return first ? capital(text) : text;
}

MaterialText material_text(const Board& b, Color us) {
    int d[5];
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) d[int(t)] = count_of(b, us, t) - count_of(b, opposite(us), t);
    const int pawns = d[PAWN], knights = d[KNIGHT], bishops = d[BISHOP], minors = knights + bishops, rooks = d[ROOK], queens = d[QUEEN];
    MaterialText found;
    found.value = 9 * queens + 5 * rooks + 3 * minors + pawns;
    if (!pawns && !minors && !rooks && !queens) { found.text = "Material is even"; return found; }

    std::vector<std::string> more, less;
    const auto put = [&](int n, const char* what) { if (n) (n > 0 ? more : less).push_back(some(std::abs(n), what)); };
    put(queens, "queen");
    put(rooks, "rook");
    // A bishop for a knight is no difference: only what is left of them counts.
    const auto one_kind = [&] { return knights == 0 || bishops == 0 || (knights > 0) == (bishops > 0); };
    if (minors && one_kind()) { put(knights, "knight"); put(bishops, "bishop"); }
    else put(minors, minors == 1 || minors == -1 ? (std::abs(bishops) > std::abs(knights) ? "bishop" : "knight") : "minor piece");
    put(pawns, "pawn");

    if (!queens && std::abs(rooks) == 1 && minors == -rooks) {
        const bool up = rooks > 0;
        const std::string other = one_kind() ? (knights ? "knight" : "bishop") : "minor piece";
        found.text = std::string("You're ") + (up ? "up" : "down") + " the exchange (a rook for a " + other + ")";
        const int extra = up ? pawns : -pawns;  // for whoever has the rook
        if (extra > 0) found.text += std::string(up ? ", and " : ", and also ") + some(extra, "pawn");
        if (extra < 0) found.text += std::string(up ? ", but down " : ", but up ") + some(-extra, "pawn");
        return found;
    }
    if (less.empty()) found.text = "You're up " + listed(more);
    else if (more.empty()) found.text = "You're down " + listed(less);
    else if (found.value > 0.5) found.text = "You're up " + listed(more) + " for " + listed(less);
    else if (found.value < -0.5) found.text = "You're down " + listed(less) + ", with " + listed(more) + " for it";
    else found.text = "You have " + listed(more) + " for " + listed(less) + ", which is about even";
    return found;
}

Recapper::Recapper(const Board& start_, std::vector<PlanLine> seen_) : start(start_), seen(std::move(seen_)) {
    std::erase_if(seen, [&](const PlanLine& l) { return l.moves.empty() || !is_legal(start, l.moves[0]); });
    try { explain(); finished = true; } catch (const Missing&) {}
}

const std::vector<PlanLine>& Recapper::ask(const Board& at, int lines, int nodes) {
    const std::string key = at.fen() + "|" + std::to_string(lines) + "|" + std::to_string(nodes);
    const auto known = answers.find(key);
    if (known != answers.end()) return known->second;
    wanted = {at, lines, nodes};
    throw Missing();
}

const std::vector<PlanLine>& Recapper::best_lines() {
    if (!merged.empty()) return merged;
    const std::vector<PlanLine>& own = ask(start, 4, WIDE);
    std::vector<PlanLine> all = seen;
    if (all.empty()) all = {ask(start, 1, DEEP)[0]};
    // Lines are cut short sometimes. Then look where the first one ends.
    if (!seen.empty() && all[0].moves.size() < 8 && !all[0].score.mateIn) {
        const Board end = played(start, all[0].moves);
        if (!is_over(end)) {
            const std::vector<Move>& rest = ask(end, 1, LOOK)[0].moves;
            all[0].moves.insert(all[0].moves.end(), rest.begin(), rest.end());
        }
    }
    // The others are at most as good as the last one of the longer look: else
    // they would have been in it.
    for (const PlanLine& l : own)
        if (std::none_of(all.begin(), all.end(), [&](const PlanLine& a) { return a.moves[0] == l.moves[0]; })) all.push_back(l);
    for (std::size_t i = 1; i < all.size(); ++i) if (points(all[i].score) > points(all[i - 1].score)) all[i].score = all[i - 1].score;
    return merged = all;
}

void Recapper::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.lines) + "|" + std::to_string(wanted.nodes)] = lines;
    if (lines.empty() || lines[0].moves.empty()) { finished = true; return; }
    try { explain(); finished = true; } catch (const Missing&) {}
}

double Recapper::progress() const {
    double nodes = 0;
    for (const auto& [key, lines] : answers) nodes += std::stod(key.substr(key.rfind('|') + 1));
    return finished ? 1 : std::min(0.97, nodes / (WIDE + (seen.empty() ? DEEP : 0) + 9.0 * LOOK));
}

void Recapper::add(Recap::Part::Kind kind, std::string heading, std::string text, Bitboard squares, std::vector<Move> moves) {
    text = to_you(text, start.side_to_move());  // "Black's king" is yours
    for (std::size_t at = 1; (at = text.find(". your ", at)) != std::string::npos; ++at) if (text[at - 1] != '.') text[at + 2] = 'Y';
    if (!text.empty() && text[0] == ' ') text.erase(0, 1);  // (put together from sentences that go on)
    found.parts.push_back({kind, std::move(heading), std::move(text), squares, std::move(moves)});
}

void Recapper::explain() {
    found = {};
    claimed.clear();
    threat = wished = followUp = found.threat = Move();
    given.reset();
    lessonTold = false;
    threatCost = 0;
    stopped = wins = greedy = false;
    lasts = true;
    found.start = start;
    if (is_over(start)) { found.over = true; found.title = "The game is over here: there's nothing to plan."; return; }
    const std::vector<PlanLine>& wide = best_lines();
    found.score = wide[0].score;
    found.line = wide[0].moves;
    bestPoints = points(wide[0].score);
    secondPoints = wide.size() > 1 ? points(wide[1].score) : 0;
    const Move best = found.line[0], last = start.moves_made() > 0 ? start.last_move() : Move();
    takesBack = best.is_capture() && !last.is_null() && last.is_capture() && last.to() == best.to();
    if (!is_over(played(start, {best}))) choose_line();
    // Lines are cut short sometimes. Then look on where it ends.
    for (int i = 0; i < 2 && found.line.size() < 7 && !found.score.mateIn; ++i) {
        const Board end = played(start, found.line);
        if (is_over(end)) break;
        const std::vector<Move>& rest = ask(end, 1, LOOK)[0].moves;
        found.line.insert(found.line.end(), rest.begin(), rest.end());
    }
    tell_stand();
    tell_last();
    tell_threat();
    tell_move();
    tell_as_good();
    tell_next();
    tell_others();
    tell_lesson();
    // (Nobody looks for a trade when there's a checkmate.)
    if (found.materialValue >= LEAD && found.score.mateIn == 0 && trade_in(start, found.line, 5).when < 0)
        for (std::size_t i = 1; i < wide.size() && found.trade.is_null(); ++i)
            if (points(wide[i].score) >= bestPoints - SAME && trade_in(start, wide[i].moves, 1).when == 0) {
                // (A longer look at it has to agree.)
                const Move m = wide[i].moves[0];
                const Board after = played(start, {m});
                if (is_over(after) || points(flipped(ask(after, 1, LOOK)[0].score)) < bestPoints - SAME) continue;
                found.trade = m;
                claimed.push_back({RecapClaim::TRADE, {m}});
            }
}

// How the game goes on. Of moves that are equally good, a person plays the one
// that doesn't give up a rook on the way.
void Recapper::choose_line() {
    const Move best = found.line[0];
    const Board after = played(start, {best});
    const PlanLine& reply = ask(after, 1, LOOK)[0];
    bestPoints = std::min(bestPoints, points(flipped(reply.score)));
    if (!seen.empty()) return;  // the longer look knows better, and it's the line next to the board
    found.line = joined(best, reply.moves);
    if (found.line.size() < 3 || found.score.mateIn) return;
    const std::vector<Move> two{best, found.line[1]};
    const Board then = played(start, two);
    if (is_over(then)) return;
    const std::vector<PlanLine>& ways = ask(then, 3, LOOK);
    std::size_t way = 0;
    if (gives_up(then, ways[0].moves[0]))
        for (std::size_t i = ways.size(); i-- > 1;)
            if (points(ways[i].score) >= points(ways[0].score) - SAME && !gives_up(then, ways[i].moves[0])) way = i;
    found.line = two;
    found.line.insert(found.line.end(), ways[way].moves.begin(), ways[way].moves.end());
}

void Recapper::tell_stand() {
    const Color us = start.side_to_move();
    const MaterialText m = material_text(start, us);
    const int state = state_of(found.score);
    found.materialValue = m.value;
    found.material = m.text;
    const std::string they = name_of(opposite(us));
    if (takesBack) {
        // Not settled yet: count when it's taken back.
        const Board after = played(start, {found.line[0]});
        if (std::abs(material_text(after, us).value) < std::abs(m.value) || m.value < 0) {
            const MaterialText then = material_text(after, us);
            found.materialValue = then.value;
            Board before = start;
            before.undo_move();
            const Piece lost = before.piece_on(start.last_move().to());
            found.material = they + " has just taken " + (lost == NO_PIECE ? "a pawn" : "the " + piece_on_text(before, start.last_move().to())) + ", so you take back. After that " + (starts(then.text, "Material") ? "material is even" : "you" + then.text.substr(3));
        }
    }
    const double v = found.materialValue;
    std::string t;
    if (state == 5) t = v < -0.5 ? ", but that doesn't matter: you have a forced checkmate" : ", and it gets better: you have a forced checkmate";
    else if (state == -5) t = v > 0.5 ? ", but " + they + " has a forced checkmate, so all you can do is hold out" : ", and " + they + " has a forced checkmate. All you can do is hold out";
    else if (v >= 0.5) t = state >= 2 ? std::string(", and you're ") + state_text(state) : state == 1 ? ", but it's closer than that sounds: you're only a bit better" : state == 0 ? ", but " + they + " has enough for it: the position is about equal" : std::string(", and still you're ") + state_text(state);
    else if (v <= -0.5) t = state <= -1 ? std::string(", and you're ") + state_text(state) : state == 0 ? ", but you have enough for it: the position is about equal" : std::string(threat.is_null() && wins ? ", but it's your move, and that changes everything: you're " : found.material.find(", but ") != std::string::npos ? ". Don't worry, though: you're actually " : ", but don't worry: you're actually ") + state_text(state);
    else t = state == 0 ? ", and so is the position" : state > 0 ? std::string(", but you're ") + state_text(state) : std::string(", but you're ") + state_text(state);
    // Better, and nobody has more: is it only because it's your move? Then
    // passing would make it go away.
    if (v > -0.5 && v < 0.5 && state > 0 && state < 5 && !start.in_check() && !takesBack)
        if (const Board free = pass_from(start); !is_over(free)) {
            const LineScore pass = flipped(ask(free, 1, LOOK)[0].score);
            if (state_of(pass) <= 0 && bestPoints - points(pass) >= 1.5 * THREAT) {
                t = std::string(", but it's your move, and that makes the difference: you're ") + state_text(state);
                claimed.push_back({RecapClaim::TEMPO, {Move()}});
            }
        }
    if (v > -0.5 && v < 0.5 && state == 0 && !starts(found.material, "Material")) t = ", and the position is about equal";
    // A rook against two pieces: the count says little about who is better.
    if (const auto r = rook_for_two(start); r && std::abs(state) < 5 && !takesBack) {
        const std::string has = r->pawns > 0 ? "a rook and " + some(r->pawns, "pawn") : "a rook";
        const std::string pieces = found.material.find("two knights") != std::string::npos ? "two knights" : found.material.find("two bishops") != std::string::npos ? "two bishops" : "two pieces";
        const std::string more = r->pawns < 0 ? " and " + some(-r->pawns, "pawn") : "";
        found.material = r->rook == us ? "You have " + has + " for " + pieces + more : "You have " + pieces + more + " for " + has;
        const int usual = (r->pawns <= 1 ? -1 : r->pawns == 2 ? 0 : 1) * (r->rook == us ? 1 : -1);
        const std::string stands = state == 0 ? "the position is about equal" : std::string("you're ") + state_text(state);
        const bool fits = (state > 0) == (usual > 0) && (state < 0) == (usual < 0);
        t = ". " + capital(worth_text(*r)) + (fits ? ", and " : ", but ") + stands;
    }
    if (found.material.find(", but ") != std::string::npos && starts(t, ", but you're ")) t = ". All in all, you're " + t.substr(13);
    found.verdict = t;
    add(Recap::Part::STAND, Recap::BOARD, found.material + t + ".");
    claimed.push_back({RecapClaim::STANDS, {}, state});
}

// The first question of all: what did their last move do?
void Recapper::tell_last() {
    if (start.moves_made() == 0 || takesBack) return;
    const Move last = start.last_move();
    if (last.is_null()) return;
    Board before = start;
    before.undo_move();
    Bitboard squares = square_bb(last.to());
    std::string does = start.in_check() ? "gives check" : short_clause(does_text(before, joined(last, found.line), before.moves_made() > 0 ? before.last_move() : Move(), 1, &squares));
    if (does.empty())
        if (const std::vector<SmallFact> small = small_facts(before, last); !small.empty()) does = to_you(small[0].text, start.side_to_move()), squares |= small[0].squares;
    if (starts(does, "wins ")) does = "takes" + does.substr(4);
    // A piece that is moved away goes somewhere, too.
    if (starts(does, "gets the ") && does.find(" and ") == std::string::npos)
        for (const SmallFact& f : small_facts(before, last)) {
            if (f.kind != SmallFact::PRESSES && f.kind != SmallFact::AT_KING) continue;
            does += ", and now it " + to_you(f.text, start.side_to_move());
            if (f.kind == SmallFact::PRESSES && (piece_attacks(start.piece_on(start.king_square(start.side_to_move())), start.king_square(start.side_to_move()), 0) & f.squares)) does += ", right next to your king";
            squares |= f.squares;
            break;
        }
    std::string text = does.empty() ? "" : bold(before, last) + " " + does + ".";
    // Every move leaves something, too: a square that this piece covered. It's
    // told if the best move goes there, and wouldn't have been good before.
    const Move best = found.line[0];
    const Square left = best.to();
    const Piece mover = before.piece_on(last.from());
    bool uses = false;
    if (!start.in_check() && !best.is_null() && left != last.to() && start.piece_on(last.to()) == mover && (piece_attacks(mover, last.from(), before.occupied()) & square_bb(left)) && !(piece_attacks(mover, last.to(), start.occupied()) & square_bb(left))) {
        const Board earlier = pass_from(before);
        if (is_legal(earlier, best) && !earlier.in_check() && !is_over(earlier)) {
            const Board then = played(earlier, {best});
            const double could = points(ask(earlier, 1, LOOK)[0].score), it = is_over(then) ? 1 : points(flipped(ask(then, 1, LOOK)[0].score));
            if (could - it >= THREAT && !is_over(then) && ask(then, 1, LOOK)[0].moves[0].to() == left) {
                uses = true;
                text = (text.empty() ? bold(before, last) + " leaves " : text + " But it leaves ") + square_to_string(left) + " alone: from " + square_to_string(last.from()) + " the " + word_of(type_of(mover)) + " covered it.";
                squares |= square_bb(left);
                claimed.push_back({RecapClaim::LEFT, {best}});
            }
        }
    }
    if (text.empty()) return;
    add(Recap::Part::NOTICE, Recap::BOARD, text, squares);
    found.parts.back().name = name_of(opposite(start.side_to_move())) + "'s last move";
    found.parts.back().good = false;
    found.left = uses;
}

void Recapper::tell_threat() {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    if (start.in_check()) {
        add(Recap::Part::THREAT, "First things first", check_text(start), start.checkers() | square_bb(start.king_square(us)));
        return;
    }
    if (found.score.mateIn > 0) return;
    const Board free = pass_from(start);
    if (is_over(free)) return;
    // (If it's only just a threat, a longer look decides whether it is one.)
    const double cost = bestPoints - points(flipped(ask(free, 1, LOOK)[0].score));
    const PlanLine& pass = ask(free, 1, cost >= THREAT && cost < 1.8 * THREAT ? 4 * LOOK : LOOK)[0];
    threatCost = bestPoints - points(flipped(pass.score));
    const Move wish = pass.moves[0];
    if (threatCost < THREAT) {
        found.quiet = true;
        // Nothing to stop. But it still helps to know what they are up to.
        // (If it wins something and still doesn't cost much, something else is going on.)
        if (!takesBack && !pass.score.mateIn && !found.score.mateIn && !wish.is_null()) given = offer_of(free, pass.moves, pass.score);
        if (given && given->what.why != Sacrifice::KING) given.reset();
        if (given) {
            wished = wish;
            add(Recap::Part::WISH, "What " + they + " wants", "Nothing you have to stop at once, but there's an idea to know about: " + bold(free, wish) + "." + offer_text(free, *given, {Move()}), given->what.squares, {wish});
            claimed.push_back({RecapClaim::CALM, {Move()}});
            return;
        }
        // Lost anyway, but a mate has to be told.
        if (!takesBack && !found.score.mateIn && pass.score.mateIn > 0 && !wish.is_null()) {
            const int in = pass.score.mateIn;
            add(Recap::Part::WISH, "What " + they + " wants", they + " wants to play " + bold(free, wish) + (in == 1 ? ", and that's checkmate." : ", which starts a checkmate in " + std::to_string(in) + "."), square_bb(wish.to()) | square_bb(start.king_square(us)), {wish});
            claimed.push_back({RecapClaim::WISH, {Move(), wish}});
            return;
        }
        const std::string does = takesBack || pass.score.mateIn || found.score.mateIn ? "" : purpose_text(free, pass.moves, 26);
        if (!is_idea(does)) {
            if (takesBack || pass.score.mateIn || found.score.mateIn) return;
            // It takes something, and all that spares you is that the game is
            // decided anyway, or nearly so. That's still worth knowing.
            const std::string on = " on " + square_to_string(wish.to());
            const bool taking = starts(does, "wins");
            double lost = taking ? 100 * (material_text(start, us).value - material_text(played(free, to_quiet_end(free, first_of(pass.moves, 9))), us).value) : 0;
            const int then = state_of(flipped(pass.score)), now = state_of(found.score);
            const std::string still = then == now ? "still " : "";
            const std::string ends = then == 0 ? "It would " + still + "be about equal then." : then > 0 ? "You'd " + still + "be " + state_text(then) + " then." : then == now ? they + " is " + state_text(-then) + " either way." : they + " would be " + state_text(-then) + " then.";
            const bool grabs = lost >= 80 && starts(does, "wins the ") && wish.is_capture() && does.find(on) != std::string::npos;
            // A second look, from after it: sometimes there's something better to do than to take back.
            if (const Board taken = played(free, {wish}); grabs && !is_over(taken))
                lost = std::min(lost, 100 * (material_text(start, us).value - material_text(played(free, to_quiet_end(free, joined(wish, first_of(ask(taken, 1, LOOK)[0].moves, 8)))), us).value));
            if (grabs && lost >= 80) {
                wished = wish;
                add(Recap::Part::WISH, "What " + they + " wants", they + " can play " + bold(free, wish) + ", which " + does + ". " + ends, square_bb(wish.to()), {wish});
                claimed.push_back({RecapClaim::GRABS, {Move(), wish}, int(lost)});
                return;
            }
            // Even a small thing is worth knowing: it's what they are up to.
            // (What it wins some moves later isn't sure enough to be told.)
            std::string small = starts(does, "mates") || taking || starts(does, "takes") ? "" : does;
            if (small.empty() && !wish.is_null()) {
                // To go for something bigger than itself is to attack it.
                const Board after = played(free, {wish});
                const PieceType mover = type_of(free.piece_on(wish.from()));
                Bitboard bigger = 0;
                if (mover != KING && !wish.is_promotion())
                    for (Bitboard p = piece_attacks(after.piece_on(wish.to()), wish.to(), after.occupied()) & after.pieces(us) & ~after.pieces(KING); p;) { const Square t = pop_lsb(p); if (value_of(type_of(after.piece_on(t))) >= value_of(mover) + 100) bigger |= square_bb(t); }
                if (bigger) small = "attacks " + whats_on(after, bigger);
                const PieceType taken = wish.is_capture() && wish.flag() != EP_CAPTURE ? type_of(free.piece_on(wish.to())) : PAWN;
                if (taken != PAWN && mover != PAWN && std::abs(value_of(mover) - value_of(taken)) < 100 && (after.attackers_to(wish.to()) & after.pieces(us)))
                    small = mover == taken ? std::string("trades ") + word_of(mover) + "s" : std::string("trades the ") + word_of(mover) + " for the " + piece_on_text(free, wish.to());
                // (It would win something in the end: then it's more than nothing.)
                else if (bigger && lost >= 80) {
                    wished = wish;
                    add(Recap::Part::WISH, "What " + they + " wants", they + " can play " + bold(free, wish) + ", which " + (after.in_check() ? "gives check and " : "") + small + ". " + ends, square_bb(wish.to()) | bigger, {wish});
                    claimed.push_back({RecapClaim::WISH, {Move(), wish}});
                    return;
                }
                if (after.in_check() && !starts(small, "trades")) small = "gives check" + (small.empty() ? "" : " and " + small);
            }
            if (small.empty() && !wish.is_null()) for (const SmallFact& f : small_facts(free, wish)) { small = f.text; break; }
            const std::string calm = "Nothing you have to stop right now.";
            if (small.empty()) {
                add(Recap::Part::WISH, "What " + they + " wants", calm);
                claimed.push_back({RecapClaim::CALM, {Move()}});
                return;
            }
            wished = wish;
            add(Recap::Part::WISH, "What " + they + " wants", calm + " With a free move, " + they + " would play " + bold(free, wish) + ", which " + small + ".", square_bb(wish.to()), {wish});
            claimed.push_back({RecapClaim::WISH, {Move(), wish}});
            return;
        }
        wished = wish;
        add(Recap::Part::WISH, "What " + they + " wants", "Nothing you have to stop right now. With a free move, " + they + " would play " + bold(free, wish) + ", which " + (starts(does, "makes room for castling") && played(free, {wish}).in_check() ? "gives check and " : "") + does + ".", square_bb(wish.to()), {wish});
        claimed.push_back({RecapClaim::WISH, {Move(), wish}});
        return;
    }
    // Is it a threat, or is only your own chance gone then?
    const LineStory story = tell(free, to_quiet_end(free, {pass.moves.begin(), pass.moves.begin() + std::min<std::size_t>(pass.moves.size(), 7)}), 0);
    const std::vector<MoveFact> facts = move_facts(free, wish, from(pass.moves, 1));
    const bool real = !story.empty() || pass.score.mateIn > 0 || (!facts.empty() && (facts[0].kind == MoveFact::ATTACKS || facts[0].kind == MoveFact::PINS || facts[0].kind == MoveFact::WINS || facts[0].kind == MoveFact::TAKES ));
    // A check, or a loss as big as this, is one whatever it does on the board.
    const bool heavy = threatCost >= 2 * THREAT || played(free, {wish}).in_check();
    if (takesBack) return;
    // They'd only bring something to safety: then it's your chance that is gone.
    const bool saves = !facts.empty() && (facts[0].kind == MoveFact::SAVES || facts[0].kind == MoveFact::PROTECTS);
    if (!pass.score.mateIn && story.empty() && !played(free, {wish}).in_check() && (saves || !real)) {
        const std::string does = saves ? short_clause(facts_text(facts, 24, 1)) : "";
        add(Recap::Part::THREAT, "Why it has to be now", "There's a chance here, and it won't last: if you wait, " + they + " plays " + bold(free, wish) + (does.empty() ? "" : ", which " + does) + ", and it's gone.", square_bb(wish.to()), {wish});
        claimed.push_back({RecapClaim::THREAT, {Move(), wish}});
        lasts = false;
        return;
    }
    if (!(real || heavy)) return;
    // Lost anyway: then only what can be seen on the board is worth a word.
    if (state_of(found.score) <= -4 && !pass.score.mateIn && story.empty()) return;
    threat = found.threat = wish;
    const int then = state_of(flipped(pass.score)), now = state_of(found.score);
    Bitboard squares = square_bb(wish.to());
    std::vector<Move> shown{wish};
    const std::string name = bold(free, wish);
    std::string text = "If you did nothing, " + they + " would play " + name;
    bool off = false;  // it's about trading queens
    // Something is given up for it. Then that's what has to be explained.
    if (!pass.score.mateIn || pass.score.mateIn > 3) given = offer_of(free, pass.moves, pass.score);
    if (given) {
        text += "." + offer_text(free, *given, {Move()});
        if (!pass.score.mateIn && then < now) text += " All in all, " + (then < 0 ? is_now(then, they) : then == 0 ? std::string("your advantage would be gone") : std::string("you'd only be ") + state_text(then)) + ".";
        add(Recap::Part::THREAT, "What " + they + " wants", text, squares | given->what.squares, shown);
        claimed.push_back({RecapClaim::THREAT, {Move(), wish}});
        return;
    }
    // A check on a file where the king has no pawn in front of it.
    const Square k = start.king_square(us);
    const PieceType mover = type_of(start.piece_on(wish.from()));
    const bool down = (mover == ROOK || mover == QUEEN) && !wish.is_capture() && file_of(wish.to()) == file_of(k) && played(free, {wish}).in_check() && !(file_bb(file_of(k)) & start.pieces(us, PAWN));
    // (Nobody sees a mate in 9. That the queen is gone, everybody does.)
    std::pair<std::size_t, std::size_t> clause{0, 0};  // where it says what is won, if that takes some moves
    if (pass.score.mateIn == 1) text += ", and that's checkmate";
    else if (pass.score.mateIn > 1) {
        const bool takes = pass.score.mateIn > 3 && wish.is_capture() && wish.flag() != EP_CAPTURE && type_of(start.piece_on(wish.to())) != PAWN;
        if (pass.score.mateIn > 5 && !takes) text += wish.is_promotion() ? ", and with the new queen it's only a matter of time" : ", and there's no defense left after that";
        else text += takes ? " and take your " + std::string(word_of(type_of(start.piece_on(wish.to())))) + ", and there's no defense left after that" : ", and it's checkmate in " + std::to_string(pass.score.mateIn);
    } else if (down) text += ", a check right down the " + file_text(file_of(k)) + ". You have no pawn there to hide behind", squares |= square_bb(k);
    else if (!story.empty()) {
        const std::string what = !facts.empty() && facts[0].kind == MoveFact::WINS ? short_clause(facts[0].text) : won_text(free, first_of(pass.moves, 7), 24);
        if (what.find(" after **") != std::string::npos || what.find(" some moves later") != std::string::npos) clause = {text.size(), what.size() + 8};
        text += ", which " + what;
    } else if (const Trade t = trade_in(free, pass.moves, 3); t.when >= 0 && t.when < 2 && t.queens) {
        // The queens go. Can you help it? Whatever you play, yours is taken.
        off = true;
        const Board after = played(free, {wish});
        bool forced = t.when == 1;
        MoveList replies;
        generate_legal_moves(after, replies);
        for (const Move m : replies) {
            if (m.is_capture() && m.flag() != EP_CAPTURE && type_of(after.piece_on(m.to())) == QUEEN) continue;
            MoveList next;
            const Board then_ = played(after, {m});
            generate_legal_moves(then_, next);
            if (std::none_of(next.begin(), next.end(), [&](Move n) { return n.is_capture() && n.flag() != EP_CAPTURE && type_of(then_.piece_on(n.to())) == QUEEN; })) { forced = false; break; }
        }
        text += t.when == 0 ? ", which trades the queens" : forced ? ", which forces the queens off" : ", which offers to trade queens";
        for (const Imbalance& i : balance_of(start).all)
            if (i.kind == Imbalance::MATERIAL && i.good != us && then <= -2 && found.materialValue <= -1) text += ". And once they are gone, " + i.name.substr(0, i.name.find(" (")) + (i.many ? " decide" : " decides") + " the game";
    } else if (const std::string does = does_text(free, pass.moves, Move(), 1, &squares); !does.empty()) text += ", which " + short_clause(does);
    text += ".";
    // Why it works now: what can be counted on the board.
    if (wish.is_capture() && wish.flag() != EP_CAPTURE && !pass.score.mateIn) {
        const Color them = opposite(us);
        const int taking = count_attackers(free, wish.to(), them), guarding = count_attackers(free, wish.to(), us);
        const PieceType victim = type_of(start.piece_on(wish.to()));
        constexpr const char* TIMES[] = {"", "once", "twice", "three times"};
        if (!guarding) text += std::string(" Nothing protects ") + (text.find(" on " + square_to_string(wish.to())) == std::string::npos ? "the " + piece_on_text(start, wish.to()) : victim == QUEEN ? "her" : "it") + ".";
        else if (value_of(mover) >= value_of(victim) && taking > guarding && taking <= 3) text += " The " + piece_on_text(start, wish.to()) + " is attacked " + TIMES[taking] + ", and protected only " + TIMES[guarding] + ".";
    }
    // What is the point of it? The moves after it, if it isn't over at once.
    if (pass.score.mateIn > 1 && pass.score.mateIn <= 3 && pass.moves.size() >= std::size_t(2 * pass.score.mateIn - 1)) {
        text += " For example: " + bold(free, wish);
        Board at = played(free, {wish});
        for (int i = 1; i < 2 * pass.score.mateIn - 1; ++i) text += (i % 2 ? ", " : ", then ") + bold(at, pass.moves[i]), at.make_move(pass.moves[i]);
        text += ".";
    } else if (!off && !pass.score.mateIn && pass.moves.size() >= 3 && (facts.empty() || facts[0].kind != MoveFact::WINS)) {
        const Board first = played(free, {wish}), second = played(first, {pass.moves[1]});
        const Move next = pass.moves[2];
        std::string point = is_over(second) ? "" : purpose_text(second, first_of(from(pass.moves, 2), 5), 24);
        const bool back = pass.moves[1].is_capture() && pass.moves[1].to() == wish.to();
        // (A pawn isn't the point if the whole game turns around.)
        if (point.find("pawn") != std::string::npos && point.find(" and ") == std::string::npos && now - then >= 3) point.clear();
        const bool hurts = starts(point, "wins") || starts(point, "takes the") || starts(point, "forks") || starts(point, "attacks") || starts(point, "pins") || starts(point, "mates");
        if (hurts && !back && !starts(point, "takes back")) {
            // That says the same, only better. Then it's enough what the first move does.
            if (const std::string now_ = clause.second ? does_text(free, pass.moves, Move(), 1) : ""; clause.second) text.replace(clause.first, clause.second, now_.empty() ? "" : ", which " + short_clause(now_));
            text += " The point: your best answer is " + bold(first, pass.moves[1]) + ", and then comes " + bold(second, next) + ", which " + point + ".";
            claimed.push_back({RecapClaim::FOLLOWS, {Move(), wish, pass.moves[1], next}});
            shown.push_back(next);
            followUp = next;
        } else {
            // One check after the other says something as well.
            Board at = first;
            std::vector<std::string> checks;
            std::vector<Move> theirs;
            for (std::size_t i = 1; i < pass.moves.size() && i < 7; ++i) {
                const Board before = at;
                at.make_move(pass.moves[i]);
                if (i % 2) continue;
                if (!at.in_check()) break;
                checks.push_back(bold(before, pass.moves[i])), theirs.push_back(pass.moves[i]);
            }
            if (first.in_check() && !checks.empty()) {
                text += " And the checks go on after that: " + listed(checks) + ".";
                claimed.push_back({RecapClaim::FOLLOWS, {Move(), wish, pass.moves[1], next}});
                shown.push_back(next);
            }
        }
    }
    if (!pass.score.mateIn) {
        if (now > 0 && then < 0) text += " And just like that, " + is_now(then, they) + ".";
        else if (now > 0 && then == 0) text += " Then your advantage is gone.";
        else if (now >= 0 && then < 0) text += " Then " + is_now(then, they) + ".";
        else if (then < now) text += " Then " + (then < 0 ? is_now(then, they) : std::string("you're only ") + state_text(then)) + ".";
    }
    add(Recap::Part::THREAT, "What " + they + " wants", text, squares, shown);
    claimed.push_back({RecapClaim::THREAT, {Move(), wish}});
}

void Recapper::tell_move() {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    const std::vector<Move>& line = found.line;
    const Move best = line[0], last = start.moves_made() > 0 ? start.last_move() : Move();
    const Board after = played(start, {best});
    const std::string name = move_text(start, best);
    MoveList legal;
    generate_legal_moves(start, legal);
    Bitboard squares = square_bb(best.to());
    std::vector<Move> show{best};
    std::string text;

    if (legal.size() == 1) {
        found.title = name + " is the only legal move";
        add(Recap::Part::MOVE, Recap::BEST, bold(name) + " is the only legal move, so there's nothing to think about.", squares, show);
        return;
    }
    if (found.score.mateIn > 0) {
        const int n = found.score.mateIn;
        found.title = n == 1 ? name + " is checkmate" : "Mate in " + std::to_string(n) + ": " + name;
        wins = true;
        if (n == 1) text = bold(name) + " ends the game on the spot.";
        else {
            const LineStory story = tell(start, line, 0);
            text = bold(name) + " and " + they + " can't get away any more: it's mate in " + std::to_string(n) + ", whatever " + they + " tries.";
            for (const std::string& how : story.how) if (starts(how, name.c_str()) && how.find("clears the way for another piece") == std::string::npos) { text += " It" + with_dot(how.substr(name.size())); break; }
            // A piece that gives check, and is simply taken: that's the first thing to say.
            if (start.in_check() && best.is_capture() && best.flag() != EP_CAPTURE && type_of(start.piece_on(best.to())) != PAWN && text.find(" It ") == std::string::npos)
                text += " It takes the " + std::string(word_of(type_of(start.piece_on(best.to())))) + " that gives check.";
            // (How it goes on, and how it ends, is the plan: mate_rows.)
        }
        if (n == 1) if (const std::string why = mate_text(after); !why.empty()) text += " " + capital(why) + ".";
        add(Recap::Part::MOVE, Recap::BEST, with_dot(text), squares, show);
        return;
    }

    // Does it win something? Two looks have to agree.
    const std::vector<PlanLine>& wide = best_lines();
    const std::vector<Move> second = seen.empty() || is_over(after) ? wide[0].moves : joined(best, ask(after, 1, LOOK)[0].moves);
    const auto soon = [&](const std::vector<Move>& moves) { return tell(start, to_quiet_end(start, {moves.begin(), moves.begin() + std::min<std::size_t>(moves.size(), 7)}), 0); };
    const LineStory story = soon(line);
    const LineStory first = soon(second);
    const std::vector<MoveFact> facts = move_facts(start, best, from(line, 1), last);
    const bool atOnce = !facts.empty() && facts[0].kind == MoveFact::WINS;
    // A pawn that is only won some moves later often isn't: that isn't told.
    const auto much = [&](const std::vector<Move>& moves) { return material_won(start, to_quiet_end(start, first_of(moves, 7)), 0) >= 200; };
    // A pawn that is just taken back isn't won, unless both looks end up ahead.
    MoveList replies;
    generate_legal_moves(after, replies);
    const bool back = std::any_of(replies.begin(), replies.end(), [&](Move m) { return m.to() == best.to(); });
    // Nor is a piece if they take one, too.
    const int left = std::min(material_won(start, to_quiet_end(start, first_of(line, 7)), 0), material_won(start, to_quiet_end(start, first_of(second, 7)), 0));
    const bool pawn = best.flag() == EP_CAPTURE || (best.is_capture() && type_of(start.piece_on(best.to())) == PAWN);
    // And a move that only goes after something has to get it in both looks.
    const bool traded = best.is_capture() && !pawn && back && exchange(start, best.to(), us) < 150;
    const bool swap = atOnce && (traded || left < (pawn && back ? 200 : pawn ? 60 : 150));
    wins = !takesBack && !swap && !story.empty() && !story.mateIn && !first.empty() && (atOnce || (first.what() == story.what() && much(line) && much(second)));
    // It has to be won whatever they answer: against each answer that is nearly
    // as good as the best one, too. (And if their taking back isn't in the line,
    // it would have to be a win all the same.)
    if (wins && !is_over(after)) {
        if (traded && (line.size() < 2 || line[1].to() != best.to())) wins = false;
        const std::vector<PlanLine>& replying = ask(after, 2, LOOK);
        for (const PlanLine& a : replying) {
            if (points(a.score) < points(replying[0].score) - WORSE) continue;
            std::vector<Move> whole{best};
            whole.insert(whole.end(), a.moves.begin(), a.moves.begin() + std::min<std::size_t>(a.moves.size(), 8));
            if (material_won(start, to_quiet_end(start, whole), 0) < (pawn ? 60 : 150)) wins = false;
        }
    }
    // Or does it give something up?
    const std::optional<Offer> gift = wins || takesBack ? std::nullopt : offer_of(start, line, found.score);
    const bool unsure = !wins && !takesBack;
    std::string does = does_text(start, line, last, threat.is_null() ? 2 : 1, &squares);
    if (!wins && !gift && (does.empty() || starts(does, "protects the pawn")) && !after.in_check())
        if (const KingView v = king_view(start, opposite(us)); v.weight >= KingView::ENOUGH)
            for (const SmallFact& f : small_facts(start, best))
                if (f.kind == SmallFact::AT_KING) { does = f.text + (does.empty() ? "" : ", and " + does), squares |= f.squares; break; }
    const bool plain = atOnce;
    bool counter = false;  // it lets them have it, and hits back
    if (wins) {
        text = bold(name) + " " + (plain ? short_clause(facts[0].text) : won_text(start, first_of(line, 7), 24)) + ".";
        // How: what the move itself does, if that has a name.
        if (!plain) for (const std::string& how : story.how) if (starts(how, name.c_str())) { text += " It" + with_dot(how.substr(name.size())); break; }
        claimed.push_back({RecapClaim::WINS, {best}});
        if (const std::string no = untouchable(after, show); !no.empty()) {
            // (Not "offers the queen for the knight. And it can't be taken".)
            if (const std::size_t on = text.find(" offers the "); on != std::string::npos && start.piece_on(best.to()) != NO_PIECE) text = bold(name) + " takes the " + piece_on_text(start, best.to()) + ".";
            text += no;
        }
    } else if (gift) {
        text = bold(name) + (gift->what.why == Sacrifice::BACK ? " looks like it just loses " + gift->what.price + "." : " is a sacrifice.") + offer_text(start, *gift, {});
        squares |= gift->what.squares;
        found.quiet = false;
    } else if (!does.empty()) {
        if (unsure && starts(does, "wins ")) {
            does = (best.is_capture() ? "takes" : "goes after") + does.substr(4);
            // "... for a knight" is the price of getting it.
            if (const std::size_t price = does.find(" for "); !best.is_capture() && price != std::string::npos) does.erase(price, does.find(" and ", price) - price);
        }
        text = bold(name) + " " + does + "." + (is_over(after) ? "" : pinned_off(after));
    }

    // What becomes of the threat? Else, does it make one itself?
    if (!threat.is_null()) text += answer_text(after, does, counter, show);
    else if (!wins && !gift) {
        const std::string own = own_threat(after, does, show);
        text += own.empty() || !text.empty() ? own : bold(name) + " comes with a threat:" + own.substr(own.find(':') + 1);
        if (!own.empty()) found.quiet = false;
        // A quiet move deserves more than one short sentence: what else it does,
        // what it stops, and what it's good for next.
        else if (!start.in_check()) {
            std::vector<std::string> small;
            const bool plain_ = does.empty() || does.size() < 60;
            if (plain_ && !after.in_check() && does.find(" and ") == std::string::npos)
                for (const SmallFact& f : small_facts(start, best)) {
                    // (Not what was said already, and nothing twice about the same piece.)
                    if (f.kind == SmallFact::PRESSES && does.find("attacks the ") != std::string::npos) continue;
                    if (const std::size_t at = does.rfind(" on "); f.kind == SmallFact::CENTER && at != std::string::npos && f.text.find(does.substr(at + 4, 2)) != std::string::npos) continue;
                    const std::size_t on = f.text.rfind(" on ");
                    const std::string piece = on == std::string::npos ? "" : f.text.substr(on, 6);
                    if (small.size() == (does.empty() ? 2u : 1u) || (!piece.empty() && (does.find(piece) != std::string::npos || (!small.empty() && small[0].find(piece) != std::string::npos)))) continue;
                    small.push_back(f.text);
                    squares |= f.squares;
                }
            if (does.empty() && !small.empty()) {
                // Rather the small thing that fits the line, if there is one.
                const std::string quiet = quiet_text(start, line, last, state_of(found.score), &squares);
                if (starts(quiet, "is a quiet move")) does = small[0] + (small.size() > 1 ? ", and it " + small[1] : "");
                else {
                    const std::size_t on = small[0].rfind(" on ");
                    const bool twice = quiet.find(small[0].substr(0, 12)) != std::string::npos || (on != std::string::npos && quiet.find(small[0].substr(on, 6)) != std::string::npos);
                    does = quiet + (twice ? "" : ", and it " + small[0]);
                }
                text = bold(name) + " " + does + ".";
            } else if (!small.empty()) text += " It also " + small[0] + ".";
            const std::string no = given && !wished.is_null() && !after.in_check() ? refused(after, still(after, wished), show) : "";
            if (!no.empty()) {
                if (does.empty()) does = quiet_text(start, line, last, state_of(found.score), &squares), text = bold(name) + " " + does + ".";
                text += no;
            }
            if (!wished.is_null() && !after.in_check() && best.to() != wished.from() && still(after, wished).is_null()) {
                if (does.empty()) does = quiet_text(start, line, last, state_of(found.score), &squares), text = bold(name) + " " + does + ".";
                text += " After it, " + they + " can't play " + bold(pass_from(start), wished) + " any more" + why_not(after, wished, best) + ".";
            }
            const std::string spoils = no.empty() ? spoiled(after, show) : "";
            if (!spoils.empty() && text.empty()) {
                if (does.empty()) does = quiet_text(start, line, last, state_of(found.score), &squares);
                // (It has a point: it covers the square they wanted.)
                if (starts(does, "is a quiet move") && (piece_attacks(after.piece_on(best.to()), best.to(), after.occupied()) & square_bb(wished.to()))) does = "covers " + square_to_string(wished.to());
                text = bold(name) + " " + does + ".";
            }
            text += spoils;
            const std::string idea = no.empty() ? next_idea(after, show, text.empty()) : "";
            if (!idea.empty()) {
                if (text.empty()) {
                    const std::string quiet = quiet_text(start, line, last, state_of(found.score), &squares);
                    text = bold(name) + " " + (starts(quiet, "is a quiet move") ? "is a quiet move, but it has an idea" : quiet) + ".";
                }
                text += idea;
            }
        }
    }
    if (secondPoints <= bestPoints - ALONE) {
        const int now = state_of(found.score), other = state_of(wide.size() > 1 ? wide[1].score : LineScore{});
        text += now > 0 && other <= 0 ? " It's the only move that keeps your advantage." : now >= 3 && other < 3 ? " It's the only move that keeps the win." : now == 0 && other < 0 ? " It's the only move that holds." : " No other move comes close.";
        claimed.push_back({RecapClaim::ONLY, {best}});
        found.quiet = false;
    }
    if (does.empty() && !wins && (text.empty() || starts(text, " "))) {
        std::string quiet = quiet_text(start, line, last, state_of(found.score), &squares);
        // (Not "nothing to win right now", and then a threat.)
        if (!threat.is_null() && !text.empty() && (starts(quiet, "is a quiet move") || text.find(" is safe now") != std::string::npos)) quiet = best.from() == threat.to() ? "gets the " + std::string(word_of(type_of(start.piece_on(best.from())))) + " out of the way" : "looks quiet, but there's a point to it";
        // (Not "nothing to win right now", if everything depends on it.)
        if (starts(quiet, "is a quiet move. There's nothing to win") && (starts(text, " It's the only move") || starts(text, " No other move"))) quiet = "looks quiet, but a lot depends on it";
        // (Not "it gives check. And it's check".)
        if (starts(quiet, "gives check")) replace_all(text, " And it's check: " + they + " has to deal with that first, so there's no time for ", " So there's no time for ");
        text = bold(name) + " " + quiet + "." + text;
    }
    if (wins) found.quiet = false;
    else if (!lasts) {
        // A chance is something to win. Else it's only that waiting is bad.
        std::erase_if(found.parts, [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT; });
        std::erase_if(claimed, [](const RecapClaim& c) { return c.kind == RecapClaim::THREAT; });
    }

    const std::string gain = plain ? short_clause(facts[0].text) : story.what();
    found.title = wins ? capital(name) + " " + (gain.size() > 45 && gain.find(" for ") != std::string::npos ? "wins material" : gain)
                : start.in_check() ? "Get out of check with " + name
                : takesBack ? "Take back: " + name
                : gift && gift->what.why != Sacrifice::BACK ? "Sacrifice the " + std::string(word_of(type_of(start.piece_on(best.from())))) + ": " + name
                : counter ? "Hit back with " + name
                : !threat.is_null() && stopped ? "Stop the threat first: " + name
                : "Play " + name;
    if (found.title.find(", which") != std::string::npos) found.title = found.title.substr(0, found.title.find(", which"));
    add(Recap::Part::MOVE, Recap::BEST, text, squares, show);
}

// What the best move threatens, if it threatens something: one sentence that
// goes on after others, or nothing.
std::string Recapper::own_threat(const Board& after, const std::string& does, std::vector<Move>& show) {
    const Move best = found.line[0];
    // (If they just take back, there's nothing left that could threaten.)
    if (after.in_check() || is_over(after) || (found.line.size() > 1 && found.line[1].to() == best.to())) return "";
    const Board free = pass_from(after);
    if (is_over(free)) return "";
    const std::string they = name_of(opposite(start.side_to_move()));
    const PlanLine& twice = ask(free, 1, LOOK)[0];
    if (points(twice.score) - bestPoints < THREAT && twice.score.mateIn <= 0) return "";
    const LineStory next = tell(free, to_quiet_end(free, twice.moves), 0);
    if (next.empty()) return "";
    const Move then = twice.moves[0];
    // (Nobody sees a mate in 10.)
    std::string what = twice.score.mateIn == 1 ? "is checkmate" : twice.score.mateIn > 4 ? "starts an attack that leads to mate" : won_text(free, twice.moves, 24);
    // A trade is no threat. And if it gives something up, then what is it good for?
    if (twice.score.mateIn <= 0) {
        if (starts(what, "trades") || starts(what, "offers to trade") || starts(what, "takes back")) return "";
        if (what.find("gives up") != std::string::npos || what.find("offers the") != std::string::npos) {
            const int state = state_of(twice.score), now = state_of(found.score);
            if (state <= now || state < 1) return "";
            what += ", but you'd be " + std::string(state_text(state)) + " after it";
        }
    }
    show.push_back(then);
    claimed.push_back({RecapClaim::MENACE, {best, Move(), then}});
    // "Attacks the queen, and threatens to take the queen" is the same twice.
    if (!next.mateIn && then.from() == best.to() && then.is_capture() && does.find("attack") != std::string::npos && type_of(after.piece_on(then.to())) != PAWN)
        return threat.is_null() ? " " + they + " has to do something about that first." : " And now it's " + they + " who has to react.";
    // It's only a threat: it happens if they do nothing about it, and they will.
    return (threat.is_null() ? " It comes with a threat, too: if " : " And it makes a threat of its own: if ") + they + " does nothing about it, " + bold(free, then) + " is next, which " + what + ".";
}

// How the best move deals with the threat. Either it takes the point out of it,
// and what changed on the board says how; or it lets it happen, and hits harder.
std::string Recapper::answer_text(const Board& after, const std::string& does, bool& counter, std::vector<Move>& show) {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    const std::vector<Move>& line = found.line;
    const Move best = line[0];
    const Board free = pass_from(start);
    const std::string wish = bold(free, threat);
    const Move again = still(after, threat);
    std::string text;
    if (best.is_capture() && best.to() == threat.from()) {
        text = " And that was the " + std::string(word_of(type_of(start.piece_on(threat.from())))) + " " + they + " wanted to play " + wish + " with, so the threat is gone.";
        stopped = true;
    } else if (best.from() == threat.to()) {
        text = " So " + they + " can't take the " + std::string(word_of(type_of(start.piece_on(threat.to())))) + " with " + wish + " any more.";
        stopped = true;
    } else if (again.is_null()) {
        stopped = true;
        const std::string attacker = piece_on_text(start, threat.from());
        if (after.in_check()) text = " And it's check: " + they + " has to deal with that first, so there's no time for " + wish + ".", counter = !wins;
        else if (between_bb(threat.from(), threat.to()) & square_bb(best.to())) text = " There it stands in the way of the " + attacker + ", so " + wish + " isn't possible any more.";
        else if (best.to() == threat.to()) text = " That takes the square away: " + wish + " isn't possible any more.";
        else if (after.piece_on(threat.from()) == start.piece_on(threat.from()) && (pinned_of(after, opposite(us)) & square_bb(threat.from()))) text = " That pins the " + attacker + ", so " + wish + " isn't possible any more.";
        else text = " And now " + wish + " isn't even possible any more.";
    } else {
        const Board there = played(after, {again});
        if (is_over(there)) return "";
        const PlanLine& refute = ask(there, 1, LOOK)[0];
        const Move reply = refute.moves[0];
        const std::string answer = bold(there, reply);
        std::string what = refute.score.mateIn > 0 ? std::string("mates") : purpose_text(there, refute.moves, 30);
        const bool hits = starts(what, "wins") || starts(what, "attacks") || starts(what, "takes") || starts(what, "pins") || starts(what, "forks") || starts(what, "threatens") || starts(what, "mates");
        if (line.size() < 2 || line[1] != again)
            if (const std::string no = refused(after, again, show); !no.empty()) { stopped = true; return no; }
        // Nothing they do is better than the best answer, so it's enough that it isn't one.
        if (line.size() < 2 || line[1] != again) {
            stopped = true;
            claimed.push_back({RecapClaim::STOPPED, {best, again}});
            const bool even = again.is_capture() && again.flag() != EP_CAPTURE && value_of(type_of(after.piece_on(again.from()))) <= value_of(type_of(after.piece_on(again.to())));
            if (starts(what, "takes back") || (even && reply.to() == again.to())) what = "takes back";
            const std::string which = what.empty() ? "" : ", which " + what;
            // Could that piece take there before? If not, that's what the move is for.
            const bool there_ = reply.is_capture() && reply.to() == again.to();
            const Bitboard square = square_bb(again.to());
            const bool before = there_ && reply.from() != best.to() && (piece_attacks(start.piece_on(reply.from()), reply.from(), start.occupied() & ~square_bb(threat.from())) & square);
            if (there_ && reply.from() == best.to() && !(piece_attacks(start.piece_on(best.from()), best.from(), start.occupied() & ~square_bb(threat.from())) & square))
                text = (starts(start.piece_on(again.to()) == NO_PIECE ? "" : purpose_text(start, line, 30), "protects") ? "" : " From there the " + std::string(word_of(type_of(after.piece_on(best.to())))) + " covers " + square_to_string(again.to()) + ".") + " So if " + they + " still plays " + wish + ", you have " + answer + which + ".";
            else if (there_ && !before && reply.from() != best.to() && start.piece_on(reply.from()) == after.piece_on(reply.from()))
                text = " It opens the way for your " + piece_on_text(after, reply.from()) + ", which covers " + square_to_string(again.to()) + " now. So if " + they + " still plays " + wish + ", you have " + answer + (what == "takes back" ? "" : which) + ".";
            else if (what == "takes back") text = " If " + they + " still plays " + wish + ", you simply take back with " + answer + ".";
            else if (!there_ && (starts(what, "wins") || starts(what, "mates"))) {
                text = " That doesn't stop " + wish + ", it's simply faster: if " + they + " goes ahead, you have " + answer + which + ".";
                counter = !wins;
                show.push_back(reply);
            } else {
                text = " Now look at " + wish + " again: this time you have " + answer;
                const std::string gone = defused(after, again, reply);
                text += what.empty() ? gone.empty() ? survives(there, refute.moves) + "." : "." : which + ".";
                text += gone;
            }
        } else if (!refute.score.mateIn && !wins) {
            if (again.is_capture() && reply.to() == again.to()) {
                // They can still take it, but now it's a trade.
                text = " " + they + " can still play " + wish + ", but then you simply take back with " + answer + ".";
                stopped = true;
            } else if (hits) {
                counter = true;
                text = " You can't stop " + wish + " in a good way, so hit back: after it you have " + answer + ", which " + what + ".";
            } else text = " You can't really stop " + wish + ", but you're ready for it: then you play " + answer + (what.empty() ? "." : ", which " + what + ".");
        }
    }
    if (!stopped || wins || start.in_check()) return text;
    // The best answers don't only defend.
    const std::string own = counter ? "" : own_threat(after, does, show);
    if (!own.empty()) return text + own;
    Bitboard shown = 0;
    const std::string both = does_text(start, line, Move(), 2, &shown);
    if (both.size() > does.size() + 5 && starts(both, does.c_str()) && !does.empty()) {
        std::string more = both.substr(does.size());
        for (const char* joint : {", and it ", " and "}) if (starts(more, joint)) { more = more.substr(std::string(joint).size()); break; }
        text += " And it doesn't only defend: it also " + more + ".";
    }
    return text;
}

// They have a sacrifice in mind, and after the best move it can simply be taken.
// Why? One or two sentences that go on after others, or nothing.
std::string Recapper::refused(const Board& after, Move again, std::vector<Move>& show) {
    if (!given || again.is_null()) return "";
    const Color us = start.side_to_move();
    const Move best = found.line[0];
    const Board free = pass_from(start), there = played(after, {again});
    if (is_over(there)) return "";
    const Move take = still(there, given->line[1]);
    if (take.is_null()) return "";
    const Board taken = played(there, {take});
    if (is_over(taken)) return "";
    // (If another piece takes now, that is the reason: answer_text tells it.)
    const Move better = ask(there, 1, LOOK)[0].moves[0];
    if (better.to() == again.to() && better.from() != take.from()) return "";
    const PlanLine& rest = ask(taken, 1, 4 * LOOK)[0];
    if (points(flipped(rest.score)) < bestPoints - 0.03) return "";
    claimed.push_back({RecapClaim::STOPPED, {best, again, take}});
    show.push_back(take);
    std::string text = " Now the sacrifice " + bold(free, again) + " doesn't work any more: you just take it with " + bold(there, take) + ".";
    // Nothing that can be named: then what is left of it a move later.
    const auto nothing_left = [&]() -> std::string {
        if (rest.moves.size() < 2 || state_of(rest.score) > -2) return "";
        const std::vector<Move> calm = to_quiet_end(taken, first_of(rest.moves, 7));
        if (material_of(played(taken, calm), us) - material_of(start, us) < 100) return "";
        return " After " + bold(line_to_san(taken, {rest.moves[0], rest.moves[1]})) + " there's no attack left that is worth it.";
    };
    if (given->line.size() < 3) return text + nothing_left();
    const Move next = still(taken, given->line[2]);
    const std::string was = bold(played(free, {given->line[0], given->line[1]}), given->line[2]);
    if (next.is_null()) return text + " The move that made it work, " + was + ", isn't possible now.";
    const Board then = played(taken, {next});
    const std::vector<Move> by = takers(then, next.to());
    if (by.empty() || exchange(then, next.to(), us) < 150) return text + nothing_left();
    // Could it be taken there before as well? Then that isn't what changed.
    const Board old = played(free, {given->line[0], given->line[1], given->line[2]});
    if (exchange(old, next.to(), us) >= 150) return text + nothing_left();
    return text + " The follow-up " + was + " fails now, because your " + piece_on_text(then, by[0].from()) + " covers " + square_to_string(next.to()) + ".";
}

// They go ahead with the threat, and nothing comes of it: why? The end of a
// sentence about the answer.
std::string Recapper::survives(const Board& there, const std::vector<Move>& line) {
    const Color us = start.side_to_move();
    const Move reply = line[0];
    if (type_of(there.piece_on(reply.from())) == KING && there.in_check()) {
        const Square to = reply.to();
        if (start.piece_on(to) != NO_PIECE && color_of(start.piece_on(to)) == us) return ": the king gets out over " + square_to_string(to) + ", where your " + word_of(type_of(start.piece_on(to))) + " stood in its way before";
        return ": the king gets out over " + square_to_string(to);
    }
    if (there.in_check() && !reply.is_capture()) return ", and your " + std::string(word_of(type_of(there.piece_on(reply.from())))) + " steps in between";
    const Board end = played(there, to_quiet_end(there, first_of(line, 7)));
    return material_of(end, us) - material_of(start, us) >= -50 ? ", and you don't lose anything" : ", and it costs you less than before";
}

// The threat had a point: a move after it that takes something. Why doesn't that
// work any more? Because the piece is gone from there, or is protected now.
std::string Recapper::defused(const Board& after, Move again, Move reply) {
    if (followUp.is_null() || !followUp.is_capture() || followUp.flag() == EP_CAPTURE) return "";
    const Color us = start.side_to_move();
    const Move best = found.line[0];
    const Square at = followUp.to();
    const Piece prey = start.piece_on(at);
    if (prey == NO_PIECE || color_of(prey) != us || type_of(prey) == KING) return "";
    if (best.from() == at) return " The " + std::string(word_of(type_of(prey))) + " isn't on " + square_to_string(at) + " any more, so the point of it is gone.";
    const Square to = best.to();
    if (after.piece_on(at) != prey || !(piece_attacks(after.piece_on(to), to, after.occupied()) & square_bb(at)) || count_attackers(after, at, us) <= count_attackers(start, at, us)) return "";
    const Board there = played(after, {again, reply});
    if (is_over(there)) return "";
    if (is_legal(there, followUp)) claimed.push_back({RecapClaim::STOPPED, {best, again, reply, followUp}});
    return " And the " + piece_on_text(after, at) + " is safe now: the " + std::string(word_of(type_of(after.piece_on(to)))) + " protects it from " + square_to_string(to) + ".";
}

// How a bad move is punished, move by move, until it can be seen on the board.
// `line` starts with their answer. `small`: an attack is enough, if nothing is
// won. Sentences that go on after others, or nothing.
std::string Recapper::point_of(const Board& at, const std::vector<Move>& told, Move first, bool big, bool small, std::vector<Move>& show) {
    // "Your best answer": that has to be right, so it gets a longer look.
    std::vector<Move> line{told[0]};
    if (const Board next = played(at, {told[0]}); !is_over(next)) {
        const std::vector<Move>& best = ask(next, 1, AGAIN)[0].moves;
        line.insert(line.end(), best.begin(), best.end());
    }
    const auto strong = [&](const std::string& what) {
        if (starts(what, "mates") || starts(what, "forks")) return true;
        if (!starts(what, "wins")) return false;
        // (A pawn isn't the point if the whole game turns around.)
        // But if there's nothing else to tell, it's better than no reason.
        return !big || small || what.find("pawn") == std::string::npos || what.find(" and ") != std::string::npos || what.find("pawns") != std::string::npos;
    };
    std::size_t found_ = 0;
    std::string what;
    for (std::size_t i = 2; i < line.size() && i <= 6 && !found_; i += 2) {
        const Board then = played(at, first_of(line, i));
        if (is_over(then)) break;
        const std::string does = purpose_text(then, first_of(from(line, i), 8), 24);
        // Taking back isn't winning, and what was given up for it counts, too.
        if (line[i].is_capture() && line[i - 1].is_capture() && line[i].to() == line[i - 1].to()) continue;
        const int won = starts(does, "wins") ? material_won(at, to_quiet_end(at, first_of(line, i + 8)), 0) : 1000;
        if (strong(does) && won >= (names_piece(does) ? 150 : 60)) found_ = i, what = does;
    }
    // Nothing is won soon. An attack at once says something as well.
    if (!found_ && line.size() > 2 && !is_over(played(at, first_of(line, 2)))) {
        const std::string does = purpose_text(played(at, first_of(line, 2)), first_of(from(line, 2), 6), 24);
        if (starts(does, "attacks the queen") || starts(does, "pins the") || (starts(does, "attacks the") && does.find(" and the ") != std::string::npos)) found_ = 2, what = does;
    }
    // A piece was given up, and what for is an attack: show it, and where the
    // king is in the end.
    if (!found_ && !at.in_check() && gives_up(at, line[0]) && line.size() >= 5) {
        const Color us = start.side_to_move();
        const std::size_t end = line.size() >= 7 && !is_over(played(at, first_of(line, 6))) ? 6 : 4;
        const Board then = played(at, first_of(line, end));
        if (is_over(played(at, first_of(line, end - 1)))) return "";
        const Square k = then.king_square(us);
        const Bitboard near = piece_attacks(then.piece_on(k), k, 0) | square_bb(k);
        int hits = 0;
        for (Bitboard a = near; a;) hits += (then.attackers_to(pop_lsb(a)) & then.pieces(opposite(us))) != 0;
        const int cover = count_of(near & then.pieces(us, PAWN)), before = count_of((piece_attacks(start.piece_on(start.king_square(us)), start.king_square(us), 0)) & start.pieces(us, PAWN));
        if (hits < 3 || cover >= before || cover > 1) return "";
        std::vector<Move> whole{first};
        const std::vector<Move> moves = first_of(line, end);
        whole.insert(whole.end(), moves.begin(), moves.end());
        claimed.push_back({RecapClaim::LEADS, whole});
        const Board after = played(at, {line[0]});
        return " What for? After " + bold(line_to_san(after, {line.begin() + 1, line.begin() + end})) + " your king stands on " + square_to_string(k) + (cover ? " with only one pawn next to it" : " without a single pawn next to it") + ", and " + name_of(opposite(us)) + "'s pieces attack " + std::to_string(hits) + " squares around it.";
    }
    // Nothing big at all: then at least what they go after next.
    for (std::size_t i = 2; small && i < line.size() && i <= 4 && !found_; i += 2) {
        const Board then = played(at, first_of(line, i));
        if (is_over(then) || line[i].is_capture()) continue;
        std::string does = short_clause(does_text(then, from(line, i), line[i - 1], 1));
        const auto felt = [&] { return starts(does, "attacks") || starts(does, "pins") || starts(does, "puts pressure") || starts(does, "aims"); };
        if (!felt()) {
            const std::vector<SmallFact> facts = small_facts(then, line[i]);
            does = facts.empty() ? "" : facts[0].text;
        }
        if (felt()) found_ = i, what = does;
    }
    if (!found_) return "";
    // Is it still bad where the telling stops? Lines go astray after some moves.
    // And are the answers in it really the best ones? Then the score can't have
    // become much worse on the way.
    if (const Board end = played(at, first_of(line, found_ + 1)); !is_over(end)) {
        const double there = points(ask(end, 1, AGAIN)[0].score), before = points(ask(played(at, {line[0]}), 1, AGAIN)[0].score);
        const bool piece = (starts(what, "wins") || starts(what, "forks")) && names_piece(what);
        if (std::max(there, before) > bestPoints - (piece ? WORSE : CLEARLY) || before > there + WORSE / 2) return "";
    }
    std::vector<Move> whole{first};
    const std::vector<Move> played_ = first_of(line, found_ + 1);
    whole.insert(whole.end(), played_.begin(), played_.end());
    claimed.push_back({RecapClaim::LEADS, whole});
    show.push_back(line[found_]);
    const Board after = played(at, {line[0]});
    const std::string between = line_to_san(after, {line.begin() + 1, line.begin() + found_}), then = bold(played(at, first_of(line, found_)), line[found_]);
    return found_ == 2 ? " Your best answer is " + bold(between) + ", but then comes " + then + ", which " + what + "."
                       : " It goes on with " + bold(between) + ", and then comes " + then + ", which " + what + ".";
}

std::optional<Recapper::Offer> Recapper::offer_of(const Board& b, const std::vector<Move>& moves, LineScore score) {
    if (moves.empty() || b.in_check() || !gives_up(b, moves[0])) return {};
    const Board after = played(b, {moves[0]});
    const std::vector<Move> takes = takers(after, moves[0].to());
    if (takes.empty()) return {};
    Offer o;
    o.taken = moves.size() > 1 && std::find(takes.begin(), takes.end(), moves[1]) != takes.end();
    if (o.taken && moves.size() >= 5) o.line = moves, o.score = score;
    else {
        // It isn't taken in the line. But that's what everybody wants to know:
        // what if I just take it?
        bool any = false;
        for (std::size_t i = 0; i < takes.size() && i < 3; ++i) {
            const Board then = played(after, {takes[i]});
            if (is_over(then)) continue;
            const PlanLine& l = ask(then, 1, LOOK)[0];
            if (any && points(l.score) >= points(o.score)) continue;
            any = true;
            o.score = l.score;
            o.line = {moves[0], takes[i]};
            o.line.insert(o.line.end(), l.moves.begin(), l.moves.end());
        }
        if (!any || points(o.score) < points(score) - 0.05) return {};  // so it isn't clear that it works
    }
    o.what = sacrifice_of(b, o.line, o.score);
    if (o.what.price.empty()) return {};
    // "And if the other rook takes back?" That's the next question, and often the whole point.
    if (o.what.why == Sacrifice::BACK && o.line.size() > 3 && o.line[2].to() == o.line[1].to()) {
        const Board then = played(b, first_of(o.line, 3));
        const std::vector<Move> more = takers(then, o.line[2].to());
        if (!more.empty() && o.line[3].to() != o.line[2].to()) o.again = again_text(then, more[0], o.score);
    }
    return o;
}

// Why it doesn't help them to take once more: " **24... Rxe5** doesn't help: **25. e4**
// attacks the bishop on d5, and it can't move: ...". `b`: they are to move.
std::string Recapper::again_text(const Board& b, Move take, LineScore score) {
    const Color us = opposite(b.side_to_move());
    const Board back = played(b, {take});
    if (is_over(back)) return "";
    const PlanLine& l = ask(back, 1, LOOK)[0];
    if (l.moves.empty() || points(l.score) < points(score) - 0.02) return "";
    const std::string start_ = " **" + move_text(b, take) + "** doesn't help: ", hit = bold(back, l.moves[0]);
    const Board then = played(back, {l.moves[0]});
    if (l.score.mateIn > 0) return start_ + hit + (l.score.mateIn == 1 ? " is mate." : " starts an attack that leads to mate.");
    // It attacks something that can't get away.
    for (Bitboard p = piece_attacks(then.piece_on(l.moves[0].to()), l.moves[0].to(), then.occupied()) & then.pieces(opposite(us)) & ~then.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        if (exchange(then, s, us) < 150) continue;
        if (const auto t = tied(then, s)) return start_ + hit + " attacks the " + piece_on_text(then, s) + ", and " + tied_text(then, *t) + ".";
    }
    // Or it simply wins something.
    const std::vector<Move> whole = to_quiet_end(back, first_of(l.moves, 7));
    const int won = material_of(played(back, whole), us) - material_of(back, us);
    if (won < 150) return "";
    const std::string what = tell(back, whole, 0).won;
    return starts(what, "wins ") ? start_ + hit + " " + what + "." : "";
}

// What it costs, what it's good for, and how that ends. Sentences that go on
// after "White plays X.".
std::string Recapper::offer_text(const Board& b, const Offer& o, const std::vector<Move>& before) {
    const Color giver = b.side_to_move(), us = start.side_to_move();
    const std::string gives = giver == us ? "you" : name_of(giver), takes = giver == us ? name_of(opposite(giver)) : "you";
    std::string text = before.empty() ? "" : " That's a sacrifice.";
    // (Not everybody has the prices in mind, and two of them come up a lot.)
    const std::string deal = o.what.price == "a bishop for two pawns" || o.what.price == "a knight for two pawns" ? o.what.price + ", and a " + (o.what.price[2] == 'b' ? "bishop" : "knight") + " is worth three" : o.what.price;
    if (!before.empty() && !before[0].is_null()) text = ", which gives up " + o.what.price + ".";  // (a warning)
    else if (o.what.why == Sacrifice::BACK) text = before.empty() ? "" : " At first " + gives + (giver == us ? " give" : " gives") + " up " + o.what.price + ".";
    else text += " " + capital(gives) + (giver == us ? " give up " : " gives up ") + deal + ", so just counting pieces it's a bad deal.";
    const bool afford = o.what.reason.empty() && state_of(o.score) >= 3 && material_of(played(b, {o.line.begin(), o.line.begin() + std::min<std::size_t>(5, o.line.size())}), giver) >= 100;
    if (afford) text += " But " + gives + (giver == us ? " have" : " has") + " more than enough to afford it: even after that " + gives + (giver == us ? "'re" : "'s") + " still ahead, and the game gets simpler.";
    else if (o.what.reason.empty()) text += " There's no quick win behind it: it's about the long run, and the engine likes what " + gives + (giver == us ? " get." : " gets.");
    else text += o.what.reason + o.again;
    std::vector<Move> claim = before;
    claim.push_back(o.line[0]), claim.push_back(o.line[1]);
    const bool leave = !o.taken && !o.score.mateIn && points(o.score) >= 0.5 + WORSE;
    claimed.push_back({RecapClaim::ACCEPTS, claim, leave});
    if (o.what.why == Sacrifice::KING && !lessonTold) text += " " + o.what.lesson, lessonTold = true;
    if (leave) {
        text += " So " + takes + (giver == us ? " does better to leave it alone" : "'d do better to leave it alone");
        // And then, in the line that is told?
        int won = 0;
        if (before.empty() && !wins && found.line.size() >= 5) {
            const auto after = [&](std::size_t most) { return material_of(played(start, to_quiet_end(start, first_of(found.line, most))), us) - material_of(start, us); };
            won = std::min(after(5), after(7));
        }
        if (won == 100 || won == 200) {
            text += ", with " + bold(played(start, {found.line[0]}), found.line[1]) + " for example. Then you've simply won " + (won == 100 ? "a pawn" : "two pawns");
            claimed.push_back({RecapClaim::WINS, {found.line[0]}});
        }
        text += ".";
        // (The trap is only half of the move: if they don't fall for it, the piece goes on.)
        if (before.empty() && giver == us)
            if (const auto trip = trip_of(start, found.line)) {
                text += " Even then the move has a point: in the best line the " + std::string(word_of(type_of(start.piece_on(trip->from)))) + " goes on to " + square_to_string(trip->to) + " (" + steps_text(start, found.line, *trip) + "). There " + arrived_text(start, found.line, *trip) + ".";
            }
    }
    return text;
}

// As purpose_text. But if something is only won some moves later, the moves that
// lead there come with it: nobody should have to guess where that comes from.
std::string Recapper::won_text(const Board& b, const std::vector<Move>& moves, double least) {
    const std::string what = purpose_text(b, moves, least);
    if (!starts(what, "wins ") && !starts(what, "gets a new")) return what;
    const std::vector<MoveFact> facts = move_facts(b, moves[0], from(moves, 1));
    if (!facts.empty() && facts[0].kind == MoveFact::WINS) return what;
    const std::string route = route_text(b, moves);
    if (!route.empty()) return what + " after " + route;
    // Too far away to see. Then only what the move does now.
    const std::string does = does_text(b, moves, Move(), 1);
    return does.empty() ? what + " some moves later" : does;
}

// Or nothing special happens, and in the end something is missing all the same:
// with the moves that lead there. `line` starts with their answer.
std::string Recapper::cost_of(Move bad, const std::vector<Move>& line) {
    const Color us = start.side_to_move();
    const auto left = [&](const std::vector<Move>& moves) { return material_text(played(start, moves), us); };
    std::vector<Move> whole = to_quiet_end(start, joined(bad, first_of(line, 7)));
    MaterialText then = left(whole);
    double lost = found.materialValue - then.value;
    if (lost < 0.9 || then.text == found.material) return "";
    // Another defence that is nearly as good may keep it.
    if (const Board there = played(start, {bad, line[0]}); !is_over(there)) {
        const std::vector<PlanLine>& ways = ask(there, 2, AGAIN);
        for (const PlanLine& w : ways) {
            if (points(w.score) < points(ways[0].score) - WORSE) continue;
            std::vector<Move> other{bad, line[0]};
            other.insert(other.end(), w.moves.begin(), w.moves.begin() + std::min<std::size_t>(w.moves.size(), 6));
            other = to_quiet_end(start, other);
            const MaterialText kept = left(other);
            if (found.materialValue - kept.value < 0.9) return "";
            if (found.materialValue - kept.value < lost - 0.5) lost = found.materialValue - kept.value, then = kept, whole = other;
        }
    }
    // It may be won back soon after. So look on from there, and count once more:
    // told is what is less bad.
    bool later_ = false;
    if (const Board end = played(start, whole); !is_over(end)) {
        const MaterialText later = material_text(played(end, to_quiet_end(end, first_of(ask(end, 1, AGAIN)[0].moves, 7))), us);
        const double still_ = found.materialValue - later.value;
        if (still_ < 0.9) return "";
        if (still_ < lost - 0.5) lost = still_, then = later, later_ = true;
    }
    claimed.push_back({RecapClaim::COSTS, {bad}, int(lost * 100)});
    const std::string what = starts(then.text, "Material") ? "material is " + std::string(found.materialValue > 0 ? "only " : "") + "even" : (starts(then.text, "You're up") ? "you're only" + then.text.substr(6) : "you" + then.text.substr(3));
    // From which move on does it stay like that?
    std::size_t from_ = whole.size();
    while (!later_ && from_ > 2 && left(first_of(whole, from_ - 1)).text == then.text) --from_;
    if (later_ || from_ > 7 || whole.size() < 2) return " Count the pieces a few moves later: " + what + ".";
    if (from_ == 2) return " Then " + what + ".";
    const Board there = played(start, {bad, whole[1]});
    return " After " + bold(line_to_san(there, {whole.begin() + 2, whole.begin() + from_})) + " " + what + ".";
}

// What their answer to a bad move threatens: often that is the whole point of
// it, and nobody sees it from the answer alone. `line` starts with the answer,
// and `does` is what was said about it. One sentence, or nothing.
std::string Recapper::looming(const Board& at, const std::vector<Move>& line, Move bad, const std::string& does, std::vector<Move>& show) {
    // A check has to be answered first: the threat comes with the move after it.
    std::size_t k = 0;
    while (k + 2 < line.size() && k < 4 && !is_over(played(at, first_of(line, k + 1))) && played(at, first_of(line, k + 1)).in_check()) k += 2;
    const Board there = played(at, first_of(line, k + 1));
    if (is_over(there) || there.in_check()) return "";
    // (If it's just taken back, there's nothing left that could threaten.)
    if (line.size() > k + 1 && line[k + 1].to() == line[k].to()) return "";
    const Board free = pass_from(there);
    if (is_over(free)) return "";
    const PlanLine& next = ask(free, 1, LOOK)[0];
    const Move then = next.moves[0];
    // It comes in the line anyway: then it's told there.
    if (line.size() > k + 2 && line[k + 2].from() == then.from() && line[k + 2].to() == then.to()) return "";
    // Is passing that bad, or is it bad already? And is it still bad there?
    const double now = points(ask(there, 1, LOOK)[0].score);
    if ((points(next.score) - (1 - now) < THREAT && next.score.mateIn <= 0) || next.score.mateIn > 4 || (k && now > bestPoints - WORSE)) return "";
    const std::string what = next.score.mateIn == 1 ? "is checkmate" : next.score.mateIn > 0 ? "mates" : won_text(free, next.moves, 24);
    if (next.score.mateIn <= 0 && (!starts(what, "wins") || what.find("some moves later") != std::string::npos)) return "";
    // "Attacks the queen. The threat is to take the queen."
    if (!k && next.score.mateIn <= 0 && then.from() == line[0].to() && then.is_capture() && does.find("attack") != std::string::npos) return "";
    show.push_back(then);
    std::vector<Move> whole{bad};
    whole.insert(whole.end(), line.begin(), line.begin() + (k + 1));
    whole.push_back(Move()), whole.push_back(then);
    claimed.push_back({RecapClaim::LOOMS, whole});
    const std::string text = "threat is " + bold(free, then) + ", which " + what + ".";
    if (!k) return " The " + text;
    show.push_back(line[k]);
    return " It goes on with " + bold(line_to_san(played(at, {line[0]}), {line.begin() + 1, line.begin() + (k + 1)})) + ", and now the " + text;
}

// After their answer, the best move doesn't work any more: what has moved there
// covers the square it goes to.
std::string Recapper::too_late(const Board& at, Move bad, Move answer) {
    const Move best = found.line[0];
    const Board later = played(at, {answer});
    if (is_over(later) || later.in_check() || best.is_capture() || best.from() == bad.from()) return "";
    const Move again = still(later, best);
    if (again.is_null()) return "";
    const Color them = at.side_to_move();
    const Board then = played(later, {again}), now = played(start, {best});
    if (is_over(then) || exchange(then, again.to(), them) < 90 || exchange(now, best.to(), them) >= 90) return "";
    if (!(piece_attacks(then.piece_on(answer.to()), answer.to(), then.occupied()) & square_bb(again.to()))) return "";
    if (points(ask(later, 1, LOOK)[0].score) - (1 - points(ask(then, 1, LOOK)[0].score)) < THREAT) return "";
    claimed.push_back({RecapClaim::LATE, {bad, answer, again}});
    return " And now " + bold(later, again) + " doesn't work any more: the " + piece_on_text(then, answer.to()) + " covers " + square_to_string(again.to()) + ".";
}

std::string Recapper::pinned_off(const Board& after) const {
    const Move best = found.line[0];
    // It looks as if a pawn or a piece could take back, but it's pinned.
    const Color them = after.side_to_move();
    const Square to = best.to(), king = after.king_square(them);
    if (best.is_capture() && !after.in_check() && takers(after, to).empty())
        for (Bitboard p = after.attackers_to(to) & after.pinned_pieces(them); p;) {
            const Square s = pop_lsb(p);
            for (Bitboard q = line_bb(king, s) & after.pieces(opposite(them)) & ~after.pieces(PAWN); q;) {
                const Square pinner = pop_lsb(q);
                if (!(between_bb(king, pinner) & square_bb(s)) || std::popcount(between_bb(king, pinner) & after.occupied()) != 1 || !(piece_attacks(after.piece_on(pinner), pinner, after.occupied()) & square_bb(s))) continue;
                return " The " + piece_on_text(after, s) + " can't take back: the " + piece_on_text(after, pinner) + " pins it to the king.";
            }
        }
    return "";
}

// The best move wins something, and leaves the piece where it can be taken:
// why can't it be?
std::string Recapper::untouchable(const Board& after, std::vector<Move>& show) {
    const Move best = found.line[0];
    if (is_over(after)) return "";
    if (const std::string pin = pinned_off(after); !pin.empty()) return pin;
    if (!gives_up(start, best)) return "";
    const std::vector<Move> takes = takers(after, best.to());
    if (takes.empty() || (found.line.size() > 1 && found.line[1].to() == best.to())) return "";
    // The way of taking it that is hardest to meet.
    const PlanLine* worst = nullptr;
    Move by;
    for (std::size_t i = 0; i < takes.size() && i < 3; ++i) {
        const Board there = played(after, {takes[i]});
        if (is_over(there)) return "";
        const PlanLine& l = ask(there, 1, LOOK)[0];
        if (!worst || points(l.score) < points(worst->score)) worst = &l, by = takes[i];
    }
    if (points(worst->score) < bestPoints - SAME) return "";
    const Board there = played(after, {by});
    const std::string what = worst->score.mateIn == 1 ? "is checkmate" : worst->score.mateIn > 0 ? "leads to mate" : won_text(there, worst->moves, 30);
    if (worst->score.mateIn <= 0 && !starts(what, "wins")) return "";
    show.push_back(worst->moves[0]);
    claimed.push_back({RecapClaim::ACCEPTS, {best, by}});
    const std::string piece = word_of(type_of(after.piece_on(best.to())));
    return " And the " + piece + " can't be taken: after " + bold(after, by) + " comes " + bold(there, worst->moves[0]) + ", which " + what + ".";
}

// In a quiet position there's often more than one good move, and it helps to
// know that. A longer look has to agree, and more strictly.
void Recapper::tell_as_good() {
    if (!threat.is_null() || wins || takesBack || start.in_check() || found.score.mateIn || !found.quiet) return;
    const std::vector<PlanLine>& wide = best_lines();
    std::vector<std::string> names;
    // (With a longer look at hand, only what is in that.)
    const std::size_t known = seen.empty() ? wide.size() : std::min(seen.size(), wide.size());
    for (std::size_t i = 1; i < known && names.size() < 2; ++i) {
        const Move m = wide[i].moves[0];
        const Board after = played(start, {m});
        if (points(wide[i].score) < bestPoints - SAME || is_over(after)) break;
        if (points(flipped(ask(after, 1, AGAIN)[0].score)) < bestPoints - SAME / 2) continue;
        names.push_back(bold(start, m));
        claimed.push_back({RecapClaim::ALSO, {m}});
    }
    if (names.empty()) return;
    for (Recap::Part& p : found.parts)
        if (p.kind == Recap::Part::MOVE) p.text += " It isn't the only good move: " + listed(names) + (names.size() > 1 ? " are" : " is") + " about as good.";
}

// They had something in mind, and it's still possible: but now it's a mistake.
std::string Recapper::spoiled(const Board& after, std::vector<Move>& show) {
    if (wished.is_null() || after.in_check() || found.line[0].from() == wished.to()) return "";
    const Move again = still(after, wished);
    if (again.is_null() || (found.line.size() > 1 && found.line[1] == again)) return "";
    const Board there = played(after, {again});
    if (is_over(there)) return "";
    const PlanLine& punish = ask(there, 1, LOOK)[0];
    if (points(punish.score) < bestPoints + SPOILED || punish.score.mateIn < 0) return "";
    const Move answer = punish.moves[0];
    const std::string does = punish.score.mateIn > 0 ? "leads to mate" : won_text(there, first_of(punish.moves, 7), 30);
    if (!is_idea(does) && !starts(does, "wins") && !starts(does, "leads")) return "";
    show.push_back(answer);
    claimed.push_back({RecapClaim::SPOILS, {found.line[0], again}});
    return " And it spoils " + bold(pass_from(start), wished) + ": now you'd have " + bold(there, answer) + ", which " + does + ".";
}

// The next moves, as a story. What is left at the end is counted on the board.
// What the best move is good for: what you would play next if they did nothing.
std::string Recapper::next_idea(const Board& after, std::vector<Move>& show, bool alone) {
    const std::vector<Move>& line = found.line;
    if (after.in_check() || is_over(after) || (line.size() > 1 && line[1].to() == line[0].to())) return "";
    const Board free = pass_from(after);
    if (is_over(free)) return "";
    const PlanLine& twice = ask(free, 1, LOOK)[0];
    const Move then = twice.moves[0];
    // It comes in the line anyway: then it's told there.
    if (twice.score.mateIn || (line.size() > 2 && line[2].from() == then.from() && line[2].to() == then.to())) return "";
    const std::string does = purpose_text(free, twice.moves, 30);
    if (!is_idea(does) || std::find(show.begin(), show.end(), then) != show.end()) return "";
    // The line castles on the other side, or makes room for it with another move? Then the plan
    // below would say the opposite. (Any other idea stays: they only found a way to stop it.)
    const bool castles = then.flag() == KING_CASTLE || then.flag() == QUEEN_CASTLE;
    if (castles || (!alone && does.find("room for castling") != std::string::npos))
        for (std::size_t i = 2; i < line.size(); i += 2) {
            if (line[i - 1].to() == then.from()) break;  // taken before it moves
            if (line[i].from() != then.from()) continue;
            if (line[i].to() != then.to()) return "";
            break;
        }
    show.push_back(then);
    claimed.push_back({RecapClaim::LIKES, {line[0], Move(), then}});
    return " Next you'd like to play " + bold(free, then) + ", which " + does + ".";
}

void Recapper::tell_next() {
    if (found.score.mateIn || found.line.size() < 3) return;
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    // Until it's calm: two own moves after the first at most, unless something hangs.
    const std::vector<Move> all{found.line.begin(), found.line.begin() + std::min<std::size_t>(found.line.size(), 7)};
    const std::vector<Move> calm = to_quiet_end(start, all);
    std::size_t end = 3;
    while (end + 2 <= all.size() && end < 5 && (all[end - 1].is_capture() || all[end].is_capture() || played(start, {all.begin(), all.begin() + end}).in_check())) end += 2;

    Board at = played(start, {found.line[0]});
    std::string text;
    Bitboard squares = 0;
    std::vector<Move> moves;
    Move last = found.line[0];
    for (std::size_t i = 1; i < end; ++i) {
        const Move m = all[i];
        const std::vector<Move> rest = from(all, i);
        const bool own = i % 2 == 0;
        std::string does = short_clause(does_text(at, rest, last, 1, &squares));
        const bool back = starts(does, "takes back");
        if (back) does.clear();
        else if (does.empty() && i % 2 == 0)
            if (const std::vector<SmallFact> small = small_facts(at, m); !small.empty()) does = small[0].text, squares |= small[0].squares;
        // (A check isn't "aims the queen at e2".)
        if (i % 2 == 0 && (does.empty() || starts(does, "aims the")) && played(at, {m}).in_check()) does = "gives check";
        // A move of yours with nothing to say about it: what is it for?
        if (own && !back && does.empty())
            if (const std::string quiet = quiet_text(at, rest, last, 0, &squares); !starts(quiet, "is a quiet move") && quiet.find(':') == std::string::npos && quiet.find(". ") == std::string::npos) does = starts(quiet, "simply ") ? quiet.substr(7) : quiet;
        const bool stays = !own && ends_castling(at, m);
        if (stays && (does.empty() || i > 1)) does = "gives up castling";
        // In the middle of an exchange nobody has won anything yet.
        if (i == 3 && starts(does, "wins the ")) does = "takes" + does.substr(4);
        // They do what they wanted: that was told already.
        if (i == 1 && !wished.is_null() && m.from() == wished.from() && m.to() == wished.to()) { text = they + " goes ahead with " + bold(at, m); does.clear(); }
        else if (i == 1) text = back ? they + " takes back with " + bold(at, m) : they + "'s best answer is " + bold(at, m);
        else if (!own) text += back ? " " + they + " takes back with " + bold(at, m) : " " + they + " answers " + bold(at, m);
        else text += back ? ", and you take back with " + bold(at, m) : i == 2 ? ", and then you play " + bold(at, m) : ", and you go on with " + bold(at, m);
        // Of their moves only what you would feel.
        const bool felt = starts(does, "wins") || starts(does, "takes") || starts(does, "attacks") || starts(does, "gives check") || starts(does, "trades") || starts(does, "gets") || starts(does, "protects") || starts(does, "pins");
        if (!does.empty() && (own || (i == 1 && felt) || (i == 3 && m.is_capture() && (starts(does, "takes") || (starts(does, "trades") && does.find(" for ") != std::string::npos))) || does == "gives up castling")) text += ", which " + does;
        if (own) text += ".";
        if (own) moves.push_back(m);
        squares |= square_bb(m.to());
        at.make_move(m);
        last = m;
    }
    if (text.back() != '.') text += ".";
    // What is left?
    // (Not in the middle of it: as long as the line goes on taking, nobody counts.)
    const std::size_t counted = std::min(std::max(calm.size(), end), all.size());
    std::size_t over = counted;
    while (over < found.line.size() && found.line[over].is_capture()) ++over;
    const Board then = played(start, {found.line.begin(), found.line.begin() + std::ptrdiff_t(over)});
    const MaterialText left = material_text(then, us);
    if (calm.size() <= end + 1 && (over == counted || over < found.line.size())) {
        if (left.text == found.material) { if (std::abs(left.value) >= 1) text += std::string(" You're still ") + left.text.substr(7) + "."; }
        else if (starts(left.text, "Material")) text += " And material is even again.";
        else text += (over == counted ? " Count the pieces then: you" : " Once the trades are over, you") + left.text.substr(3) + ".";
    }
    add(Recap::Part::NEXT, Recap::GOES_ON, text, squares, moves);
}

// The moves that look good, and aren't.
void Recapper::tell_others() {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    if (found.score.mateIn > 0 && found.score.mateIn <= 3) return;
    const Move best = found.line[0];
    const std::vector<PlanLine>& wide = best_lines();
    struct Try { Move move; int pull; };  // pull: how tempting it is
    std::vector<Try> tries;
    const auto add_try = [&](Move m, int pull) {
        if (m == best || !is_legal(start, m)) return;
        for (const Try& t : tries) if (t.move == m) return;
        const Board after = played(start, {m});
        const int takes = m.flag() == EP_CAPTURE ? 100 : m.is_capture() ? value_of(type_of(start.piece_on(m.to()))) : 0;
        if (takes) pull += takes - std::max(0, exchange(after, m.to(), opposite(us))) >= 100 ? 40 : 15;
        if (after.in_check()) pull += 20;
        tries.push_back({m, pull});
    };
    const std::vector<PlanLine>& glance = ask(start, 5, GLANCE);  // what stands out at first sight
    for (std::size_t i = 0; i < glance.size(); ++i) if (!glance[i].moves.empty()) add_try(glance[i].moves[0], 25 - 5 * int(i));
    for (std::size_t i = 1; i < wide.size(); ++i) add_try(wide[i].moves[0], 12 - 3 * int(i));
    // What looks free. Everybody sees that first, so it has to be told what
    // comes of it: that is the question a player should ask.
    struct Prey { Square at; Move takes; int value; };
    std::vector<Prey> preys;
    if (!start.in_check() && !takesBack) {
        MoveList legal;
        generate_legal_moves(start, legal);
        for (Bitboard all = start.pieces(opposite(us)); all;) {
            const Square s = pop_lsb(all);
            if (type_of(start.piece_on(s)) == KING || exchange(start, s, us) < 100) continue;
            Move takes;
            for (Move m : legal)
                if (m.to() == s && m.is_capture() && m.flag() != EP_CAPTURE && (takes.is_null() || value_of(type_of(start.piece_on(m.from()))) < value_of(type_of(start.piece_on(takes.from()))))) takes = m;
            if (!takes.is_null()) preys.push_back({s, takes, exchange(start, s, us)});
        }
        std::stable_sort(preys.begin(), preys.end(), [](const Prey& a, const Prey& b) { return a.value > b.value; });
        if (preys.size() > 2) preys.resize(2);
        for (const Prey& p : preys) add_try(p.takes, 200);
    }
    const auto ask_about = [&](const Prey& p, const std::string& text, bool good) {
        const std::string piece = they + "'s " + piece_on_text(start, p.at);
        Recap::Part row{Recap::Part::NOTICE, Recap::BOARD, text, square_bb(p.at), {p.takes}};
        row.name = piece + " can be taken";
        row.good = good;
        const auto place = std::find_if(found.parts.begin(), found.parts.end(), [](const Recap::Part& q) { return q.kind != Recap::Part::STAND && q.kind != Recap::Part::NOTICE; });
        found.parts.insert(place, row);
    };
    // What was seen on the board gets its answer with the move.
    const auto say_too = [&](Move m, bool good) {
        for (Recap::Part& p : found.parts)
            if (p.kind == Recap::Part::MOVE && p.text.find(bold(start, m)) == std::string::npos) p.text += (good ? " Taking the " + piece_on_text(start, m.to()) + " is good, too: " + bold(start, m) + "." : " You can take the " + piece_on_text(start, m.to()) + " with " + bold(start, m) + " as well, but this is better.");
    };
    for (const Prey& p : preys)
        if (best.to() == p.at) ask_about(p, who_protects(start, p.at) + ".", true);
    std::stable_sort(tries.begin(), tries.end(), [](const Try& a, const Try& b) { return a.pull > b.pull; });

    const int now = state_of(found.score);
    std::vector<Move> answers_told;
    int told = 0;
    bool plainTold = false;
    for (std::size_t i = 0; i < tries.size() && i < 3 && told < 2; ++i) {
        const Move m = tries[i].move;
        const Board at = played(start, {m});
        if (is_over(at)) continue;
        const auto prey = std::find_if(preys.begin(), preys.end(), [&](const Prey& p) { return p.takes == m && best.to() != p.at; });
        const int longer = prey != preys.end() ? TAKING : AGAIN;
        LineScore s = flipped(ask(at, 1, prey != preys.end() ? TAKING : LOOK)[0].score);
        if (prey != preys.end() && points(s) > bestPoints - WORSE) {
            const bool same = points(s) >= bestPoints - SAME && found.score.mateIn <= 0;  // nothing is as good as mate
            ask_about(*prey, who_protects(start, prey->at) + ".", true), say_too(m, same);
            claimed.push_back({same ? RecapClaim::TAKES : RecapClaim::MAY_TAKE, {m}});
        }
        if (points(s) > bestPoints - WORSE) continue;
        // A longer look has to agree, and what's told is the milder of the two.
        const PlanLine& reply = ask(at, 1, longer)[0];
        if (points(flipped(reply.score)) > points(s)) s = flipped(reply.score);
        if (points(s) > bestPoints - WORSE) continue;
        const int then = state_of(s);
        const bool quietly = then >= 3 || (now < 0 && then >= now);
        if (quietly && prey != preys.end()) ask_about(*prey, who_protects(start, prey->at) + ".", true), say_too(m, false);
        if (then >= 3) continue;  // it wins as well: nothing to warn about
        // Bad already, and it stays that way: that teaches nothing, and was right
        // in only 8 of 13.
        if (now < 0 && then >= now) continue;
        if (takesBack && !m.is_capture() && !at.in_check()) continue;  // not taking back: nobody has to be told
        const Move answer = reply.moves[0];
        const std::string name = move_text(start, m);
        Bitboard squares = square_bb(m.to());
        std::vector<Move> shows{m, answer};
        std::string text;
        const std::size_t claims = claimed.size();
        const bool plainBefore = plainTold;
        const int takes = m.flag() == EP_CAPTURE ? 100 : m.is_capture() ? value_of(type_of(start.piece_on(m.to()))) : 0;
        const bool grabs = takes && takes - std::max(0, exchange(at, m.to(), opposite(us))) >= 100;
        if (grabs && m.flag() != EP_CAPTURE) text = bold(name) + " grabs the " + piece_on_text(start, m.to()) + ", so it's tempting. ", greedy = true;
        else if (at.in_check()) text = bold(name) + " is a check, so it's tempting. ";
        else if (takes && m.flag() != EP_CAPTURE) text = "Taking the " + piece_on_text(start, m.to()) + " with " + bold(name) + " looks natural. ";
        else if (plainTold) continue;
        else {
            constexpr const char* NORMAL[] = {"% looks like a perfectly normal move. ", "Nothing looks wrong with % at first sight. ", "% looks sensible enough. "};
            text = NORMAL[(int(m.from()) + int(m.to())) % 3], plainTold = true;
            replace_all(text, "%", bold(name));
        }
        // Does it at least stop the threat? Then that's what there is to say about it.
        if (!threat.is_null() && !grabs && !at.in_check() && still(at, threat) != answer) {
            const Move again = still(at, threat);
            const Board there = again.is_null() ? at : played(at, {again});
            const bool over = !again.is_null() && is_over(there);
            if (again.is_null() || (!over && points(ask(there, 1, LOOK)[0].score) >= bestPoints - 0.03)) {
                text = bold(name) + " stops " + bold(pass_from(start), threat) + " as well. ";
                if (!again.is_null()) claimed.push_back({RecapClaim::STOPPED, {m, again}});
            }
        }
        if (s.mateIn < 0) text += "But " + bold(at, answer) + (s.mateIn == -1 ? " is checkmate." : " starts a checkmate in " + std::to_string(-s.mateIn) + ".");
        else {
            const bool same = !threat.is_null() && still(at, threat) == answer;
            Bitboard shown = 0;
            // What the answer does at once is easier to see than what comes of it.
            std::string why = short_clause(does_text(at, reply.moves, m, 1, &shown));
            if (!starts(why, "attacks the") && !starts(why, "wins the") && !starts(why, "takes the") && !starts(why, "pins")) why = won_text(at, first_of(reply.moves, 6), 30);
            if (m.is_capture() && !grabs && answer.to() == m.to()) why = "takes back";
            squares |= shown;
            // (What the threat does was told in step 2.)
            const bool hits = starts(why, "wins") || starts(why, "takes") || starts(why, "attacks") || starts(why, "forks") || starts(why, "pins") || starts(why, "mates");
            // Its point may be what it threatens. Then that is told, and not some
            // side effect of it.
            const bool checks = played(at, {answer}).in_check();
            const std::string loom = checks || (hits && !starts(why, "attacks") && !starts(why, "pins")) ? "" : looming(at, reply.moves, m, why, shows);
            if (!loom.empty() && !hits) why.clear();
            if (same) text += "But it does nothing about " + bold(at, answer) + (why.empty() || !hits ? "" : ", which " + why);
            else if (std::find(answers_told.begin(), answers_told.end(), answer) != answers_told.end()) continue;
            else text += "But then " + they + " has " + bold(at, answer) + (why.empty() ? "" : ", which " + why);
            // Something is given up for it: then that has to be explained.
            std::string gift;
            if (const std::optional<Offer> o = s.mateIn ? std::nullopt : offer_of(at, reply.moves, reply.score); o && !o->what.reason.empty()) {
                gift = offer_text(at, *o, {m});
                if (!why.empty() && text.size() > why.size() && text.compare(text.size() - why.size(), why.size(), why) == 0) text.erase(text.size() - why.size() - 8);
                text += gift;
                squares |= o->what.squares;
            } else text += ".";
            // Does that explain it? A piece that is taken does. Else it takes a
            // few more moves until everybody can see it.
            // (Nor is there more to say if the moves were told already.)
            const bool clear = !gift.empty() || starts(why, "mates") || (starts(why, "wins") && why.find(" after **") != std::string::npos) || (starts(why, "wins") && (names_piece(why) || now - then < 2));
            if (!clear) {
                text += loom;
                std::string more = loom.empty() ? point_of(at, reply.moves, m, now - then >= 2, false, shows) : "";
                if (more.empty() && checks) more = looming(at, reply.moves, m, why, shows);
                if (more.empty()) more = cost_of(m, reply.moves);
                if (more.empty() && loom.empty() && !same) more = too_late(at, m, answer);
                if (more.empty() && loom.empty()) more = point_of(at, reply.moves, m, now - then >= 2, true, shows);
                // Or only the chance is gone.
                const Board later = played(at, {answer});
                if (more.empty() && !same && now > 0 && then >= -1 && !is_over(later) && !later.in_check() && best.from() != m.from() && still(later, best).is_null()) more = " And " + bold(start, best) + " isn't possible any more.";
                // Nothing to point at: then another move makes a better example.
                if (more.empty() && loom.empty() && !hits && !same && prey == preys.end()) {
                    claimed.resize(claims), plainTold = plainBefore;
                    continue;
                }
                text += more;
            }
            text += " ";
            if (then >= now) text += now > 0 ? std::string("You'd still be ") + state_text(then) + ", but by much less." : "It isn't lost yet, but it's worse for you.";
            else if (now > 0 && then <= 0) text += then == 0 ? "And your advantage is gone: " + would_be(0, they) + "." : "And suddenly " + would_be(then, they) + ".";
            else if (then > 0) text += now >= 3 && then == 2 ? "You'd still be better, but a big part of your advantage is gone." : std::string("You'd only be ") + state_text(then) + ".";
            else text += capital(would_be(then, they)) + ".";
        }
        answers_told.push_back(answer);
        add(Recap::Part::ALTERNATIVE, "Looks good, but fails", text, squares, shows);
        if (prey != preys.end()) {
            found.parts.back().answers = true;
            found.traps |= square_bb(prey->at);
            const std::string who = who_protects(start, prey->at);
            ask_about(*prey, (starts(who, "nothing") ? "it looks free, as " : starts(who, "only ") ? "it looks easy to win: " : "it looks easy to win, even though ") + who + ".", false);
        }
        claimed.push_back({RecapClaim::WORSE, {m}});
        claimed.push_back({RecapClaim::ENDS, {m}, then});
        ++told;
    }
}

// What to take along. Only if this position really was an example of it.
void Recapper::tell_lesson() {
    const Move best = found.line[0];
    const Color us = start.side_to_move();
    const PieceType mover = type_of(start.piece_on(best.from()));
    const bool trades = best.is_capture() && best.flag() != EP_CAPTURE && mover != PAWN && type_of(start.piece_on(best.to())) != PAWN && value_of(mover) == value_of(type_of(start.piece_on(best.to())));
    const std::vector<MoveFact> facts = move_facts(start, best, from(found.line, 1));
    const bool offers = std::any_of(facts.begin(), facts.end(), [](const MoveFact& f) { return f.kind == MoveFact::OFFERS_TRADE; });
    const bool attacks = std::any_of(facts.begin(), facts.end(), [](const MoveFact& f) { return f.kind == MoveFact::ATTACKS && f.weight >= 40; });
    const bool open = !threat.is_null() && played(pass_from(start), {threat}).in_check() && !(file_bb(file_of(start.king_square(us))) & start.pieces(us, PAWN));
    std::string text;
    const bool check = played(start, {best}).in_check();
    if (found.score.mateIn > 0) text = check ? "Always look at the checks first. If one of them leads to mate, nothing else matters." : "Not every mate starts with a check. Taking away the last squares of the king can be stronger.";
    else if (!threat.is_null() && trades && found.materialValue >= 2) text = "When you're ahead and under fire, trade pieces. Every attacker that leaves the board makes the attack weaker, and your extra material stays.";
    else if (!threat.is_null() && greedy) text = "Before you grab something, ask what the other side would play next. Safety first, then the pawns.";
    else if ((trades || (offers && !wins && threat.is_null())) && found.materialValue >= 2) text = "When you're ahead, trade pieces. The fewer are left, the less can go wrong.";
    else if (!threat.is_null() && best.from() == threat.to() && attacks) text = "If a piece is attacked, don't just move it away. Look for a square where it attacks something itself.";
    else if (!threat.is_null() && (best.flag() == KING_CASTLE || best.flag() == QUEEN_CASTLE)) text = "Castle in time. Many tricks only work while the king is still in the middle.";
    else if (!threat.is_null() && attacks) text = "The best defense is often a threat of your own.";
    else if (!threat.is_null() && open) text = "When your king is open, look at their checks before anything else.";
    else if (wins && (best.is_capture() || check)) text = "Look at checks, captures and attacks first. That's how you find moves like this one.";
    else if (greedy) text = "Not everything that can be taken should be taken. Look one move further.";
    if (!text.empty()) add(Recap::Part::LESSON, "Remember", text);
}

namespace {

// Every sentence starts with a capital, but "30... h5" isn't a new one.
std::string sentences(std::string s) {
    for (std::size_t i = 1; i + 2 < s.size(); ++i)
        if (s[i] == '.' && s[i + 1] == ' ' && s[i - 1] != '.' && !(s[i - 1] >= '0' && s[i - 1] <= '9') && s[i + 2] >= 'a' && s[i + 2] <= 'z') s[i + 2] = char(s[i + 2] - 'a' + 'A');
    return s;
}

// An imbalance, called what somebody would call it: "Your two bishops".
std::string name_of(const Imbalance& i, Color us) {
    std::string s = to_you(i.name, us);
    if (starts(s, "your ")) s[0] = 'Y';
    return s;
}

Bitboard hits_of(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }

// A king in less cover than the other one, in the list of who has what. The heading says who
// has the safer one, so this is about the other: "yours on f2 is in more danger: no pawn
// covers it on the f-file".
std::string king_text(const KingView& v, Color us, std::string cover) {
    if (const std::size_t at = cover.find(';'); at != std::string::npos) cover.resize(at);
    replace_all(cover, ", right next to it", "");
    if (starts(cover, "no pawn of its own is left on ") || starts(cover, "no pawn of your own is left on ")) {
        const std::size_t on = cover.find(" on "), end = cover.find(" to hide behind");
        cover = "no pawn covers it" + cover.substr(on, end == std::string::npos ? end : end - on);
    }
    const std::string who = v.side == us ? "yours" : name_of(v.side) + "'s";
    if (v.place == KingView::MIDDLE) return who + " is still in the middle" + (cover.empty() ? "" : starts(cover, "it can't castle") ? " and" + cover.substr(2) : ", and " + cover);
    return who + " on " + square_to_string(v.king) + (v.place == KingView::OUT ? " is out in the open" : " is in more danger") + (cover.empty() ? "" : ": " + cover);
}

// The same in the list of who has what, where it stands under its owner.
bool is_king_row(const Recap::Part& p) { return p.kind == Recap::Part::LINK && p.good && (p.has == "Safer king" || p.has == "A king to aim at"); }
void name_as_had(Recap::Part& p, const Imbalance& i, Color us, const Board& b) {
    p.material = i.kind == Imbalance::MATERIAL;
    std::string name = i.name;
    if (const std::size_t at = name.find("'s "); at != std::string::npos) name = name.substr(at + 3);
    std::string detail = to_you(i.detail, us);
    if (starts(detail, "You ") || starts(detail, "Your ")) detail[0] = 'y';
    if (i.good == us && i.kind != Imbalance::KING && i.kind != Imbalance::BAD_BISHOP) replace_all(detail, "its center", "your center"), replace_all(detail, "its own", "your own");
    const std::string whole = to_you(i.name, us);
    switch (i.kind) {
        case Imbalance::MATERIAL: detail.clear(); if (const std::size_t at = name.find(" ("); at != std::string::npos) detail = name.substr(at + 2, name.size() - at - 3), name = name.substr(0, at); if (name.size() >= 34) name = "More material", detail = i.detail; break;
        case Imbalance::LONE_BISHOP: name = "The only " + name; if (const std::size_t at = detail.find(", and no "); at != std::string::npos) detail = detail.substr(at + 6); else detail.clear(); break;
        case Imbalance::BAD_BISHOP: name = "A bad bishop to play against", detail = whole.substr(0, whole.find(" bad ")) + whole.substr(whole.find(" bad ") + 4) + " is stuck behind its own pawns"; break;
        case Imbalance::PAWNS: name = "Better pawns", detail = whole + (starts(detail, "on ") ? " " + detail : ""); break;
        case Imbalance::SPACE: name = "More space"; if (const std::size_t at = detail.find(" take"); at != std::string::npos) detail = detail.substr(0, at); break;
        case Imbalance::KING: name = king_view(b, i.good).place == KingView::MIDDLE ? "A king to aim at" : "Safer king", detail = king_text(king_view(b, opposite(i.good)), us, detail); break;
        case Imbalance::ACTIVE_KING: detail.clear(); break;
        case Imbalance::DEVELOPMENT: if (const std::size_t at = detail.find("n't developed "), end = at == std::string::npos ? at : detail.find(", and ", at); end != std::string::npos) detail.resize(end); break;
        case Imbalance::BETTER_MINORS: replace_all(detail, "stands on an outpost: no pawn can ever chase it away", "stands where no pawn can chase it away"); break;
        default: break;
    }
    if (starts(detail, "Your ")) detail[0] = 'y';
    replace_all(detail, ", right next to it", "");
    p.has = capital(name), p.detail = detail;
}

// A rook on an open file wants to go in; on a half-open one it presses the pawn.
// (`line`: if it goes in there soon, then on that square.)
std::string rook_plan(const Board& b, Color us, const std::vector<Move>& line) {
    for (const bool half : {false, true})
        for (Bitboard r = b.pieces(us, ROOK); r;) {
            const Square s = pop_lsb(r);
            const Bitboard file = file_bb(file_of(s)), theirs = file & b.pieces(opposite(us), PAWN) & ahead_of(us, s);
            if (file & b.pieces(us, PAWN)) continue;
            if (!half && !theirs) {
                Square in = Square(file_of(s) + 8 * (us == WHITE ? 6 : 1));
                for (std::size_t k = 0; k < line.size() && k <= 4; k += 2)
                    if (line[k].from() == s) { if (file_of(line[k].to()) == file_of(s) && relative_rank(us, line[k].to()) >= 5 && !line[k].is_capture()) in = line[k].to(); break; }
                if (relative_rank(us, s) >= 5 || (between_bb(s, in) & b.occupied()) || b.piece_on(in) != NO_PIECE) continue;
                const std::string to = square_to_string(in);
                if (const Bitboard by = b.attackers_to(in) & b.pieces(opposite(us))) return "the way in is " + to + ". " + capital(whats_on(b, by)) + (count_of(by) > 1 ? " cover" : " covers") + " it, so " + (count_of(b.pieces(us, ROOK) | b.pieces(us, QUEEN)) > 1 ? "put a second heavy piece on the file, or trade what covers it" : "trade or chase away what covers it");
                const Bitboard pawns = piece_attacks(b.piece_on(s), in, b.occupied()) & b.pieces(opposite(us), PAWN) & (RANK_1_BB << (8 * rank_of(in)));
                return to + " is the way in, and nothing covers it" + (pawns ? ": from there the rook attacks " + whats_on(b, pawns) + " from the side" : "");
            }
            if (half && theirs && !(between_bb(s, us == WHITE ? lsb(theirs) : Square(63 - std::countl_zero(theirs))) & b.occupied())) {
                const Square at = us == WHITE ? lsb(theirs) : Square(63 - std::countl_zero(theirs));
                return "the pawn on " + square_to_string(at) + " is the target: the rook attacks it down the file, and " + who_protects(b, at);
            }
        }
    return "";
}
std::string minor_plan(const Board& b, const Imbalance& i, bool own, Color us) {
    const Color has = own ? us : opposite(us);
    if (i.detail.find("outpost") != std::string::npos)
        for (Bitboard p = i.squares; p;) {
            const Square s = pop_lsb(p);
            if (!is_outpost(b, has, s)) continue;
            const Bitboard prey = hits_of(b, s) & b.pieces(opposite(has)) & ~b.pieces(KING);
            const std::string piece = word_of(type_of(b.piece_on(s)));
            if (!own) return "trade the " + piece + " on " + square_to_string(s) + " off: only a piece can get rid of it" + (prey ? ", and it attacks " + whats_on(b, prey) : "");
            return "keep the " + piece + " on " + square_to_string(s) + (prey ? ": it attacks " + whats_on(b, prey) : ", and only trade it for something better");
        }
    if (i.detail.find("can hardly move") != std::string::npos || i.detail.find("nowhere to go") != std::string::npos)
    {
        // Which one is it, and what is in its way?
        const Color stuck = opposite(has);
        Bitboard one = i.squares & b.pieces(stuck) & (b.pieces(KNIGHT) | b.pieces(BISHOP));
        if (count_of(one) == 1) {
            const Square s = lsb(one);
            const std::string piece = piece_on_text(b, s);
            if (own && file_of(s) <= 2) return "play on the kingside: the " + piece + " is far away from there, and can hardly get out to help";
            if (own && file_of(s) >= 5) return "play on the queenside: the " + piece + " is far away from there, and can hardly get out to help";
            const Bitboard way = hits_of(b, s) & b.pieces(stuck) & ~b.pieces(KING);
            if (!own && way) { const std::string what = whats_on(b, way); return "get your " + piece + " out first: your " + what.substr(4) + (count_of(way) > 1 ? " are" : " is") + " in its way"; }
        }
        return own ? "play where that piece can't help, before it gets back into the game" : "get that piece back into the game first";
    }
    return "";
}
std::string passer_plan(const Board& b, const Imbalance& i, bool own, Color us) {
    const Color has = own ? us : opposite(us);
    if (count_of(i.squares) != 1) return "";
    const Square s = lsb(i.squares), next = Square(int(s) + (has == WHITE ? 8 : -8));
    const std::string to = square_to_string(next);
    if (b.piece_on(next) != NO_PIECE) {
        const std::string piece = piece_on_text(b, next);
        if (color_of(b.piece_on(next)) == has) return own ? "your own " + piece + " is in its way: move that, and it can go on" : "";
        return own ? "the " + piece + " blocks it: drive that piece away, and it can go on" : "your " + piece + " blocks it, and should stay there";
    }
    const Bitboard by = b.attackers_to(next) & b.pieces(opposite(has));
    if (own) return by ? "to go on it needs " + to + ", and " + whats_on(b, by) + (count_of(by) > 1 ? " cover" : " covers") + " that: support the square, then push" : "nothing covers " + to + ", so it can go on, and somebody always has to watch it";
    return "put a piece in front of it, best on " + to + ": a passed pawn that can't move is only something to protect";
}

// The plan that comes from having it (`own`), or from the other side having it.
std::string plan_from(const Board& b, const Imbalance& i, bool own, const std::string& they, const std::vector<Move>& line) {
    const std::string shade = i.name.find("light") != std::string::npos ? "light" : "dark";
    const Color us = own ? i.good : opposite(i.good);
    if (i.kind == Imbalance::BETTER_ROOKS && own) if (const std::string p = rook_plan(b, us, line); !p.empty()) return p;
    if (i.kind == Imbalance::BETTER_MINORS) if (const std::string p = minor_plan(b, i, own, us); !p.empty()) return p;
    if (i.kind == Imbalance::PASSED_PAWN) if (const std::string p = passer_plan(b, i, own, us); !p.empty()) return p;
    if (i.kind == Imbalance::PAWNS && own && count_of(i.squares) == 1) return "attack it with pieces: " + who_protects(b, lsb(i.squares));
    if (i.kind == Imbalance::PAWNS && !own && count_of(i.squares) == 1) return "look after it (" + who_protects(b, lsb(i.squares)) + "), or trade it off for one of " + they + "'s pawns";
    if (i.kind == Imbalance::BISHOP_PAIR && own)
        for (Bitboard p = b.pieces(us, PAWN); p;) {
            const Square s = pop_lsb(p);
            if (const Bitboard foe = pawn_attacks(us, s) & b.pieces(opposite(us), PAWN) & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)))
                return "open the position up: the pawns on " + square_to_string(s) + " and " + square_to_string(lsb(foe)) + " can take each other, and each trade gives your bishops longer diagonals";
        }
    if (i.kind == Imbalance::DEVELOPMENT && !own) {
        const Bitboard home = (b.pieces(us, KNIGHT) | b.pieces(us, BISHOP)) & (us == WHITE ? RANK_1_BB : RANK_8_BB);
        if (home && count_of(home) <= 3) return "get " + yours(whats_on(b, home)) + " out before the game opens up";
    }
    if (i.kind == Imbalance::KING) { const KingView v = king_view(b, opposite(i.good)); return own ? attack_plan(b, v) : defence_plan(b, v); }
    switch (i.kind) {
        case Imbalance::BISHOP_PAIR: return own ? "open the position up: two bishops love long diagonals" : "trade one of them off, or keep the position closed";
        case Imbalance::LONE_BISHOP: return own ? "play on the " + shade + " squares, where nobody can challenge that bishop" : "watch the " + shade + " squares, and trade that bishop if you can";
        case Imbalance::BAD_BISHOP: return own ? "keep its pawns blocked, and don't trade it off" : "trade it, or move the pawns out of its way";
        case Imbalance::BETTER_ROOKS:
            // (In already: behind the pawns, or on the row in front of them.)
            for (Bitboard r = own ? b.pieces(us, ROOK) : 0; r;) if (const Square s = pop_lsb(r); relative_rank(us, s) >= 6) return "the one on " + square_to_string(s) + " is behind " + they + "'s pawns already: keep it there, and attack them from behind";
            if (!own && i.detail.find("-file") == std::string::npos) return "get your own rooks into play, or trade a pair of them";
            return own ? std::string("get ") + (i.many ? "one of them" : "it") + " in among " + they + "'s pieces, where it attacks pawns from behind" : "challenge " + std::string(i.many ? "them" : "it") + " on the file, or trade rooks";
        case Imbalance::BETTER_MINORS: return i.many ? (own ? "keep your good pieces, and don't trade them for bad ones" : "trade the good ones off, or chase them away") : own ? "keep it, and don't trade it for a worse piece" : "trade it off, or chase it away";
        case Imbalance::BETTER_QUEEN: return own ? "keep the queens on: yours does more than " + they + "'s" : "offer to trade queens: yours does less, so you lose less";
        case Imbalance::PASSED_PAWN: if (i.many) return own ? "support them, and push when the way is free: somebody always has to watch them" : "put your pieces in front of them: passed pawns that can't move are only something to protect"; return own ? "support it, and push when the way is free: somebody always has to watch it" : "put a piece in front of it: a passed pawn that can't move is only something to protect";
        case Imbalance::PAWNS: return own ? "attack what can't be protected by a pawn, so that " + they + "'s pieces are tied down" : "protect " + std::string(i.many ? "them, or get rid of them" : "it, or get rid of it") + " by trading pawns";
        case Imbalance::SPACE: return own ? "keep the pieces on: in a cramped position they get in each other's way" : "trade pieces, so that the others have room to breathe";
        case Imbalance::DEVELOPMENT: return own ? "open the game now, before " + they + " catches up" : "get your last pieces out before the game opens up";
        case Imbalance::ACTIVE_KING: return own ? "use the king: it can attack pawns now" : "bring your own king out, too";
        default: return "";
    }
}

// What goes on after an arrow starts small, unless it's a name.
std::string after_arrow(std::string s) {
    if (!s.empty() && !starts(s, "White") && !starts(s, "Black")) s[0] = char(std::tolower(static_cast<unsigned char>(s[0])));
    return s;
}

// "18. Rd7 brings the rook in": the move in bold.
std::string bold_moves(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        std::size_t e = i;
        while (e < s.size() && s[e] >= '0' && s[e] <= '9') ++e;
        const bool word = i == 0 || s[i - 1] == ' ' || s[i - 1] == '(';
        std::size_t dots = e;
        while (dots < s.size() && s[dots] == '.') ++dots;
        if (word && e > i && (dots == e + 1 || dots == e + 3) && dots + 1 < s.size() && s[dots] == ' ') {
            std::size_t end = dots + 1;
            while (end < s.size() && s[end] != ' ' && s[end] != ',' && s[end] != ':') ++end;
            if (s[end - 1] == '.') --end;
            out += bold(s.substr(i, end - i));
            i = end;
        } else out += s[i++];
    }
    return out;
}

// Who has more, and the plan that comes from it. The rule is one for people: in
// their games whoever was two or three pawns ahead scored 64% without trades in
// the next moves, and 71% with some. With one pawn it made no difference, and
// for an engine it never does (tools/trade_check.cpp). So it's told from two
// pawns on, and with what the engine says about it here.
// Seen on the board; what the line does about it; and what to do about it in general.
struct Link { Recap::Part see; std::optional<Recap::Part> use; std::string todo = {}; bool known = false; Imbalance::Kind kind = Imbalance::COUNT; };  // (known: the first sentence said it)
Recap::Part used(const Recap::Part& seen, std::string text, std::vector<Move> moves) {
    Recap::Part p = seen;
    p.kind = Recap::Part::USE, p.heading = Recap::BEST, p.text = std::move(text), p.moves = std::move(moves), p.leads = true;
    p.name = p.name.substr(0, p.name.find(" ("));  // (the detail was told already)
    p.has.clear(), p.detail.clear();
    return p;
}
// Is this row what the best move does about that one?
bool is_about(const Recap::Part& use, const Recap::Part& row) {
    return use.kind == Recap::Part::USE && (row.kind == Recap::Part::LINK || row.kind == Recap::Part::NOTICE) && row.name.substr(0, row.name.find(" (")) == use.name;
}
// Facts that are only told because of what the move does about them go when that
// is gone: "The center is locked", and nothing follows from it.
void drop_lonely(std::vector<Recap::Part>& parts) {
    for (std::size_t i = parts.size(); i-- > 0;)
        if (parts[i].kind == Recap::Part::NOTICE && parts[i].needsUse && std::none_of(parts.begin(), parts.end(), [&](const Recap::Part& u) { return is_about(u, parts[i]); }))
            parts.erase(parts.begin() + std::ptrdiff_t(i));
}
// Which trade that is about, and what is left after it.
std::string trade_advice(const Board& b, bool ahead) {
    const Color us = b.side_to_move(), them = opposite(us);
    const Color weaker = ahead ? them : us;
    // An attack on their king needs the queen. Then it isn't about her.
    const bool attack = king_view(b, them).weight >= KingView::ENOUGH;
    // The one with the better queen wants to keep her, whoever has more.
    const auto reach = [&](Color c) { return b.pieces(c, QUEEN) ? count_of(hits_of(b, lsb(b.pieces(c, QUEEN))) & ~b.pieces(c)) : 0; };
    const bool better = ahead ? reach(us) >= reach(them) + 4 : reach(them) >= reach(us) + 4;
    PieceType about = PAWN;
    for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT})
        if (about == PAWN && !(t == QUEEN && (better || (ahead && attack))) && b.pieces(us, t) && b.pieces(them, t)) about = t;
    if (about == PAWN) return "";
    const bool many = count_of(b.pieces(us, about)) > 1 || count_of(b.pieces(them, about)) > 1;
    if (count_of(b.pieces(weaker) & ~b.pieces(PAWN) & ~b.pieces(KING)) > 4) return "";  // what is left isn't little
    std::vector<std::string> left;
    for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT})
        if (const int n = count_of(b.pieces(weaker, t)) - (t == about ? 1 : 0); n > 0) left.push_back(n > 1 ? number_text(n) + " " + word_of(t) + "s" : std::string("a ") + word_of(t));
    const std::string who = weaker == us ? "you" : name_of(weaker), has = weaker == us ? "have" : "has";
    const std::string rest = left.empty() ? who + " " + has + " only pawns left" : who + " " + has + " only " + listed(left) + " left";
    const std::string pair = about == QUEEN ? "queens" : std::string(word_of(about)) + "s";
    // Two that face each other: that trade is there already.
    std::string facing;
    for (Bitboard p = b.pieces(us, about); p && facing.empty();) {
        const Square s = pop_lsb(p);
        if (const Bitboard foe = piece_attacks(b.piece_on(s), s, b.occupied()) & b.pieces(them, about)) facing = square_to_string(s) + " and " + square_to_string(lsb(foe));
    }
    if (ahead) return "trade " + std::string(about == QUEEN ? "queens" : many ? "a pair of " + pair : pair) + " if you can" + (facing.empty() ? "" : " (those on " + facing + " face each other already)") + ": then " + rest + " to fight back with";
    return "keep the " + pair + " on" + (facing.empty() ? "" : " (those on " + facing + " face each other, so watch out)") + ": without " + (about == QUEEN ? "yours" : many ? "one of yours" : "yours") + " " + rest + " to make trouble with";
}
std::optional<Link> material_link(const Recap& r, const std::string& they) {
    const double v = r.materialValue;
    const int state = state_of(r.score);
    if (std::abs(v) < Recapper::LEAD || std::abs(state) == 5) return {};
    const bool ahead = v > 0;
    const std::size_t big = r.material.find(ahead ? "You're up " : "You're down "), small = r.material.find(ahead ? "you're up " : "you're down ");
    const std::size_t at = std::min(big, small);
    if (at == std::string::npos) return {};
    Link l{{Recap::Part::LINK, Recap::BOARD, "", 0, {}}, {}};
    l.see.name = capital(r.material.substr(at + 7));
    l.see.good = ahead;
    l.known = true, l.kind = Imbalance::MATERIAL;
    const Trade trade = trade_in(r.start, r.line, 5);
    const bool own = trade.when >= 0 && trade.when % 2 == 0;
    const std::string move = own ? bold(played(r.start, first_of(r.line, trade.when)), trade.move) : "";
    if (ahead) {
        const std::string which = trade_advice(r.start, true);
        l.todo = !which.empty() && state > 0 ? which + "." : state <= 0 ? "trade pieces: " + they + " makes up for it with active ones, and every one that goes helps you." : "trade pieces: the fewer " + they + " has left, the harder it is to fight back.";
        if (own) l.use = used(l.see, trade.when == 0 ? move + " trades pieces, and that's what you want: the fewer " + they + " has left, the harder it is to fight back." : "then " + move + " trades pieces: the fewer " + they + " has left, the harder it is to fight back.", {trade.move});
        else if (trade.when > 0) l.use = used(l.see, "that happens soon: " + they + " trades with " + bold(played(r.start, first_of(r.line, trade.when)), trade.move) + ".", {});
        else if (!r.trade.is_null()) l.use = used(l.see, bold(r.start, r.trade) + " would trade at once, and it's about as good.", {r.trade});
        return l;
    }
    if (state >= 1) return {};  // something else is going on than who has more
    const std::string which = trade_advice(r.start, false);
    l.todo = !which.empty() ? which + "." : "avoid trades, and keep your pieces active: with every piece that goes, it gets easier for " + they + ".";
    if (own && trade.when == 0) l.use = used(l.see, "normally you'd avoid trades, but here " + move + " is still the best move.", {trade.move});
    return l;
}

// A king in danger, whatever the score makes of it: what is wrong there, where
// to break in, and what the best line does about that.
// (Taking the queens off has to say the same: then the king with the worse look was the
// one that got mated in 90% instead of 84%.)
std::optional<Link> king_link(const Recap& r, std::optional<double> queens) {
    const Color us = r.start.side_to_move();
    const KingView ours = king_view(r.start, us), theirs = king_view(r.start, opposite(us));
    const bool own = theirs.weight >= ours.weight;  // yours to attack
    const KingView& v = own ? theirs : ours;
    // (Well ahead, and that king in the open: it isn't attacked, but it's what matters.)
    if (const auto safe = ours.weight < KingView::ENOUGH && !r.score.mateIn ? king_first(r.start, r.line) : std::nullopt) {
        const Square k = r.start.king_square(us);
        std::vector<std::string> files;
        for (const int f : bare_files(r.start, us)) files.push_back("the " + file_text(f));
        const std::string open = "no pawn covers it on " + listed(files);
        Link l{{Recap::Part::LINK, Recap::BOARD, "", safe->squares, {}}, {}};
        l.kind = Imbalance::KING;
        l.see.name = "Your king on " + square_to_string(k) + " stands in the open (" + open + ")", l.see.good = false, l.see.key = true;
        l.see.has = bare_files(r.start, opposite(us)).size() < files.size() ? "Safer king" : "A king to aim at";
        l.see.detail = "yours on " + square_to_string(k) + " stands in the open: " + open;
        l.todo = "get it behind your pawns.";
        return l;
    }
    if (v.weight < KingView::ENOUGH || v.weight < (own ? ours : theirs).weight + 10) return {};
    const Trade trade = trade_in(r.start, r.line, 4);
    if (own && trade.when >= 0 && trade.queens) return {};
    if (queens && !r.score.mateIn && (v.side == BLACK ? *queens : -*queens) < 0) return {};
    Link l{{Recap::Part::LINK, Recap::BOARD, "", v.squares, {}}, {}};
    l.kind = Imbalance::KING;
    // An open king is one thing, somebody there to use it another: together they
    // count most (aimed_at in patterns.h).
    std::string cover = v.cover;
    if (const Bitboard aimed = aimed_at(r.start, v.side); !cover.empty()) {
        const int n = count_of(aimed);
        if (n >= 2) cover += "; " + number_text(n) + (own ? " of your pieces look at the king" : " of " + name_of(opposite(us)) + "'s pieces look at the king");
        else if (!n) cover += own ? "; but none of your pieces looks at the king yet" : "; but none of " + name_of(opposite(us)) + "'s pieces looks at the king yet";
    }
    l.see.name = to_you(v.name(), us) + (cover.empty() ? "" : " (" + to_you(cover, us) + ")");
    l.see.good = own;
    l.see.has = v.place == KingView::MIDDLE ? "A king to aim at" : "Safer king", l.see.detail = king_text(v, us, to_you(cover, us));
    if (starts(l.see.detail, "Your ")) l.see.detail[0] = 'y';
    replace_all(l.see.detail, ", right next to it", "");
    l.todo = to_you(own ? attack_plan(r.start, v) : defence_plan(r.start, v), us) + ".";
    const auto friends = [&](const Board& b, Square s) { return b.attackers_to(s) & b.pieces(us) & ~b.pieces(KING); };
    for (std::size_t i = 0; i < r.line.size() && i <= 4; i += 2) {
        const Board at = played(r.start, first_of(r.line, i)), after = played(r.start, first_of(r.line, i + 1));
        const Move m = r.line[i];
        const PieceType mover = type_of(at.piece_on(m.from()));
        const std::string spot = v.spot == NO_SQUARE ? "" : square_to_string(v.spot);
        std::string does;
        if (own) {
            if (v.spot != NO_SQUARE && m.to() == v.spot) does = "breaks in on " + spot + (after.in_check() ? ", with check" : "");
            else if (const std::vector<Move> by = count_of(v.guards) == 1 && gives_up(at, m) ? takers(after, m.to()) : std::vector<Move>(); std::any_of(by.begin(), by.end(), [&](Move t) { return (v.guards & square_bb(t.from())) != 0; }))
                does = "is about exactly that: if the " + std::string(word_of(type_of(at.piece_on(lsb(v.guards))))) + " takes, " + spot + " is left to the king alone";
            else if (m.is_capture() && (v.guards & square_bb(m.to()))) does = "takes the " + std::string(word_of(type_of(at.piece_on(m.to())))) + " that protects " + spot;
            else if (v.spot != NO_SQUARE && count_of(friends(after, v.spot)) > count_of(friends(at, v.spot))) {
                const int n = count_of(friends(after, v.spot));
                does = "goes for " + spot + (n > 1 ? ": now " + std::string(NUMBERS[std::min(n, 9)]) + " of your pieces attack it" : "");
            }
        } else if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) does = "castles, and the king is out of there";
        else if (v.way & square_bb(m.from())) does = count_of(v.way) == 1 ? "clears the way, so now it can castle" : "gets out of the way of castling";
        else if (m.is_capture() && (v.attackers & square_bb(m.to()))) does = "takes the " + std::string(word_of(type_of(at.piece_on(m.to())))) + " that attacks " + spot;
        else if (trade.when == int(i) && trade.queens) does = "trades the queens, and most of the danger is gone";
        else if (mover != KING && v.spot != NO_SQUARE && count_of(friends(after, v.spot)) > count_of(friends(at, v.spot))) does = "gives " + spot + " another protector";
        if (does.empty()) continue;
        l.use = used(l.see, (i ? "then " : "") + bold(at, m) + " " + does + ".", {m});
        break;
    }
    return l;
}

// A weak pawn, or one of a pair on one file: does one of the next two moves attack it?
std::optional<Recap::Part> pawn_hit(const Recap& r, const Recap::Part& seen, Bitboard pawns) {
    const Color us = r.start.side_to_move(), them = opposite(us);
    for (std::size_t i = 0; i < r.line.size() && i <= 2; i += 2) {
        const Board at = played(r.start, first_of(r.line, i)), after = played(r.start, first_of(r.line, i + 1));
        for (Bitboard p = pawns & at.pieces(them, PAWN) & after.pieces(them, PAWN); p;) {
            const Square s = pop_lsb(p);
            if (count_attackers(after, s, us) <= count_attackers(at, s, us) || (at.pieces(them, PAWN) & neighbour_files(s) & ahead_of(us, s))) continue;
            return used(seen, (i ? "then " : "") + bold(at, r.line[i]) + " attacks " + (count_of(pawns) > 1 ? "the one on " + square_to_string(s) : "it") + ", and no other pawn can protect it.", {r.line[i]});
        }
    }
    return {};
}

// One row for each reason why the score is what it is: what is there, and what
// plan comes from it. What the best line does for that is told with the move.
std::vector<Link> links_of(const Recap& r, const BalanceStory* balance, const GamePlan* plan, const BoardStudy* study, std::optional<double> queens) {
    const Color us = r.start.side_to_move();
    const std::string they = name_of(opposite(us));
    std::vector<Link> all;
    const std::optional<Link> king = king_link(r, queens);
    // (Before a mate only that king matters.)
    if (r.score.mateIn) { if (king && king->see.good == (r.score.mateIn > 0)) all.push_back(*king); return all; }
    if (const auto m = material_link(r, they)) all.push_back(*m);
    if (king) all.push_back(*king);
    const Trade trade = trade_in(r.start, r.line, 4);
    int idle = 0;
    if (balance)
        for (const BalanceStory::Reason& reason : balance->reasons) {
            // Counted after an exchange: then it may not be there yet.
            const Balance now = balance->counted.empty() ? Balance{} : balance_of(r.start);
            const bool there = !reason.what.detail.empty() && std::any_of(now.all.begin(), now.all.end(), [&](const Imbalance& o) { return o.kind == reason.what.kind && o.good == reason.what.good && o.name == reason.what.name && o.detail == reason.what.detail; });
            if (reason.what.kind == Imbalance::MATERIAL || (!balance->counted.empty() && !there && (reason.use.empty() || reason.use.find("starts the exchange") != std::string::npos))) continue;
            const Imbalance& i = reason.what;
            const bool own = i.good == us;
            if (i.kind == Imbalance::KING && queens && safer_king(r.start, queens) != std::optional(i.good)) continue;
            if (i.kind == Imbalance::KING && trade.when >= 0 && trade.queens && own) continue;  // no attack without the queens
            // (One king is told about, and with what the line does, if that's known.)
            if (i.kind == Imbalance::KING && king) {
                Link& row = *std::find_if(all.begin(), all.end(), [&](const Link& l) { return l.see.name == king->see.name; });
                if (!row.use && row.see.good == own && !reason.use.empty()) row.use = used(row.see, bold_moves(to_you(reason.use, us)) + ".", reason.moves);
                continue;
            }
            std::string todo = plan_from(r.start, i, own, they, r.line);
            if (todo.empty() || all.size() >= 3) continue;
            Recap::Part p{Recap::Part::LINK, Recap::BOARD, "", i.squares, {}};
            p.name = name_of(i, us);
            std::string detail = to_you(i.detail, us);
            if (!detail.empty()) {
                if (starts(detail, "You ") || starts(detail, "Your ")) detail[0] = 'y';
                if (own && i.kind != Imbalance::KING) replace_all(detail, "its center", "your center"), replace_all(detail, "its own", "your own");
                p.name += " (" + detail + ")";
            }
            p.good = own;
            name_as_had(p, i, us, r.start);
            // (That those squares can't be used is what space means.)
            if (i.kind == Imbalance::SPACE) if (const std::size_t take = p.name.find(" take"); take != std::string::npos) p.name = p.name.substr(0, take) + ")";
            if (const std::size_t guard = p.name.find(", and no " + std::string(us == WHITE ? "black" : "white") + " pawn can guard"); own && guard != std::string::npos) p.name = p.name.substr(0, guard) + ")";
            // Does the line do the opposite? Then that plan isn't the one here.
            const bool against = trade.when >= 0 && ((own && (i.kind == Imbalance::SPACE || (trade.queens && (i.kind == Imbalance::KING || i.kind == Imbalance::BETTER_QUEEN)))) || (own && (i.squares & (square_bb(trade.move.from()) | square_bb(trade.move.to())))));
            const bool outpost = !own && i.detail.find("outpost") != std::string::npos;
            if (reason.use.empty() && i.kind == Imbalance::PAWNS && own)
                if (const std::optional<Recap::Part> hit = pawn_hit(r, p, i.squares)) { all.push_back({p, hit, todo + ".", false, i.kind}); continue; }
            if (reason.use.empty() || (outpost && reason.use.find("more to do") != std::string::npos)) {
                if (against || ++idle > 1) continue;
                all.push_back({p, {}, todo + ".", false, i.kind});
                continue;
            }
            std::string use = to_you(reason.use, us);
            replace_all(use, "the own ", "your ");
            // The other way to deal with it: not theirs worse, but yours better.
            if (!own && use.find("more to do") != std::string::npos) todo = i.kind == Imbalance::BETTER_ROOKS ? "get your own rooks working, too" : "get your own pieces working, too";
            all.push_back({p, used(p, bold_moves(use) + ".", reason.moves), against ? "" : todo + ".", false, i.kind});
        }
    // Patterns of the whole board (patterns.h), if the move does something about
    // them. One is enough: two of them at once say the same thing twice.
    for (const Pattern& p : patterns_of(r.start)) {
        if (all.size() >= 4) break;
        const std::optional<PatternUse> use = r.line.empty() ? std::nullopt : use_of(r.start, r.line[0], p);
        if (!use) continue;
        // (Is the same bishop, or the same space, told about already?)
        if (std::any_of(all.begin(), all.end(), [&](const Link& l) { return l.see.squares && (l.see.squares & p.squares) == p.squares && p.squares; })) continue;
        Recap::Part seen{Recap::Part::NOTICE, Recap::BOARD, with_dot(to_you(p.detail, us)), p.squares, {}};
        seen.name = to_you(p.name, us);
        seen.good = p.both || p.good == us, seen.needsUse = true;
        const Move m = r.line[0];
        all.push_back({seen, used(seen, bold(r.start, m) + " " + to_you(use->text, us) + ".", {m})});
        break;
    }
    // Signs on the pieces, if the line does something about them. (A pawn break is
    // the move itself: that would say it twice.)
    if (plan && study && !plan->line.empty()) {
        GamePlan same = *plan;
        same.line = r.line;
        const PlanStory story = tell_plan(same, nullptr, study);
        Bitboard told = 0;
        for (const Link& l : all) told |= l.see.squares;
        for (const Recap::Part& p : r.parts) if (p.kind == Recap::Part::THREAT || p.kind == Recap::Part::NOTICE) told |= p.squares;
        for (std::size_t i = 0; i < story.labels.size() && all.size() < 4; ++i) {
            const BoardLabel& l = story.labels[i];
            const LabelLink& link = story.links[i];
            // That a pawn may get through one day is nothing to think about while
            // there is so much else on the board.
            if (l.kind == BoardLabel::FUTURE_PASSER && r.start.game_phase() >= 12) continue;
            if (link.moves.empty() || link.kind == LabelLink::NONE || link.kind == LabelLink::WAITS || link.when > 1 || l.kind == BoardLabel::PAWN_BREAK || (told & square_bb(l.square))) continue;
            std::string text = link.text;
            if (starts(text, "The plan is about this. ")) text = text.substr(24);
            if (l.kind == BoardLabel::MISPLACED && !gets_there(r.start, l, r.line)) continue;
            Recap::Part p{Recap::Part::NOTICE, Recap::BOARD, with_dot(to_you(l.here, us)), l.squares | square_bb(l.square), {}};
            // "Target knight on f6", "Weak pawn on d6", "Fork square d5", "Free d-file".
            const std::string piece = label_piece(r.start, l);
            const int free = l.kind == BoardLabel::FREE_FILE && !l.moves.empty() ? file_of(l.moves[0].to()) : -1;
            p.name = free >= 0 ? "Open " + file_text(free) : std::string(label_name(l.kind)) + (piece.size() == 2 && r.start.piece_on(l.square) != NO_PIECE ? " on " : " ") + piece;
            if (l.kind == BoardLabel::MISPLACED) p.name = "Better square for the " + piece_on_text(r.start, l.square);
            p.good = l.good == us;
            told |= square_bb(l.square);
            if (l.kind == BoardLabel::TENSION) told |= l.squares;  // the other pawn has the same to say
            // (Why it's true may name the move already: that comes later.)
            if (l.tried) {
                // Where it would do more was tried out. (Not if the best move goes
                // there: that is told with the move.)
                const bool given = !l.moves.empty() && l.moves[0].to() == r.line[0].to() && l.moves[0].from() == r.line[0].from();
                p.text = l.kind == BoardLabel::MISPLACED && !given ? with_dot(to_you(l.here, us)) : "";
            }
            if (free >= 0) {
                const Bitboard on = file_bb(free) & r.start.pieces(ROOK);
                p.text = "there are no pawns on it" + (on ? ", and " + whats_on(r.start, on) + (count_of(on) > 1 ? " stand" : " stands") + " there." : std::string(", and no rook yet."));
                if (std::any_of(all.begin(), all.end(), [&](const Link& o) { return o.see.name == p.name; })) continue;
            }
            // Only what can be counted: who attacks it, and who protects it.
            if ((l.kind == BoardLabel::HANGING || l.kind == BoardLabel::BADLY_GUARDED) && l.tried) {
                const Bitboard by = r.start.attackers_to(l.square) & r.start.pieces(opposite(color_of(r.start.piece_on(l.square))));
                if (by) p.text = (count_of(by) > 2 ? number_text(count_of(by)) + " pieces attack it" : whats_on(r.start, by) + (count_of(by) > 1 ? " attack it" : " attacks it")) + ", and " + who_protects(r.start, l.square) + ".";
            }
            // (What the piece would do on the better square is the move's business.)
            if (l.kind == BoardLabel::MISPLACED) if (const std::size_t dot = p.text.find(". "); dot != std::string::npos) p.text.resize(dot + 1);
            p.text = after_arrow(p.text);
            all.push_back({p, used(p, after_arrow(with_dot(bold_moves(to_you(text, us)))), link.moves)});
        }
    }
    return all;
}

// The plan reaches far, and may name a piece where it only stands later: nobody finds a
// "queen on d8" on the board then. (Not if a move that was named before put it there.)
std::string by_then(const std::string& text, const Board& start) {
    std::string out;
    std::size_t from = 0;
    while (true) {
        const std::size_t on = text.find(" on ", from);
        if (on == std::string::npos || on + 6 > text.size()) break;
        const std::size_t end = on + 6;
        std::size_t word = text.find_last_of(" (", on - 1);
        word = word == std::string::npos ? 0 : word + 1;
        const std::string piece = text.substr(word, on - word), square = text.substr(on + 4, 2);
        const bool is_square = square[0] >= 'a' && square[0] <= 'h' && square[1] >= '1' && square[1] <= '8' && (end == text.size() || !std::isalnum(static_cast<unsigned char>(text[end])));
        constexpr const char* NAMES[] = {"pawn", "knight", "bishop", "rook", "queen", "king"};
        const auto type = std::find(std::begin(NAMES), std::end(NAMES), piece);
        if (is_square && type != std::end(NAMES)) {
            const Piece there = start.piece_on(Square((square[1] - '1') * 8 + square[0] - 'a'));
            // ("Put the knight on c4" says where it should go.)
            const std::size_t clause = text.find_last_of(".:;", word), begins = clause == std::string::npos ? 0 : clause;
            const std::string before = text.substr(begins, word - begins);
            const bool goal = before.find("Put ") != std::string::npos || before.find("put") != std::string::npos || before.find("ring ") != std::string::npos;
            if (!goal && (there == NO_PIECE || word_of(type_of(there)) != piece) && text.substr(0, word).find(square) == std::string::npos) {
                out += text.substr(from, on - from) + " (on " + square + " by then)";
                from = end;
                continue;
            }
        }
        out += text.substr(from, end - from);
        from = end;
    }
    return out + text.substr(from);
}

// What else stands out, if there's little to see yet: read off the board, and
// only the kinds that often matter (board_labels.h).
std::vector<Recap::Part> signs_of(const Recap& r, Bitboard told, std::size_t most) {
    const Color us = r.start.side_to_move();
    std::vector<Recap::Part> all;
    for (const BoardLabel& l : board_labels(r.start)) {
        if (all.size() == most) break;
        const bool pawn = type_of(r.start.piece_on(l.square)) == PAWN;
        const bool matters = l.kind == BoardLabel::PINNED || l.kind == BoardLabel::TRAPPED || l.kind == BoardLabel::OVERWORKED || (l.kind == BoardLabel::TARGET && !pawn);
        if (!matters || type_of(r.start.piece_on(l.square)) == KING || l.weight < 24 || l.here.empty() || (told & square_bb(l.square))) continue;
        Recap::Part p{Recap::Part::NOTICE, Recap::BOARD, with_dot(to_you(l.here, us)), l.squares | square_bb(l.square), {}};
        p.name = std::string(label_name(l.kind)) + " " + label_piece(r.start, l);
        p.good = l.good == us;
        p.text = after_arrow(p.text);
        told |= square_bb(l.square);
        all.push_back(p);
    }
    return all;
}

// Is the best move only good because of something? One sentence, or nothing.
std::string proven(const BalanceStory& balance, Color us) {
    for (const BalanceStory::Reason& r : balance.reasons) {
        if (r.because.empty() || r.what.good != us) continue;
        // (All knights and bishops gone at once: nobody can picture that.)
        if (r.what.kind == Imbalance::BETTER_MINORS) continue;
        if (r.what.kind == Imbalance::KING || r.what.kind == Imbalance::BETTER_QUEEN) return " It only works with the queens on the board, though: without them, it wouldn't be good.";
        std::string name = name_of(r.what, us);
        if (starts(name, "Your ")) name[0] = 'y';
        return " And it only works because of " + name + ": " + r.because.substr(0, r.because.find(',')) + ", it wouldn't be good.";
    }
    return "";
}

// Is a pair of these traded in the next moves of the line? With which own move?
struct Off { bool any = false; int own = -1; };
Off traded_soon(const Recap& r, PieceType x, PieceType y, std::size_t most = 6) {
    Board at = r.start;
    for (std::size_t i = 0; i + 1 < r.line.size() && i < most; ++i) {
        const Move m = r.line[i];
        if (m.is_capture() && m.flag() != EP_CAPTURE && r.line[i + 1].is_capture() && r.line[i + 1].to() == m.to()) {
            const PieceType gives = type_of(at.piece_on(m.from())), takes = type_of(at.piece_on(m.to()));
            if ((i % 2 ? gives == y && takes == x : gives == x && takes == y)) return {true, i % 2 ? -1 : int(i)};
        }
        at.make_move(m);
    }
    return {};
}
Imbalance::Kind imbalance_of(SwapReason::Kind k) {
    switch (k) {
        case SwapReason::KING: case SwapReason::AIMED: return Imbalance::KING;
        case SwapReason::QUEEN: return Imbalance::BETTER_QUEEN;
        case SwapReason::ROOKS: return Imbalance::BETTER_ROOKS;
        case SwapReason::SPACE: return Imbalance::SPACE;
        case SwapReason::MATERIAL: return Imbalance::MATERIAL;
        case SwapReason::DEVELOPMENT: return Imbalance::DEVELOPMENT;
        case SwapReason::PAIR: return Imbalance::BISHOP_PAIR;
        case SwapReason::BAD: return Imbalance::BAD_BISHOP;
        default: return Imbalance::COUNT;
    }
}
// The imbalance of that kind that this side has.
const Imbalance* find_imbalance(const Board& b, Imbalance::Kind kind, Color side) {
    static thread_local Balance now;
    now = balance_of(b);
    for (const Imbalance& i : now.all) if (i.kind == kind && i.good == side) return &i;
    return nullptr;
}
struct TradeRow { Recap::Part part; const Swap* swap; std::vector<Imbalance::Kind> because; };
// Which trades to look for, and which not (swaps.h). Not what the line does the
// opposite of: then something else matters more.
std::vector<TradeRow> trade_rows(const Recap& r, const std::vector<Swap>& swaps) {
    std::vector<TradeRow> all;
    for (const Swap& s : swaps) {
        const Off off = traded_soon(r, s.own, s.theirs);
        if (s.gain < 0 && off.any) continue;
        const SwapWords w = swap_words(r.start, s);
        if (w.name.empty()) continue;
        TradeRow t{{Recap::Part::PLAN, Recap::STRENGTHS, w.text, w.squares, {}}, &s, {}};
        t.part.name = w.name, t.part.strength = true;
        if (off.own >= 0) t.part.text += " " + bold(played(r.start, first_of(r.line, std::size_t(off.own))), r.line[std::size_t(off.own)]) + " does that.";
        for (const SwapReason& why : w.because) t.because.push_back(imbalance_of(why.kind));
        // Two rows that both say "keep it on" are one.
        const auto same = std::find_if(all.begin(), all.end(), [&](const TradeRow& o) { return (o.swap->gain < 0) == (s.gain < 0); });
        if (same != all.end()) {
            std::string& name = same->part.name;
            if (name == "Keep the queens on" && w.name == "Keep the rooks on") name = "Keep the queens and rooks on";
            for (const Imbalance::Kind k : t.because) same->because.push_back(k);
            continue;
        }
        all.push_back(std::move(t));
    }
    return all;
}
// Advice that names nothing on the board is no help: "play where that piece can't help".
bool is_concrete(const std::string& s) {
    for (std::size_t i = 0; i + 1 < s.size(); ++i) if (s[i] >= 'a' && s[i] <= 'h' && s[i + 1] >= '1' && s[i + 1] <= '8') return true;
    for (const char* w : {"-file", "kingside", "queenside", " squares", "second heavy piece"}) if (s.find(w) != std::string::npos) return true;
    return false;
}
// General advice on trades is right on average, but no more than that (31 to 45%
// of them go the other way, swaps.h). So it's only told where the board says so,
// too. Everything else that can be done about it stays.
std::string tested_advice(std::string todo, Imbalance::Kind kind, bool own, const std::vector<Swap>& swaps) {
    if (kind == Imbalance::PAWNS || kind == Imbalance::MATERIAL) return todo;
    const auto about = [&](const Swap& s) {
        switch (kind) {
            case Imbalance::BETTER_QUEEN: return s.own == QUEEN;
            case Imbalance::BETTER_ROOKS: return s.own == ROOK;
            case Imbalance::SPACE: return true;
            default: return s.own == KNIGHT || s.own == BISHOP;
        }
    };
    // Whoever has it wants to keep them on.
    if (std::any_of(swaps.begin(), swaps.end(), [&](const Swap& s) { return about(s) && (s.gain < 0) == own; })) return todo;
    for (const char* also : {", or trade ", ", and trade ", ", and don't trade "}) if (const std::size_t at = todo.find(also); at != std::string::npos) todo = todo.substr(0, at) + ".";
    return todo.find("trade") != std::string::npos || starts(todo, "keep the ") ? "" : todo;
}

// Who has what: next to what was told already, whatever is there and worth
// something on average. What was tried and changes nothing is left out.
constexpr std::size_t HAVE = 3;       // on each side
std::vector<Link> also_there(const Recap& r, const BalanceStory* balance, const std::vector<Link>& links, const std::vector<TradeRow>& trades, std::optional<double> queens) {
    std::vector<Link> all;
    const Color us = r.start.side_to_move();
    if (r.score.mateIn || r.start.in_check()) return all;
    // In the middle of an exchange nobody has more yet. (If the best move just takes
    // something, what is there now still counts.)
    if (balance && !balance->counted.empty() && !r.line.empty() && r.line[0].is_capture() && r.start.moves_made() > 0 && r.start.last_move().is_capture() && r.start.last_move().to() == r.line[0].to()) return all;
    std::size_t n[2] = {};
    for (const Link& l : links) if (!l.known && !l.see.has.empty()) ++n[l.see.good];
    const auto why = [&](const Imbalance& i) { return std::any_of(trades.begin(), trades.end(), [&](const TradeRow& t) { return std::find(t.because.begin(), t.because.end(), i.kind) != t.because.end(); }); };
    Balance now = balance_of(r.start);
    judge_kings(now, r.start, queens);
    for (int round = 0; round < 3; ++round)  // first who has more pieces, then what is a reason below, and then the rest
        for (const Imbalance& i : now.all) {
            const bool own = i.good == us, first = i.kind == Imbalance::MATERIAL, second = !first && why(i);
            if (round != (first ? 0 : second ? 1 : 2) || (!first && n[own] >= HAVE) || (i.detail.empty() && i.kind != Imbalance::ACTIVE_KING)) continue;
            // (Both still in the middle: then neither is the safer one.)
            if (i.kind == Imbalance::KING && king_view(r.start, i.good).place == KingView::MIDDLE) continue;
            if (!first && i.worth < (second ? BalanceStudent::LEAST : told_from(i.kind))) continue;
            const auto same = [&](const auto& o) { return o.kind == i.kind && o.good == i.good; };
            if (!first && !second && balance && std::any_of(balance->idle.begin(), balance->idle.end(), same)) continue;
            if (std::any_of(links.begin(), links.end(), [&](const Link& l) { return !l.known && l.kind == i.kind; })) continue;
            Recap::Part p{Recap::Part::LINK, Recap::BOARD, "", i.squares, {}};
            p.name = name_of(i, us), p.good = own;
            name_as_had(p, i, us, r.start);
            // Different pieces for each other: nobody has "more", so it says what you
            // have, and for what.
            const std::string bare = i.name.substr(i.name.find("'s ") == std::string::npos ? 0 : i.name.find("'s ") + 3);
            if (const std::size_t at = bare.find(" for "); first && at != std::string::npos && bare.find('(') == std::string::npos && r.material.find(" the exchange (") == std::string::npos) {
                std::string x = bare.substr(0, at), y = bare.substr(at + 5);
                // (In the words of the first sentence, which leaves out what is the same.)
                const std::string up = "You're up ";
                if (const std::size_t f = r.material.find(" for "); own && starts(r.material, up.c_str()) && f != std::string::npos && r.material.find_first_of(",(") == std::string::npos) {
                    x = r.material.substr(up.size(), f - up.size()), y = r.material.substr(f + 5);
                    while (!y.empty() && y.back() == '.') y.pop_back();
                }
                p.good = true, p.has = capital(own ? x : y), p.detail = "for " + (own ? y : x);
                p.name = "Your " + (own ? x : y) + " for " + (own ? y : x);
                replace_all(p.name, "Your a ", "Your ");
            }
            ++n[p.good];
            const std::string todo = first ? "" : plan_from(r.start, i, own, name_of(opposite(us)), r.line);
            all.push_back({std::move(p), {}, todo.empty() ? "" : todo + ".", false, i.kind});
        }
    // In the words of the first sentence: a bishop for a knight isn't counted there.
    for (Link& l : all) if (Recap::Part& p = l.see; p.has == "More material")
        for (const char* start : {"You're up ", "You're down "}) if (starts(r.material, start) && r.material.find(" for ") != std::string::npos && r.material.find_first_of(",(") == std::string::npos) p.detail = r.material.substr(std::string(start).size());
    // The exchange is called by its name, and two bishops count for the side that
    // gave it, too.
    if (const std::size_t at = r.material.find(" the exchange ("); at != std::string::npos)
        for (Link& l : all) if (Recap::Part& p = l.see; p.has.find(" for ") != std::string::npos) p.has = "The exchange", p.detail = r.material.substr(at + 15, r.material.find(')') - at - 15);
    if (std::none_of(now.all.begin(), now.all.end(), [](const Imbalance& i) { return i.kind == Imbalance::BISHOP_PAIR; }))
        for (const Color c : {WHITE, BLACK}) {
            const Bitboard two = r.start.pieces(c, BISHOP);
            if (count_of(two) != 2 || count_of(r.start.pieces(opposite(c), BISHOP)) > 1 || (is_light(lsb(two)) == is_light(lsb(two & (two - 1))))) continue;
            Recap::Part p{Recap::Part::LINK, Recap::BOARD, "", two, {}};
            p.good = c == us, p.name = (p.good ? "Your" : name_of(c) + "'s") + std::string(" two bishops"), p.has = "Two bishops";
            p.detail = (p.good ? name_of(opposite(c)) + " has " : std::string("you have ")) + (r.start.pieces(opposite(c), BISHOP) ? "only one" : "none");
            ++n[p.good], all.push_back({std::move(p), {}});
        }
    // Less material, and still not worse? If nothing that stays makes up for it,
    // then it's the move, and what there is to take.
    if (!n[1] && r.materialValue <= -1 && state_of(r.score) >= -1) {
        // Checks without end? Then that's what holds it.
        int checks = 0;
        Board at = r.start;
        for (std::size_t i = 0; i < r.line.size() && i < 7; ++i) { at.make_move(r.line[i]); checks += i % 2 == 0 && at.in_check(); }
        Bitboard loose = 0;
        for (Bitboard p = r.start.pieces(opposite(us)) & ~r.start.pieces(KING); p;) if (const Square s = pop_lsb(p); (r.start.attackers_to(s) & r.start.pieces(us)) && !(r.start.attackers_to(s) & r.start.pieces(opposite(us)))) loose |= square_bb(s);
        if (checks >= 3) {
            const Square k = r.start.king_square(opposite(us));
            Recap::Part p{Recap::Part::LINK, Recap::BOARD, "", square_bb(k), {}};
            p.name = p.has = "A king to chase", p.detail = "no way to hide from your checks", p.key = true;
            all.push_back({std::move(p), {}});
        } else if (loose) {
            Recap::Part p{Recap::Part::LINK, Recap::BOARD, "", loose, {}};
            p.name = p.has = "The move, and something to take";
            p.detail = capital(whats_on(r.start, loose)) + (count_of(loose) > 1 ? " are loose" : " is loose");
            if (starts(p.detail, "The ")) p.detail[0] = 't';
            all.push_back({std::move(p), {}});
        }
    }
    return all;
}

}  // namespace

void tell_finding(Recap& told, const Found& f);

// What else there is on the board, in a few words each (sights.h). First what the
// best line does something about: of those, Stockfish's own line does something
// about 65%, of the others about 13% (8,230 facts of fresh games, sights_check).
constexpr std::size_t SIGHTS = 6;
void tell_sights(Recap& told) {
    using P = Recap::Part;
    const Color us = told.start.side_to_move();
    std::vector<Sight> all = sights_of(told.start, us);
    // (Few pawns in front of a king, but its side would rather keep the queens on? Then it's in no danger.)
    if (told.queens) std::erase_if(all, [&](const Sight& s) { return s.kind == Sight::KING_OPEN && (s.good == WHITE ? *told.queens : -*told.queens) < 0; });
    link_sights(told.start, told.line, all, 3);
    std::string known;
    Bitboard shown = 0;
    std::size_t place = 0;
    for (std::size_t i = 0; i < told.parts.size(); ++i) {
        const P& p = told.parts[i];
        if (p.kind != P::STAND && p.kind != P::NOTICE && p.kind != P::LINK) continue;
        known += p.name + " " + p.text + " ", place = i + 1;
        if (p.kind != P::STAND) shown |= p.squares;
    }
    const auto has = [&](const std::string& text) { return known.find(text) != std::string::npos; };
    const auto told_already = [&](const Sight& s) {
        switch (s.kind) {
            case Sight::OPEN_FILE: return has(s.name.substr(s.name.size() - 6));  // "b-file"
            case Sight::HALF_FILE: return has(s.name.substr(s.name.size() - 6)) || (s.about & shown);
            case Sight::AT_HOME: return has("n't developed ") || has("not developed ") || has("lead in development");
            case Sight::KING_OPEN: case Sight::KING_ALONE: case Sight::KING_MIDDLE: return has(s.good == us ? "'s king" : "our king") || has("own king") || has(" king on ");
            case Sight::LOCKED: return has("center is locked");
            case Sight::MAJORITY: case Sight::WING: return false;
            default: return (s.about & shown) != 0;
        }
    };
    std::erase_if(all, told_already);
    std::stable_sort(all.begin(), all.end(), [](const Sight& x, const Sight& y) { return x.weight * (x.when >= 0 ? 3 : 1) > y.weight * (y.when >= 0 ? 3 : 1); });
    std::vector<P> rows;
    std::map<int, int> kinds;
    int keys = 0;
    Bitboard about = 0;
    for (const Sight& s : all) {
        if (rows.size() == SIGHTS) break;
        const bool single = (s.about & (s.about - 1)) == 0 || s.kind == Sight::PAWN_BREAK;
        // Each piece once, and not three open files.
        if ((single && (s.about & about)) || kinds[int(s.kind)] >= (s.when >= 0 ? 2 : 1)) continue;
        if (single) about |= s.about;
        ++kinds[int(s.kind)];
        P p{P::SIGHT, Recap::BOARD, s.detail + ".", s.squares, {}};
        p.name = s.name, p.good = s.good == us;
        // (If everything is important, nothing is: three at most. And that one of
        // your own pieces, which nobody attacks, moves on is no news.)
        p.key = s.when >= 0 && keys < 3 && !(s.kind == Sight::LOOSE && s.good != us);
        keys += p.key;
        if (p.key && told.start.piece_on(s.used.from()) != NO_PIECE && color_of(told.start.piece_on(s.used.from())) == us) p.moves = {s.used};
        rows.push_back(std::move(p));
    }
    std::stable_sort(rows.begin(), rows.end(), [](const P& x, const P& y) { return x.key > y.key; });
    told.parts.insert(told.parts.begin() + std::ptrdiff_t(place), rows.begin(), rows.end());
}

// The pawn structure: what stands there, and which of the moves that are typical
// with such pawns (counted in Stockfish's lines, structures.h) are played here. A
// strong player starts from this and then looks for the exact move.
constexpr double TYPICAL = 1.6;  // told if it's so many times as common as elsewhere
void tell_structure(Recap& told) {
    using P = Recap::Part;
    const Board& b = told.start;
    const Color us = b.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const std::vector<Structure> all = structure_of(b);
    if (all.empty() || b.game_phase() < 10) return;
    const Structure& s = all[0];
    const auto known = [&](const Board& at, Color c) {
        std::vector<UsualMove> moves = usual_moves(at, s, c);
        std::erase_if(moves, [](const UsualMove& u) { return u.why.empty() || u.times() < TYPICAL; });
        return moves;
    };
    // Which of it does the best line do, as long as the pawns stand like that?
    struct Done { UsualMove what; Move move; std::string text; int ply; };
    std::vector<Done> done;
    Board at = b;
    for (std::size_t i = 0; i < told.line.size() && i < 11; ++i) {
        if (i % 2 == 0) {
            const std::vector<Structure> now = structure_of(at);
            if (now.empty() || now[0].kind != s.kind || now[0].owner != s.owner) break;
            const std::vector<UsualMove> usual = known(at, us);
            const UsualMove* u = told.line[i].is_capture() ? nullptr : usual_move(usual, at, told.line[i]);
            if (u && std::none_of(done.begin(), done.end(), [&](const Done& d) { return d.what.to == u->to; })) done.push_back({*u, told.line[i], bold(at, told.line[i]), int(i)});
        }
        at.make_move(told.line[i]);
    }

    // On the board: only what stands there. It's the frame for all the rest, and
    // says some of the short facts already.
    P row{P::SIGHT, Recap::BOARD, structure_detail(s, b, us) + ".", s.squares, {}};
    row.name = structure_title(s, b, us), row.key = !done.empty();
    const bool chains = s.kind == Structure::FRENCH || s.kind == Structure::INDIAN;
    const bool alone = s.kind == Structure::ISOLANI || s.kind == Structure::HANGING;
    bool told_already = false;
    for (std::size_t i = told.parts.size(); i-- > 0;) {
        P& p = told.parts[i];
        // The chains say that the center is locked, and where to play as well. (But
        // what a later row draws on has to stay.)
        if (chains && p.kind == P::NOTICE && p.name == "The center is locked") {
            // (If the best move is typical, "What points to it" says what it does there.)
            const P center = p;
            const auto uses = [&](const P& u) { return is_about(u, center); };
            if (std::any_of(told.parts.begin(), told.parts.end(), uses) && (done.empty() || done[0].ply > 0)) p.text += " " + sentences(capital(structure_detail(s, b, us)) + "."), told_already = true;
            else {
                row.key |= center.key, told.parts.erase(told.parts.begin() + std::ptrdiff_t(i));
                std::erase_if(told.parts, uses), i = std::min(i, told.parts.size());
            }
            continue;
        }
        if (p.kind != P::SIGHT) continue;
        if (!p.key && starts(p.name, "Half-open ") && row.text.find(p.name.substr(10)) != std::string::npos) { told.parts.erase(told.parts.begin() + std::ptrdiff_t(i)); continue; }
        const std::string open = s.kind == Structure::OPEN_E ? "Open e-file" : s.kind == Structure::OPEN_D ? "Open d-file" : s.kind == Structure::OPEN_C ? "Open c-file" : "";
        if (!open.empty() && p.name == open) row.text = "the " + open.substr(5) + " is open: " + p.text;
        else if (!(chains && p.name == "Locked center") && !(alone && starts(p.name, "Weak pawn") && (p.squares & s.squares)) && !(s.kind == Structure::HOLE && p.name == "Weak square " + row.name.substr(10))) continue;
        row.key |= p.key;
        told.parts.erase(told.parts.begin() + std::ptrdiff_t(i));
    }
    std::size_t place = 0;
    for (std::size_t i = 0; i < told.parts.size(); ++i) if (told.parts[i].kind == P::STAND || (told.parts[i].kind == P::LINK && !told.parts[i].has.empty())) place = i + 1;
    if (!told_already) told.parts.insert(told.parts.begin() + std::ptrdiff_t(place), row);

    // Is what they want the usual thing with these pawns? Then it will come back.
    for (P& p : told.parts) {
        if (p.kind != P::WISH || p.moves.size() != 1) continue;
        const std::vector<UsualMove> usual = known(b, them);
        const Board free = pass_from(b);
        if (const UsualMove* u = usual_move(usual, free, p.moves[0])) {
            // Right behind the sentence about that move ("8. Bd3" has a dot, too, but
            // moves stand between stars).
            const std::string move = bold(free, p.moves[0]);
            std::size_t end = p.text.find(move);
            bool inside = false;
            for (end = end == std::string::npos ? p.text.size() : end + move.size(); end < p.text.size(); ++end) {
                if (p.text.compare(end, 2, "**") == 0) inside = !inside, ++end;
                else if (!inside && p.text[end] == '.' && (end + 1 == p.text.size() || p.text[end + 1] == ' ')) { ++end; break; }
            }
            p.text.insert(end, " That's typical with these pawns: " + u->why + "."), p.squares |= u->squares;
        }
        break;
    }

    // And what comes after the best move.
    const bool plan = std::any_of(told.parts.begin(), told.parts.end(), [](const P& q) { return q.kind == P::PLAN && !q.strength; });
    std::string text;
    std::vector<Move> moves;
    Bitboard squares = 0;
    for (const Done& d : done) {
        if (d.ply == 0 || moves.size() == (plan ? 1 : 2)) continue;
        // (The plan is about that move already.)
        if (std::any_of(told.parts.begin(), told.parts.end(), [&](const P& p) { return p.kind == P::PLAN && p.text.find(d.text) != std::string::npos; })) continue;
        text += (moves.empty() ? capital(usual_text(d.what)) + " is typical with these pawns: " : " So is " + usual_text(d.what) + ": ") + d.what.why + ". " + d.text + " does that.";
        moves.push_back(d.move), squares |= d.what.squares;
    }
    if (moves.empty()) return;
    P p{P::PLAN, "The longer plan", sentences(text), squares, moves};
    if (plan) p.name = "Typical here";
    std::size_t after = told.parts.size();
    for (std::size_t i = 0; i < told.parts.size(); ++i) if (told.parts[i].kind == P::PLAN || (!plan && (told.parts[i].kind == P::MOVE || told.parts[i].kind == P::USE))) after = i + 1;
    told.parts.insert(told.parts.begin() + std::ptrdiff_t(after), std::move(p));
}

// "Pawns that move up take squares away", "from e4 your pawn attacks a piece":
// true for any pawn. Which squares, and which piece?
void make_concrete(PlanWhy& why, const Board& start, const std::vector<Move>& line) {
    const Color us = start.side_to_move();
    for (std::size_t i = 0; i < line.size() && i <= 10; i += 2) {
        if (std::find(why.steps.begin(), why.steps.end(), line[i]) == why.steps.end()) continue;
        const Board there = played(start, first_of(line, i + 1));
        const Square to = line[i].to();
        if (type_of(there.piece_on(to)) != PAWN) continue;
        const Bitboard covers = pawn_attacks(us, to), hit = covers & there.pieces(opposite(us)) & ~there.pieces(PAWN);
        if (starts(why.gain, "Pawns that move up take squares away")) why.gain = "On " + square_to_string(to) + " the pawn takes " + squares_text(covers) + " away from " + name_of(opposite(us)) + "'s pieces.", why.gainSquares = covers;
        if (const std::size_t at = why.why.find("pawn attacks a piece"); at != std::string::npos) {
            if (hit) why.why.replace(at, 20, "pawn attacks the " + piece_on_text(there, lsb(hit)));
            else why.why.clear();  // it has gone by then
        }
        break;
    }
}

// No plan is sure enough to be told: then that is said, with the reason. What the engine's
// own games from this position went for says it best, and it can be counted. (Mostly there
// really is none. In those positions Stockfish's own four games share a target that our
// line goes for in 9%, and in 38% of the others: theme.h.)
// `begun`: the line from the very first move on. The target may have been served by then.
static Recap::Part no_plan(const Board& from, const std::vector<std::vector<Move>>& games, const std::vector<Move>& line, const Board& start, const std::vector<Move>& begun) {
    Recap::Part p{Recap::Part::PLAN, "The longer plan", "", 0, {}};
    p.none = true;
    const std::size_t all = games.size();
    // Which games go for which target? First the one that comes most often, then the one
    // that comes most often in the games that are left.
    std::vector<Counted> aims = count_themes(from, from.side_to_move(), games);
    // (A pawn break that is the best move itself: many of the games have to start with it.)
    std::erase_if(aims, [&](const Counted& a) { return a.theme.kind == Theme::BREAK && !line.empty() && type_of(from.piece_on(line[0].from())) == PAWN && (a.theme.target & square_bb(line[0].to())); });
    const auto most = [&](const Counted* without) {
        const Counted* best = nullptr;
        std::size_t top = 0;
        for (const Counted& a : aims) {
            std::size_t n = 0;
            for (std::size_t i = 0; i < all; ++i) n += a.in[i] && !(without && without->in[i]);
            if (n > top) top = n, best = &a;
        }
        return std::pair{best, top};
    };
    const auto would = [](const Counted& a) { std::string s = a.theme.title; s[0] = char(std::tolower(s[0])); return s; };
    const auto [first, n] = most(nullptr);
    const std::string of = n == all ? "all of the engine's " + std::to_string(all) + " test games" : std::to_string(n) + " of the engine's " + std::to_string(all) + " test games";
    if (first && n >= 2 && 5 * n >= all) p.squares = first->theme.target;
    if (!first || n < 2 || 5 * n < all)
        p.text = "There's no single plan here: the engine's " + std::to_string(all) + " test games have " + (n < 2 ? "nothing" : "hardly anything") + " in common.";
    else if (2 * n > all && (goes_for(first->theme, from, line) || (begun.size() != line.size() && goes_for(first->theme, start, begun))))
{
        // (With the move that the line has for it, and what on the board speaks for it.)
        const bool here = goes_for(first->theme, from, line);
        const Board& at = here ? from : start;
        const std::vector<Move>& moves = here ? line : begun;
        const Theme t = as_in(first->theme, at, moves);
        std::size_t when = moves.size();
        for (std::size_t i = 0; i < moves.size() && when == moves.size(); i += 2)
            if (std::any_of(t.roles.begin(), t.roles.end(), [&](const Theme::Role& r) { return std::find(r.moves.begin(), r.moves.end(), moves[i]) != r.moves.end(); })) when = i;
        std::string why = t.because;
        if (t.kind == Theme::BREAK || t.kind == Theme::SPACE || t.kind == Theme::KING_WALK) why.clear();  // (that says what a plan would be for)
        const std::string move = when < moves.size() ? bold(played(at, first_of(moves, when)), moves[when]) : "";
        const bool begun_already = !here && when + line.size() < begun.size();  // (before "once that's settled")
        p.text = "There's no clear plan here, but one idea comes up in " + of + ": " + would(*first) + (move.empty() || begun_already ? "" : ", with " + move) + "." + (why.empty() ? "" : " " + why) + (begun_already ? " That's what " + move + " is for." : "");
    }
    else if (2 * n > all) {
        // (To a file or a square it may still get, only so late that it isn't what the line is about.)
        bool late = false;
        if (first->theme.kind == Theme::FILE || first->theme.kind == Theme::SQUARE)
            for (std::size_t i = 0; i < line.size(); i += 2) late |= (square_bb(line[i].to()) & first->theme.target) != 0;
        p.text = "There's no clear plan here: in " + of + " you'd " + would(*first) + ", but the best line " + (late ? "gets there only later." : "does something else.");
    } else {
        const auto [second, m] = most(first);
        p.text = "There's no single plan here: in the engine's " + std::to_string(all) + " test games you'd " + would(*first) + " in " + std::to_string(n);
        if (second && m >= 2) p.text += " and " + would(*second) + " in " + std::to_string(m) + " others.", p.squares |= second->theme.target;
        else p.text += ", and the others have nothing in common.";
    }
    return p;
}
// "Get your pieces out, and castle": and then? Two aims to choose from, each with what on
// the board speaks for it. Nothing if they can't be told (two_themes).
static std::optional<Recap::Part> after_that(const Board& from, const std::vector<std::vector<Move>>& games, const std::vector<Move>& line) {
    const Color us = from.side_to_move();
    const auto two = two_themes(from, us, games);
    if (!two) return std::nullopt;
    const auto aim = [&](const Theme& t) {
        std::string what = t.title, why = t.because;
        if (starts(what, "Play the pawn break ")) what = "Push a pawn to " + what.substr(20);
        // The best line does it, too? Then with the move.
        for (std::size_t i = 0; i < line.size(); i += 2) {
            const Board at = played(from, first_of(line, i));
            const PieceType piece = type_of(at.piece_on(line[i].from()));
            const bool fits = t.kind == Theme::BREAK ? piece == PAWN : t.kind == Theme::FILE ? piece == ROOK : t.kind == Theme::SQUARE && piece != PAWN && piece != KING;
            if (!fits || !(t.target & square_bb(line[i].to())) || (t.target & square_bb(line[i].from()))) continue;
            what += " (" + bold(at, line[i]) + ")";
            break;
        }
        // (A chain of pawns needs both sentences, for the rest the first one says it.)
        if (why.find(" holds up ") == std::string::npos) why = why.substr(0, why.find(". "));
        else why = why.substr(0, why.find(". ")) + ", so attack it";
        if (!why.empty() && why.back() == '.') why.pop_back();
        // (What to_you can't know: who is "you" at the end of a sentence.)
        if (const std::string me = " from " + name_of(us); why.size() > me.size() && why.compare(why.size() - me.size(), me.size(), me) == 0) why.replace(why.size() - me.size(), me.size(), " from you");
        if (const std::size_t at = why.find(name_of(us) + "'s own"); at != std::string::npos) why.replace(at, name_of(us).size() + 6, "your own");
        if (const std::string is = name_of(us) + std::string(" is "); starts(why, is.c_str())) why = "you're" + why.substr(name_of(us).size() + 3);
        if (starts(what, "Build on pawn")) what.insert(9, "your ");
        if (!starts(why, "White") && !starts(why, "Black")) why[0] = char(std::tolower(why[0]));
        return what + (why.empty() ? "" : ": " + why) + ".";
    };
    std::string second = aim(two->second);
    second[0] = char(std::tolower(second[0]));
    Recap::Part p{Recap::Part::PLAN, "The longer plan", "There are two aims to choose from. " + aim(two->first) + " Or " + second + " One of them comes up in " + (two->together == two->games ? "all " + std::to_string(two->games) + " of the engine's test games." : std::to_string(two->together) + " of the engine's " + std::to_string(two->games) + " test games."), two->first.target | two->second.target, {}};
    p.name = "After that";
    p.text = sentences(to_you(p.text, us));
    return p;
}

// It never calms down: then it's too early for one.
static Recap::Part no_plan_yet(const Board& start, const std::vector<Move>& line) {
    Recap::Part p{Recap::Part::PLAN, "The longer plan", "", 0, {}};
    p.none = true;
    const std::size_t far = std::min<std::size_t>(line.size(), Dreamer::FORCED);
    Board at = start;
    std::size_t sharp = 0;
    for (std::size_t i = 0; i < far; ++i) {
        const bool takes = line[i].is_capture();
        at.make_move(line[i]);
        sharp += takes || at.in_check();
    }
    p.text = 2 * sharp >= far && sharp > 2 ? "It's too early for a longer plan: of the next " + std::to_string(far) + " moves in the best line, " + std::to_string(sharp) + " take something or give check."
                                           : "It's too early for a longer plan: there's no quiet moment in the best line yet.";
    return p;
}

// In what part of these games does the side carry out the idea?
static double idea_share(const Board& start, const std::vector<std::vector<Move>>& games, const Idea& idea) {
    const auto n = std::count_if(games.begin(), games.end(), [&](const std::vector<Move>& g) {
        const std::vector<Idea> all = find_ideas(start, g);
        return std::any_of(all.begin(), all.end(), [&](const Idea& i) { return same_idea(i, idea); });
    });
    return games.empty() ? 0 : double(n) / double(games.size());
}
constexpr double IDEA_SHARE = 0.65;  // four of six

Recap tell_recap(const Recap& recap, const BalanceStory* balance, const GamePlan* quietly, const BoardStudy* study, const Vision* vision) {
    Recap told = recap;
    if (told.over || told.parts.empty()) return told;
    const Color us = told.start.side_to_move();
    const std::string they = name_of(opposite(us));
    const auto move = [&] { return std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; }); };
    const bool threat = std::any_of(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT; });
    if (vision) {
        told.lines = vision->answers;
        told.lines.insert(told.lines.end(), vision->answersThen.begin(), vision->answersThen.end());
    }
    // What it is worth to White that the queens are on: that was tried for the trades.
    const std::optional<double> queens = told.queens = vision ? vision->queens : std::nullopt;
    const std::vector<Link> links = links_of(told, balance, quietly, study, queens);
    // Something has to be done first: then the longer plan is the one for after it.
    // (It waits until everything is settled. But if both sets of games that start right here
    // are after the same thing, there's no need to wait.)
    const bool at_once = vision && vision->first > 0 && !told.quiet && !told.score.mateIn && quietly && !quietly->line.empty() && vision->whole && vision->whole->first == 0 && vision->whole->start.fen() == quietly->start.fen() &&
                         shared_theme(quietly->start, quietly->side, quietly->played, vision->whole->games, told.line);
    const int first_moves = vision && !told.quiet && !told.score.mateIn && !at_once ? vision->first : 0;
    const GamePlan* plan = told.quiet ? quietly : first_moves < 0 || !vision || told.score.mateIn ? nullptr : first_moves == 0 ? quietly : vision->later ? &*vision->later : nullptr;
    const std::vector<Move> rest = from(told.line, std::max(0, first_moves));
    // "Once that's settled, after **15... Rxd8**, put pressure on ..."
    const std::string settled = first_moves > 0 ? "Once that's settled, after " + bold(played(told.start, first_of(told.line, first_moves - 1)), told.line[first_moves - 1]) + ", " : "";
    const auto afterwards = [&](std::string goal) { if (!settled.empty() && !goal.empty()) goal[0] = char(std::tolower(goal[0])), goal = settled + goal; return goal; };
    const bool won = move() != told.parts.end() && move()->text.find("** wins ") != std::string::npos;
    if (balance && !told.score.mateIn && !won && !threat && balance->counted.empty() && move() != told.parts.end()) move()->text += proven(*balance, us);
    std::vector<Recap::Part> theme;  // the longer plan
    std::string maybe, maybe_gain;  // what looked like a plan and isn't one (told if there's nothing else)
    Bitboard maybe_squares = 0;
    std::vector<Imbalance::Kind> used_up;  // strengths that the plan uses: they need no row of their own
    std::vector<std::string> builds_on;  // ... and what it uses, as that is called on the board
    // What both sets of games are after is surer than what one of them is (theme.h). And the
    // pieces have the roles that they have in the line that is told.
    std::optional<GamePlan> shared;
    const WholePlan* longer = plan && vision && vision->whole && vision->whole->start.fen() == plan->start.fen() ? &*vision->whole : nullptr;
    // (A single idea that the line carries out and that most of the long games have stays: it
    // was right in 16 of 16, and the target that would replace it in 12.)
    const auto proven_idea = [&] {
        if (!longer || plan->purpose < 0 || tell_plan(*plan, nullptr).about != PlanStory::IDEA) return false;
        const Idea& idea = plan->ideas[plan->purpose];
        const std::vector<Idea> done = find_ideas(plan->start, rest);
        return std::any_of(done.begin(), done.end(), [&](const Idea& i) { return same_idea(i, idea); }) && idea_share(plan->start, longer->games, idea) >= IDEA_SHARE;
    };
    if (plan && !plan->line.empty() && !plan->played.empty() && !proven_idea()) {
        const Color side = plan->side;
        std::optional<Theme> t = longer ? shared_theme(plan->start, side, plan->played, longer->games, rest) : std::nullopt;
        // (Another way to the same target counts only for both sets. Or if there's no second
        // set from this position.)
        if (!t && !longer && !plan->themes.empty() && is_clear(plan->themes[0]) && goes_for(plan->themes[0], plan->start, rest)) t = as_in(plan->themes[0], plan->start, rest);
        if (t) shared = *plan, std::erase_if(shared->themes, [&](const Theme& o) { return o.title == t->title; }), shared->themes.insert(shared->themes.begin(), *t), plan = &*shared;
        // (One move may stand out, and there's a plan all the same.)
        if (t) shared->puzzle = false, shared->prize = LineStory(), shared->prizeLine.clear();
    }
    // Nothing to win and nothing to stop: then it's about where the pieces go.
    if (plan && !plan->line.empty()) {
        const PlanStory story = tell_plan(*plan, nullptr);
        // The plan comes from other looks than the line that is told, so a piece
        // that goes somewhere else in the line isn't told about.
        const auto agrees = [&](const PlanStory::Part& p) {
            if (p.moves.empty()) return true;
            for (std::size_t i = 0; i < rest.size(); i += 2)
                if (rest[i].from() == p.moves[0].from())
                    return std::any_of(p.moves.begin(), p.moves.end(), [&](Move m) { return m.to() == rest[i].to(); });
            return true;
        };
        // The plan has to show in the line that is told as well: a target that
        // the line did nothing about was mostly wrong.
        const auto in_line = [&](const std::vector<Move>& moves) {
            for (std::size_t i = 0; i < rest.size(); i += 2)
                if (std::any_of(moves.begin(), moves.end(), [&](Move m) { return m.from() == rest[i].from() && m.to() == rest[i].to(); })) return true;
            return false;
        };
        const std::vector<Idea> ideas = find_ideas(plan->start, rest);
        const auto carried_out = [&](const Idea& idea) { return std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) { return same_idea(i, idea); }); };
        // (With other targets and ideas that show in the line, if the first choice
        // doesn't fit, more positions have a plan. But Stockfish went for those in
        // only 54 of 92, against 153 of 175 for the first choice; and no number
        // told the good ones apart.)
        const bool target = story.about == PlanStory::TARGET && (shared || std::any_of(plan->themes[0].roles.begin(), plan->themes[0].roles.end(), [&](const Theme::Role& r) { return in_line(r.moves); }));
        // (And most of the long games have to do it as well, if they start here. Then
        // Stockfish does it, too: in 63 of 72 positions, otherwise in 3 of 8.)
        const bool idea = story.about == PlanStory::IDEA && carried_out(plan->ideas[plan->purpose]) && (!longer || idea_share(plan->start, longer->games, plan->ideas[plan->purpose]) >= IDEA_SHARE);
        if (target || idea) {
            int kept = 0, left = 0;
            for (const PlanStory::Section& section : story.sections) {
                if (section.heading != "Who does what" && section.heading != "How") continue;
                for (const PlanStory::Part& p : section.parts) ++(agrees(p) ? kept : left);
            }
            PlanWhy why = kept || !left ? why_plan(*plan, story, rest) : PlanWhy{};
            // "Keep it there", and then it's taken at once?
            const IdeaKind kind = idea ? plan->ideas[plan->purpose].kind : IdeaKind::COUNT;
            const bool stays = target ? plan->themes[0].kind == Theme::SQUARE || plan->themes[0].kind == Theme::PIECE
                                      : kind == IdeaKind::OUTPOST || kind == IdeaKind::WEAK_SQUARE || kind == IdeaKind::KNIGHT_CENTER || kind == IdeaKind::IMPROVE_PIECE;
            if (stays && !why.steps.empty())
                for (std::size_t i = 0; i + 1 < rest.size(); i += 2)
                    if (rest[i] == why.steps.back() && rest[i + 1].to() == rest[i].to()) { why = {}; break; }
            // What looks like a plan, and is only how the moves happen to go (Stockfish's games,
            // 391 such targets): a piece that just gets away from an attack shows nothing. And
            // a file that the best move has nothing to do with isn't what it's about: in 74% of
            // those something else would have been as good when the rook went there (in 50% if
            // it's the best move that does it), and it came in 68% of the games (92%). Nor is it a
            // plan to swap an open file for a half-open one: the rook had a better one already.
            // (Only two of those were measured: neither was needed, and one came.)
            if (!why.goal.empty() && !why.steps.empty()) {
                const bool file = target ? plan->themes[0].kind == Theme::FILE : kind == IdeaKind::OPEN_FILE;
                bool shows = false, first = false, found = false, had = false;
                const auto swaps = [&](std::size_t i) {
                    const Board at = played(plan->start, first_of(rest, i));
                    const Bitboard pawns = at.pieces(PAWN);
                    return type_of(at.piece_on(rest[i].from())) == ROOK && file_of(rest[i].from()) != file_of(rest[i].to()) && !(pawns & file_bb(file_of(rest[i].from()))) && (pawns & file_bb(file_of(rest[i].to())));
                };
                for (std::size_t i = 0; i < rest.size(); i += 2)
                    if (std::find(why.steps.begin(), why.steps.end(), rest[i]) != why.steps.end()) found = true, first |= i == 0, shows |= !only_saves(plan->start, rest, i), had |= swaps(i);
                if (found && (!shows || (file && (!first || had)))) {
                    for (std::size_t i = 0; i < rest.size() && maybe.empty(); i += 2) {
                        if (std::find(why.steps.begin(), why.steps.end(), rest[i]) == why.steps.end()) continue;
                        const Board at = played(plan->start, first_of(rest, i));
                        const std::string move = bold(at, rest[i]), piece = word_of(type_of(at.piece_on(rest[i].from())));
                        // (The goal ends with "... is the move for it", which is what it isn't.)
                        std::string idea = why.goal.substr(0, why.goal.find(". "));
                        if (!idea.empty() && idea.back() == '.') idea.pop_back();
                        idea[0] = char(std::tolower(idea[0]));
                        maybe = !shows ? "No plan stands out here. " + move + " may look like one, but it only " + (at.in_check() ? "gets you out of check." : "gets the " + piece + " out of an attack.")
                                       : "No plan stands out here. One idea that works, but isn't the only one: " + idea + ", with " + move + ".";
                        maybe_squares = square_bb(rest[i].to());
                        if (shows) maybe_gain = why.gain, maybe_squares |= why.gainSquares;
                    }
                    why = {};
                }
            }
            if (!why.goal.empty() && idea) told.planIdeas = {plan->ideas[plan->purpose]};
            if (!why.goal.empty() && target) told.planTheme = {plan->themes[0]};
            if (!why.goal.empty()) {
                // The best move belongs to it.
                if (first_moves == 0 && !why.steps.empty() && why.steps[0] == told.line[0]) {
                    std::string& now = move()->text;
                    if (const std::size_t at = now.find(" There's nothing to win right now, so"); at != std::string::npos) now.erase(at);
                }
                const auto tell = [&](const std::string& name, const std::string& text, Bitboard squares, const std::vector<Move>& moves) {
                    if (text.empty()) return;
                    Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(to_you(text, us)), squares, moves};
                    p.name = name;
                    theme.push_back(std::move(p));
                };
                make_concrete(why, told.start, told.line);
                tell("", afterwards(why.goal) + (why.how.empty() ? "" : " " + why.how), why.whySquares, first_moves ? std::vector<Move>() : why.steps);
                if (first_moves > 0 && starts(why.why, "You're ahead in material")) why.why.replace(0, 24, "By then you're ahead in material");
                tell("Why here", why.why, why.whySquares, {});
                tell("Why not at once", why.wait, why.waitSquares, {});
                tell("How it builds up", why.build, why.buildSquares, first_moves ? std::vector<Move>() : why.buildMoves);
                tell("What it changes", why.gain, why.gainSquares, {});
                if (first_moves == 0) told.planWins = why.wins;
            }
        }
        // (What the engine's own games from here had most in common, if there's no
        // single plan, isn't told: it was right half the time.)
    }
    // What the engine's own games from here bring every time, and how the moves of
    // the line work together for it (teamwork.h). It's about the board as it is
    // now, so it matters more than anything that is far away, and comes first.
    bool team = false;
    bool only_asleep = false;  // all there is to say is who isn't playing yet
    if (quietly && vision && !told.score.mateIn) {
        const auto row = [&](const std::string& name, const std::string& text, Bitboard squares, std::vector<Move> moves) {
            Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(text), squares, std::move(moves)};
            p.name = name;
            return p;
        };
        std::vector<Recap::Part> rows;
        const std::vector<Aim> aims = find_aims(told.start, quietly->played);
        auto plan = team_plan(told.start, told.line, holding(told.start, aims, vision->answers));
        // Only against the best answer? Then that has to be said.
        if (!plan && told.line.size() >= 3) {
            plan = team_plan(told.start, told.line, holding(told.start, aims, vision->answersThen));
            if (plan) plan->why += (plan->why.empty() ? "" : " ") + std::string("That's the plan if ") + they + " answers " + bold(played(told.start, {told.line[0]}), told.line[1]) + ".";
        }
        if (plan) {
            team = true;
            told.planAims = plan->aims;
            const std::vector<Move> arrows = told.line[0] == plan->moves[0] ? plan->moves : std::vector<Move>();
            const std::string goal = plan->goal + (plan->why.empty() ? "" : " " + plan->why);
            if (plan->moves.size() == 1) rows.push_back(row("", goal + " " + plan->together, plan->squares, arrows));
            else {
                rows.push_back(row("", goal, plan->squares, {}));
                rows.push_back(row("Working together", plan->together, plan->squares, arrows));
            }
        }
        // Most of what the engine does in its own games goes at their king.
        else if (theme.empty() && first_moves == 0 && king_share(told.start, quietly->played) >= KING_SHARE) {
            if (const PlanWhy king = why_king(told.start, told.line); !king.goal.empty()) {
                team = true;
                rows.push_back(row("", king.goal + (king.how.empty() ? "" : " " + king.how), king.whySquares, king.steps));
                if (!king.why.empty()) rows.push_back(row("Why here", king.why, king.whySquares, {}));
                if (!king.gain.empty()) rows.push_back(row("Working together", king.gain, king.gainSquares, {}));
            }
        }
        const int cp = told.score.cp;
        if (const auto& s = vision->theirsAsleep) {
            Bitboard who = 0;
            for (const auto& [from, to] : s->woken) who |= square_bb(from);
            rows.push_back(row("Why now", sleepers_text(told.start, *s, us, cp), who, {}));
        }
        // (Is getting the pieces out the plan already?)
        const auto homely = [&] {
            for (const Theme& t : told.planTheme) if (t.kind == Theme::DEVELOP) return true;
            for (const Idea& i : told.planIdeas) if (i.kind == IdeaKind::DEVELOP || i.kind == IdeaKind::CASTLE) return true;
            return false;
        };
        const bool home = homely();
        if (home && team && vision->oursAsleep) theme.clear();
        if (const auto& s = vision->oursAsleep; s && (team || !home)) {
            Bitboard who = 0;
            for (const auto& [from, to] : s->woken) who |= square_bb(from);
            const std::string joins = joining_text(told.start, told.line, who);
            rows.push_back(row("Not playing yet", sleepers_text(told.start, *s, us, cp) + (joins.empty() ? "" : " " + joins), who, {}));
        }
        // The plan that was found another way goes on after it. But its goal comes
        // first if there's no aim: the reasons for it follow.
        const std::ptrdiff_t first = team ? 0 : std::ptrdiff_t(theme.size());
        if (team && !theme.empty()) {
            // Only what to do, and why: the rest would be a second whole plan.
            theme[0].name = "And also";
            theme.erase(std::remove_if(theme.begin() + 1, theme.end(), [](const Recap::Part& p) { return p.name == "What it changes"; }), theme.end());
        }
        // (Alone, a row needs no name: "Why now" what? And who isn't playing yet is no
        // plan by itself: what to do with that time is.)
        if (theme.empty() && !team && !rows.empty()) {
            const bool now = rows[0].name == "Why now";
            rows[0].name.clear();
            only_asleep = !now;
            if (now) {
                Imbalance ahead;
                ahead.kind = Imbalance::DEVELOPMENT, ahead.good = us;
                const auto does = use_strength(told.start, told.line, ahead);
                if (!does) rows.erase(rows.begin());
                else rows[0].text += " What to do until then: " + does->text, rows[0].moves = does->moves, rows[0].squares |= does->squares;
            }
        }
        theme.insert(theme.begin() + first, rows.begin(), rows.end());
    }
    if (told.score.mateIn > 0) theme = mate_rows(told.start, told.line, told.score.mateIn);
    // The pawn that it's all about is the plan. What else was found comes after it.
    if (vision && !vision->targets.empty() && !told.score.mateIn)
        if (const auto p = target_plan(told.start, vision->targets[0], told.line)) {
            const std::string at = " on " + square_to_string(vision->targets[0].square);
            std::vector<Recap::Part> rows;
            const auto row = [&](const std::string& name, const std::string& text, const std::vector<Move>& moves) {
                if (text.empty()) return;
                Recap::Part q{Recap::Part::PLAN, "The longer plan", text, p->squares, moves};
                q.name = name;
                rows.push_back(std::move(q));
            };
            row("", p->goal, p->moves), row("Why here", p->why, {}), row("What it changes", p->gain, {});
            // (Not the same pawn twice, and of another plan only what to do.)
            std::erase_if(theme, [&](const Recap::Part& q) { return q.text.find(at) != std::string::npos || (q.name != "" && q.name != "Why now"); });
            for (Recap::Part& q : theme) if (q.name.empty()) q.name = "And also";
            theme.insert(theme.begin(), rows.begin(), rows.end());
        }
    // What the game is about: who has what, does it last, and what to make of it. What was
    // found above is a means for it, if it doesn't say itself how it's done.
    if (vision && vision->whole && !told.score.mateIn) {
        const WholePlan& w = *vision->whole;
        const KeyTarget* key = w.first == 0 && !vision->targets.empty() && vision->targets[0].side == us ? &vision->targets[0] : nullptr;
        std::vector<Move> as_good;
        if (vision->finding) for (const Rival& r : vision->finding->rivals) if (r.verdict == Rival::AS_GOOD) as_good.push_back(r.idea.move);
        PlanText whole = plan_text(w, from(told.line, std::size_t(w.first)), key, w.first == 0 ? vision->answers : std::vector<std::vector<Move>>(), as_good);
        // (What lasts is the picture behind a plan that can't wait, and only without one it's all.)
        if (whole.cashes_in && only_asleep && theme.size() == 1) {
            // (Who isn't playing yet is a reason to wait, next to what the game is about.)
            theme[0].name = "Not playing yet";
            whole.complete = true;
        } else if (whole.waits && !theme.empty()) {
            whole.complete = false;
        }
        // Next to a plan it only counts if it says something to do. ("Your extra knight will
        // still be there", "use your space while it lasts" and "outlast their better knights"
        // don't.) That it's over soon is a reason to hurry, though: in 262 of 278 cases it is.
        // (The pieces come out as fast as they can anyway.)
        if (!theme.empty() && !whole.complete && !whole.cashes_in)
            for (const auto kind : {PlanText::HOLD, PlanText::SIT_TIGHT, PlanText::USE, PlanText::ACT, PlanText::OUTLAST}) {
                if (whole.kind != kind) continue;
                whole.rows.clear();
                const bool now = std::any_of(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.name == "Why now"; });
                if (whole.hurry.empty() || now || starts(theme[0].text, "Get your") || starts(theme[0].text, "Castle")) break;
                Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(whole.hurry), 0, {}};
                p.name = "Why now", p.whole = true;
                theme.insert(theme.begin() + 1, std::move(p));
                break;
            }
        std::vector<Recap::Part> rows;
        for (const PlanRow& r : whole.rows) {
            Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(r.text), r.squares, r.moves};
            p.name = r.name, p.whole = true;
            rows.push_back(std::move(p));
        }
        // Extra material that isn't on the board yet: where does it come from?
        if (!rows.empty() && w.first > 0)
            if (const Asset* extra = w.asset(Imbalance::MATERIAL, us); extra && std::find(whole.uses.begin(), whole.uses.end(), to_you(extra->what.name, us)) != whole.uses.end()) {
                bool mate = false;  // the best move threatens it
                for (const Recap::Part& p : told.parts)
                    if (const std::size_t at = p.text.find("does nothing about it"); p.kind == Recap::Part::MOVE && at != std::string::npos) mate |= p.text.find(" mate", at) != std::string::npos;
                if (const std::string from_where = origin_text(told.start, told.line, w.first, mate); !from_where.empty()) {
                    Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(from_where), 0, first_of(told.line, std::size_t(w.first))};
                    p.name = extra->what.many ? "Where they come from" : "Where it comes from", p.whole = true;
                    rows.insert(rows.begin() + 1, std::move(p));
                }
            }
        // It doesn't say how, and nothing else was found? What the best line does with
        // that strength is how.
        const bool open_question = !rows.empty() && !whole.complete && theme.empty();
        if (open_question)
            for (const Imbalance& i : balance_of(told.start).all) {
                if (i.good != us || std::find(whole.uses.begin(), whole.uses.end(), to_you(i.name, us)) == whole.uses.end()) continue;
                const auto does = use_strength(told.start, told.line, i);
                if (!does) continue;
                Recap::Part how{Recap::Part::PLAN, "The longer plan", sentences(does->text), does->squares, does->moves};
                how.name = "How", how.whole = true;
                rows.insert(rows.begin() + std::ptrdiff_t(std::min<std::size_t>(rows.size(), 2)), std::move(how));
                used_up.push_back(i.kind);
                break;
            }
        if (!rows.empty() && (!open_question || !used_up.empty())) {
            const bool aims = whole.kind == PlanText::KING || whole.kind == PlanText::TARGETS;
            if (w.first > 0 && (whole.complete || theme.empty())) {
                std::string& goal = rows[0].text;
                goal[0] = char(std::tolower(goal[0]));
                goal = "Once that's settled, after " + bold(played(told.start, first_of(told.line, std::size_t(w.first) - 1)), told.line[std::size_t(w.first) - 1]) + ", " + goal;
                for (Recap::Part& p : rows) p.moves.clear();
            }
            if (!theme.empty() && !whole.complete) {
                // What another way found is the goal then, since it says what to do. The
                // strategy is the bigger picture behind it.
                Recap::Part picture = rows[0];
                picture.name = "The bigger picture";
                for (std::size_t i = 1; i < rows.size();)
                    if (whole.cashes_in && rows[i].name == "What it's built on") rows.erase(rows.begin() + std::ptrdiff_t(i));  // (said in the first sentence)
                    else if (rows[i].name == "What it's built on" || (whole.cashes_in && rows[i].name == "How")) picture.text += " " + rows[i].text, picture.squares |= rows[i].squares, rows.erase(rows.begin() + std::ptrdiff_t(i));
                    else ++i;
                rows[0] = picture;
                rows.insert(rows.begin(), theme.begin(), theme.begin() + 1), rows.insert(rows.end(), theme.begin() + 1, theme.end());
                rows[0].whole = true;
            } else if (!theme.empty() && theme[0].name == "Not playing yet") {
                rows.push_back(theme[0]);
            } else if (!theme.empty() && (!aims || theme[0].text.find("passed pawn") != std::string::npos) && theme[0].name.empty()) {
                // The pieces come out: these are the moves for it. Or else: first that, and then this.
                Recap::Part next = theme[0];
                const std::string out = "Get your pieces out, and castle. ";
                const bool same = whole.kind == PlanText::CATCH_UP && starts(next.text, "Get your pieces out");
                if (next.text.rfind(out, 0) == 0) next.text = next.text.substr(out.size());
                next.name = same ? "How" : "And also";
                rows.push_back(std::move(next));
            }
            // (What it uses, and how, needs no other row.)
            if (aims) for (const Imbalance& i : balance_of(told.start).all) if (i.good == us && std::find(whole.uses.begin(), whole.uses.end(), to_you(i.name, us)) != whole.uses.end()) used_up.push_back(i.kind);
            theme = std::move(rows);
            told.wholeKind = whole.kind, builds_on = whole.uses;
        }
    }
    // Nothing yet, but the best move goes at a weak pawn, and another one follows?
    // Then that's the plan. (Our line at 1M nodes against Stockfish's, 2,600 weak
    // pawns: if both hold, Stockfish's goes at the same pawn in 81% of 118; if only
    // later moves do, in 58%; and at one that ours leaves alone in 21%.)
    if (theme.empty() && first_moves >= 0 && !told.score.mateIn && !told.line.empty() && !told.line[0].is_capture())
        for (const Sight& s : sights_of(told.start, us)) {
            if (s.kind != Sight::WEAK_PAWN || s.good != us) continue;
            const Square pawn = lsb(s.about);
            const BuildUp up = pressure_on(told.start, first_of(told.line, 9), pawn);
            if (up.moves.size() < 2 || up.moves[0] != told.line[0]) continue;
            const auto row = [&](const std::string& name, const std::string& text, Bitboard squares, const std::vector<Move>& moves) {
                if (text.empty()) return;
                Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(text), squares, moves};
                p.name = name;
                theme.push_back(std::move(p));
            };
            row("", "Go for the weak pawn on " + square_to_string(pawn) + ". " + up.steps + (up.count.empty() ? "" : " " + up.count), up.squares, up.moves);
            row("Why here", "No other pawn can protect it" + std::string(s.detail.find("it can't move") != std::string::npos ? ", and it can't move away" : "") + ". Now " + who_protects(told.start, pawn) + ".", s.about | (told.start.attackers_to(pawn) & told.start.pieces(opposite(us))), {});
            break;
        }
    // What the side would love to have, if it could wish for something: tested, so
    // it's worth something and can be reached. Without another plan it is the plan.
    if (vision && vision->first == std::max(0, first_moves) && !told.score.mateIn) {
        const auto row = [&](const std::string& name, const std::string& text, Bitboard squares) {
            if (text.empty()) return;
            Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(text), squares, {}};
            p.name = name;
            theme.push_back(std::move(p));
        };
        int extra = team ? 1 : 0;  // (that one says enough)
        const bool planned = !theme.empty();
        std::string known;
        for (const Recap::Part& p : theme) known += p.text + " ";
        bool place = false, trade = false;
        for (const Dream& d : vision->mine) {
            if (d.kind == Dream::TRADE && first_moves == 0) continue;  // (swaps.h knows more about those)
            if (d.kind == Dream::TRADE ? trade : place || (planned && !is_sure(d))) continue;
            // The best line does something else with that piece, or the plan has told where it goes.
            if (d.kind != Dream::TRADE) {
                if (planned && (known.find(square_to_string(d.to)) != std::string::npos || known.find(" on " + square_to_string(d.from)) != std::string::npos)) continue;
                const auto goes = std::find_if(rest.begin(), rest.end(), [&](Move m) { return m.from() == d.from; });
                if (goes != rest.end() && std::none_of(d.moves.begin(), d.moves.end(), [&](Move m) { return m == *goes; })) continue;
            }
            const DreamWords w = dream_words(vision->calm, d, us);
            if (w.goal.empty()) continue;
            if (d.kind == Dream::TRADE) {
                // (No plan by itself: next to one it's a useful hint.)
                if (planned && extra++ < 2) row(w.name, w.goal + " " + w.why + " " + w.gain, w.squares), trade = true;
                continue;
            }
            place = true;
            // The way there: with the moves if the best line starts like that, or
            // else only the squares.
            std::string how;
            const bool starts_it = !d.moves.empty() && !rest.empty() && d.moves[0] == rest[0];
            if (starts_it) how = bold(vision->calm, rest[0]) + (d.moves.size() > 1 ? " is the first step." : " does that.");
            else if (d.moves.size() > 1) {
                std::vector<std::string> by;
                for (std::size_t i = 0; i + 1 < d.moves.size(); ++i) by.push_back(square_to_string(d.moves[i].to()));
                how = "It gets there by way of " + listed(by) + ", even against " + they + "'s best moves.";
            }
            if (theme.empty() || !planned) {
                std::vector<Recap::Part> after = std::move(theme);
                theme.clear();
                row("", afterwards(w.goal) + (how.empty() ? "" : " " + how), w.squares);
                row("Why here", w.why, square_bb(d.from));
                row("What it changes", w.gain, square_bb(d.to));
                theme.insert(theme.end(), after.begin(), after.end());
            } else if (extra++ < 2) row(w.name, w.goal + (how.empty() ? "" : " " + how) + (w.why.empty() ? "" : " " + w.why) + " " + w.gain, w.squares);
        }
        // And what they are after in the long run, read off the same games as your plan.
        const auto their_wants = std::find_if(told.parts.rbegin(), told.parts.rend(), [](const Recap::Part& p) { return p.kind == Recap::Part::WISH || p.kind == Recap::Part::THREAT; });
        std::optional<TheirPlan> theirs;
        if (longer && !told.score.mateIn && !plan->played.empty() && plan->start.side_to_move() == us && their_wants != told.parts.rend())
            if ((theirs = their_plan(plan->start, plan->played, longer->games, rest)) && first_moves > 0 && !still_true(*theirs, plan->start, told.start)) theirs.reset();
        if (theirs) {
            const std::string wants = "In the long run " + theirs->wants;
            // (A check is about something else.)
            if (their_wants->heading.find("What ") == 0) their_wants->text += " " + wants, their_wants->squares |= theirs->squares;
            else told.parts.insert(their_wants.base(), Recap::Part{Recap::Part::WISH, "What " + they + " wants", wants, theirs->squares, {}});
        }
        // And what they dream of. It belongs to what they want.
        if (!theirs) for (const Dream& d : vision->theirs) {
            if (d.kind == Dream::TRADE || !is_sure(d) || told.start.piece_on(d.from) != vision->calm.piece_on(d.from)) continue;
            const DreamWords w = dream_words(vision->calm, d, us);
            const auto wants = std::find_if(told.parts.rbegin(), told.parts.rend(), [](const Recap::Part& p) { return p.kind == Recap::Part::WISH || p.kind == Recap::Part::THREAT; });
            if (!w.strong || w.goal.empty() || wants == told.parts.rend()) continue;
            if (wants->text.find(square_to_string(d.to)) != std::string::npos) break;  // that's what they'd do next anyway
            const std::string who = they + "'s " + piece_on_text(vision->calm, d.from), to = square_to_string(d.to);
            const std::string does = !w.why.empty() ? w.why : w.gain.substr(0, w.gain.find(". ") + (w.gain.find(". ") != std::string::npos));
            wants->text += " In the long run " + who + " would love to " + (d.kind == Dream::PAWN ? "move up" : "get") + " to " + to + "." + (does.empty() || starts(does, "The engine") ? "" : " " + does);
            wants->squares |= square_bb(d.from) | square_bb(d.to);
            break;
        }
    }
    std::optional<Recap::Part> on_the_way;
    // A knight that the best move sends on a trip to a strong square (trip.h): that's the plan
    // if there is none, or only the big picture. But only if all the engine's games do it.
    const auto games_from_here = [&] {
        std::vector<std::vector<Move>> all;
        if (vision && vision->whole && vision->whole->first == 0) all = vision->whole->games;
        return all;
    };
    if (const auto trip = told.score.mateIn ? std::nullopt : trip_of(told.start, told.line)) {
        const std::vector<std::vector<Move>> games = games_from_here();
        const std::string piece = word_of(type_of(told.start.piece_on(trip->from))), to = square_to_string(trip->to);
        const bool sure = games.size() >= 4 && type_of(told.start.piece_on(trip->from)) == KNIGHT && trips_in(*trip, games) == int(games.size());
        const bool named = std::any_of(theme.begin(), theme.end(), [&](const Recap::Part& p) { return p.text.find(to) != std::string::npos; });
        const bool only_picture = theme.empty() || (std::all_of(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.whole; }) && (told.wholeKind == PlanText::HOLD || told.wholeKind == PlanText::SIT_TIGHT || told.wholeKind == PlanText::USE || told.wholeKind == PlanText::ACT || told.wholeKind == PlanText::OUTLAST));
        if (sure && !named && (only_picture || only_asleep)) {
            std::vector<Recap::Part> rows;
            const auto row = [&](const std::string& name, const std::string& text, Bitboard squares, const std::vector<Move>& moves) {
                Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(text), squares, moves};
                p.name = name;
                rows.push_back(std::move(p));
            };
            row("", "Bring your " + piece + " to " + to + ". " + bold(told.start, told.line[0]) + " is the first step, then " + steps_text(told.start, told.line, *trip) + (trip->steps.size() > 2 ? " follow." : " follows."), square_bb(trip->from) | square_bb(trip->to), first_of(told.line, trip->steps.back() + 1));
            row("What it changes", "On " + to + " " + arrived_text(told.start, told.line, *trip) + ".", square_bb(trip->to), {});
            if (!theme.empty() && theme[0].name.empty()) theme[0].name = "The bigger picture";
            theme.insert(theme.begin(), rows.begin(), rows.end());
        } else if (!named && only_picture && type_of(told.start.piece_on(trip->from)) == KNIGHT) {
            // (Not sure enough for a plan. But it's what the best line does, and why it's good.)
            Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences("Your " + piece + " goes to " + to + ", with " + steps_text(told.start, told.line, *trip) + ". There " + arrived_text(told.start, told.line, *trip) + "."),
                          square_bb(trip->from) | square_bb(trip->to), first_of(told.line, trip->steps.back() + 1)};
            p.name = "What the best line does";
            on_the_way = std::move(p);
        }
    }
    // Ahead in material, and the king stands in the open: that comes before anything else.
    if (const auto safe = told.score.mateIn ? std::nullopt : king_first(told.start, told.line)) {
        std::vector<Recap::Part> rows;
        const auto row = [&](const std::string& name, const std::string& text, Bitboard squares, const std::vector<Move>& moves) {
            if (text.empty()) return;
            Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(text), squares, moves};
            p.name = name;
            rows.push_back(std::move(p));
        };
        row("", safe->goal, safe->squares, safe->moves);
        row("Why that comes first", safe->why, safe->squares, {});
        // What was found before comes after it. (Getting the pieces out is what `then` says.)
        const auto next = std::find_if(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.name.empty(); });
        if (next == theme.end() || starts(next->text, "Get your pieces out") || starts(next->text, "Once that's settled") || starts(next->text, "Castle") || told.wholeKind == PlanText::HOLD || told.wholeKind == PlanText::SIT_TIGHT) row("After that", safe->then, 0, {});
        else {
            Recap::Part after = *next;
            after.name = "After that";
            rows.push_back(std::move(after));
        }
        theme = std::move(rows);
    }
    // A knight or bishop more: then every trade helps (king_first.h). That's what the plan is
    // for, or the whole plan if there's no other one.
    if (const auto trades = told.score.mateIn || told.score.cp < 100 ? std::nullopt : look_for_trades(told.start, told.line)) {
        const bool known = std::any_of(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.name == "The bigger picture" || p.text.find("rade") != std::string::npos; });
        // (Behind "get your king to safety" it's the step after the next one.)
        const auto after = std::find_if(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.name == "After that"; });
        if (!known && after != theme.end()) after->text = sentences(after->text + " " + trades->shortly);
        else if (!known) {
            Recap::Part p{Recap::Part::PLAN, "The longer plan", sentences(trades->text), 0, trades->moves};
            // ("Your extra knight lasts, and Black has nothing for it" says nothing to do. This does.)
            if (!theme.empty() && told.wholeKind == PlanText::HOLD && theme[0].whole && theme[0].name.empty()) theme[0] = std::move(p);
            else {
                if (!theme.empty()) p.name = "The bigger picture";
                theme.push_back(std::move(p));
            }
        }
    }
    // What the plan says about that square, the best move needn't say.
    const auto said_in_plan = [&] {
        if (move() == told.parts.end()) return;
        std::string& now = move()->text;
        if (const std::size_t at = now.find(" There no pawn of "); at != std::string::npos && now.find("Even then the move has a point") < at) now.erase(at, now.find('.', at) + 1 - at);
    };
    if (on_the_way && !theme.empty()) {
        const auto why = std::find_if(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.name == "Why that comes first"; });
        theme.insert(why == theme.end() ? theme.begin() + 1 : why + 1, *on_the_way), said_in_plan();
    }
    // The order in which a player should think: what is there to see, what do
    // they want, and only then a move. That comes with what it does about the
    // things that were seen.
    // Each section is about one thing: the board only has what is there, the
    // best move only what that move does, and what comes later is the plan.
    std::vector<Recap::Part> see, use, later;
    Bitboard seen = 0;
    const auto to_plan = [&](Recap::Part p, std::string text, std::vector<Move> moves) {
        p = used(p, std::move(text), std::move(moves));
        p.kind = Recap::Part::PLAN, p.heading = "The plan";
        later.push_back(std::move(p));
    };
    // "It brings the king to safety", and right below "brings it to safety".
    const auto said = [&](const std::string& text) {
        const std::string now = move() == told.parts.end() ? "" : move()->text;
        return (text.find("brings it to safety") != std::string::npos && now.find("brings the king to safety") != std::string::npos) ||
               (text.find("takes the open file") != std::string::npos && now.find("takes the open ") != std::string::npos);
    };
    if (move() != told.parts.end() && move()->text.find("on the back rank") != std::string::npos)
        for (const Color c : {opposite(us), us})
            if (const auto r = back_rank(told.start, c)) {
                Recap::Part p{Recap::Part::NOTICE, Recap::BOARD, "The king can't step off it: " + wall_text(told.start, *r) + ".", square_bb(r->king) | r->wall, {}};
                p.name = c == us ? "Your back rank" : they + "'s back rank", p.good = c != us, p.key = p.main = p.tested = true;
                see.push_back(std::move(p));
                break;
            }
    for (const Link& l : links) {
        if (!l.known) see.push_back(l.see);
        seen |= l.see.squares;
        if (!l.use) continue;
        if (l.use->text.find(bold(told.start, told.line[0])) != std::string::npos) { if (use.size() < 2 && !said(l.use->text)) use.push_back(*l.use); }
        else if (later.size() < 2) to_plan(l.see, l.use->text, l.use->moves);
    }
    // How to use what you have, how to hold back what they have, and which trades
    // help: one row each. What the best move does about something is told with it.
    const std::vector<TradeRow> trades = vision && !told.score.mateIn ? trade_rows(told, vision->swaps) : std::vector<TradeRow>();
    std::vector<Recap::Part> strengths;
    const std::vector<Link> also = also_there(told, balance, links, trades, queens);
    std::vector<Link> every = links;
    every.insert(every.end(), also.begin(), also.end());
    if (!told.score.mateIn && !told.start.in_check()) {
        std::string planned;
        for (const Recap::Part& p : theme) planned += p.text + " ";
        for (const bool own : {true, false})
            for (const Link& l : every) {
                if (l.see.good != own || l.kind == Imbalance::COUNT || (own && std::find(used_up.begin(), used_up.end(), l.kind) != used_up.end())) continue;
                if (std::any_of(use.begin(), use.end(), [&](const Recap::Part& u) { return u.name == l.see.name.substr(0, l.see.name.find(" (")); })) continue;
                // The trade says it, with the reason why.
                if (!own && std::any_of(trades.begin(), trades.end(), [&](const TradeRow& t) { return std::find(t.because.begin(), t.because.end(), l.kind) != t.because.end(); })) continue;
                if (l.kind == Imbalance::MATERIAL && !trades.empty()) continue;
                if (l.todo.find("trade") != std::string::npos && std::any_of(trades.begin(), trades.end(), [&](const TradeRow& t) { return ((square_bb(t.swap->from) | square_bb(t.swap->to)) & l.see.squares) != 0; })) continue;
                // The plan is about it anyway?
                if (own && l.kind == Imbalance::KING && planned.find(" king") != std::string::npos) continue;
                if (l.see.squares && !(l.see.squares & (l.see.squares - 1)) && planned.find(square_to_string(lsb(l.see.squares))) != std::string::npos) continue;
                // First what the best line does with it.
                if (const Imbalance* i = own ? find_imbalance(told.start, l.kind, us) : nullptr)
                    if (const auto does = use_strength(told.start, told.line, *i)) {
                        Recap::Part p = used(l.see, does->text, does->moves);
                        p.kind = Recap::Part::PLAN, p.strength = true, p.squares |= does->squares, p.concrete = true;
                        strengths.push_back(std::move(p));
                        break;
                    }
                const bool soon = l.use && l.use->text.find(bold(told.start, told.line[0])) == std::string::npos;
                const std::string todo = vision ? tested_advice(l.todo, l.kind, own, vision->swaps) : l.todo;
                if (!soon && (todo.empty() || !is_concrete(todo))) continue;
                Recap::Part p = used(l.see, soon ? l.use->text : todo, soon ? l.use->moves : std::vector<Move>());
                p.kind = Recap::Part::PLAN, p.strength = true;
                strengths.push_back(std::move(p));
                break;
            }
        // A rook against two pieces has its own rules.
        if (const auto r = rook_for_two(told.start); r && vision) {
            const RookForTwoWords w = rook_for_two_words(told.start, told.line, *r, vision->tried);
            if (!w.name.empty()) {
                Recap::Part p{Recap::Part::PLAN, Recap::STRENGTHS, sentences(w.text), 0, {}};
                p.name = w.name, p.strength = p.good = p.concrete = true;
                strengths.insert(strengths.begin(), std::move(p));
            }
        }
        for (const TradeRow& t : trades) if (strengths.size() < 3) strengths.push_back(t.part);
        const bool any = std::any_of(strengths.begin(), strengths.end(), [](const Recap::Part& p) { return p.good; });
        for (Recap::Part& p : strengths) p.heading = any ? Recap::STRENGTHS : "Hold back " + they + "'s strengths";
    }
    // (What is no imbalance, a pin or a target, isn't in there.)
    std::erase_if(later, [&](const Recap::Part& p) { return std::any_of(links.begin(), links.end(), [&](const Link& l) { return l.kind != Imbalance::COUNT && l.see.name.substr(0, l.see.name.find(" (")) == p.name; }); });
    // The engine's own games, by where they start. (Both sets together if they start at the
    // same moment.)
    struct Set { int first; const Board* start; std::vector<std::vector<Move>> games; };
    std::vector<Set> sets;
    if (vision && !told.score.mateIn && !told.line.empty()) {
        const WholePlan* w = vision->whole ? &*vision->whole : nullptr;
        if (quietly && !quietly->played.empty() && quietly->start.fen() == told.start.fen()) sets.push_back({0, &quietly->start, quietly->played});
        if (plan && plan != quietly && !plan->played.empty() && first_moves > 0) sets.push_back({first_moves, &plan->start, plan->played});
        if (w && !w->games.empty()) {
            const auto same = std::find_if(sets.begin(), sets.end(), [&](const Set& s) { return s.start->fen() == w->start.fen(); });
            if (same == sets.end()) sets.push_back({w->first, &w->start, w->games});
            else same->games.insert(same->games.end(), w->games.begin(), w->games.end());
        }
        // The pieces come out: and then? (Not if another aim stands there already.)
        const auto has = [&](const char* what) { return theme[0].text.find(what) != std::string::npos; };
        if (!theme.empty() && theme[0].name.empty() && (has("et your pieces out") || has("et your last piece") || has("astle") || has("Catch up first") || has("catch up first")) && std::none_of(theme.begin(), theme.end(), [](const Recap::Part& p) { return p.name == "And also"; }))
            for (const Set& s : sets) {
                auto next = after_that(*s.start, s.games, from(told.line, std::size_t(s.first)));
                if (!next) continue;
                // After what belongs to the pieces.
                std::size_t at = 1;
                for (std::size_t i = 1; i < theme.size(); ++i) for (const char* own : {"How", "What it's built on", "The bigger picture", "Why here", "What it changes"}) if (theme[i].name == own) at = i + 1;
                next->whole = theme[0].whole;
                theme.insert(theme.begin() + std::ptrdiff_t(at), std::move(*next));
                break;
            }
    }
    if (!theme.empty() || told.score.mateIn > 0) later = theme;
    // Nothing at all? Then why not. (Best from right here. Otherwise from where there are
    // more games.)
    if (later.empty() && vision && !told.score.mateIn && !told.line.empty()) {
        const auto best = std::max_element(sets.begin(), sets.end(), [](const Set& x, const Set& y) { return x.games.size() < y.games.size(); });
        // (Three short games say nothing about a longer plan. There are no more if the line never
        // calms down.)
        const bool forced = best != sets.end() && best->games.size() < std::size_t(WholePlan::GAMES) && (vision->first < 0 || (vision->whole && vision->whole->games.empty()));
        if (best != sets.end()) {
            Recap::Part p = forced ? no_plan_yet(told.start, told.line) : no_plan(*best->start, best->games, from(told.line, std::size_t(best->first)), told.start, told.line);
            // The games go different ways, but something may come in every one of them.
            if (const WholePlan* w = vision->whole ? &*vision->whole : nullptr; w && p.text.find("one idea comes up") == std::string::npos) {
                const std::vector<SureThing> sure = sure_things(*w, from(told.line, std::size_t(w->first)), std::size_t(std::max(2, best->first - w->first)));
                if (!sure.empty()) {
                    p.text = "There's no single plan here, but " + std::string(sure.size() == 1 ? "one thing comes" : "some things come") + " in every one of the engine's long test games: " + sure_text(sure) + ".";
                    if (std::any_of(sure.begin(), sure.end(), [](const SureThing& t) { return t.opens; })) p.text += " An open file mostly gets a rook soon, yours or " + they + "'s. So try to be there first.";
                    p.squares = 0;
                    for (const SureThing& t : sure) p.squares |= t.squares;
                }
            }
            if (best->first > 0 && !forced) {
                const std::size_t k = std::size_t(best->first) - 1;
                p.text.replace(p.text.find(" here"), 5, "");
                p.text[0] = char(std::tolower(p.text[0])), p.text = "Once that's settled, after " + bold(played(told.start, first_of(told.line, k)), told.line[k]) + ", " + p.text;
            }
            if (!maybe.empty()) p.text = maybe, p.squares = maybe_squares;
            // (A better place for that knight, and the line has one: that's the same thing.)
            if (on_the_way && !on_the_way->moves.empty()) {
                const std::string who = piece_on_text(told.start, on_the_way->moves[0].from()), your = "Your " + who.substr(0, who.find(' ')) + " goes to ";
                const std::size_t same = p.text.find("ind a better place for the " + who);
                if (same != std::string::npos && starts(on_the_way->text, your.c_str())) {
                    p.text = p.text.substr(0, same + 27 + who.size()) + ". In the best line that's " + on_the_way->text.substr(your.size());
                    p.squares |= on_the_way->squares;
                    on_the_way.reset();
                }
            }
            p.text = sentences(to_you(p.text, us));
            later.push_back(std::move(p));
            if (!maybe.empty() && !maybe_gain.empty()) {
                Recap::Part gain{Recap::Part::PLAN, "The longer plan", sentences(to_you(maybe_gain, us)), maybe_squares, {}};
                gain.name = "What it changes";
                later.push_back(std::move(gain));
            }
            if (on_the_way) later.push_back(*on_the_way), said_in_plan();
        } else if (vision->first < 0) later.push_back(no_plan_yet(told.start, told.line));
    }
    later.insert(later.begin(), strengths.begin(), strengths.end());
    if (told.left)
        for (const Recap::Part& p : told.parts)
            if (p.kind == Recap::Part::NOTICE && p.name == they + "'s last move")
                use.insert(use.begin(), used(p, bold(told.start, told.line[0]) + " goes right there. One move earlier, it would just have been taken.", {told.line[0]}));
    // (That something is given up for it was the whole text already.)
    if (starts(told.title, "Sacrifice the")) std::erase_if(use, [](const Recap::Part& p) { return p.text.find(" gives up the ") != std::string::npos; });
    if (use.size() > 2) use.pop_back();
    // Better, and there's nothing to see yet that says why: then it's what the
    // best line brings.
    if (balance && balance->coming && !told.score.mateIn && !won && !told.start.in_check() && !(balance->coming->what.good != us && threat) && (balance->coming->what.good == us ? told.materialValue : -told.materialValue) < 0.5) {
        const BalanceStory::Coming& c = *balance->coming;
        const std::vector<Move> before = first_of(c.after, c.after.size() - 1);
        Recap::Part p{Recap::Part::USE, Recap::BEST, name_of(c.what, us), c.what.squares, {c.after.back()}};
        std::string detail = to_you(c.what.detail, us);
        if (starts(detail, "You ") || starts(detail, "Your ")) detail[0] = 'y';
        if (c.what.kind != Imbalance::MATERIAL) p.text += " (" + detail + ")";
        p.text = after_arrow(p.text) + ", " + (c.after.size() == 1 ? "right after " : c.after.size() > 4 ? "a few moves later, after " : "after ") + bold(played(told.start, before), c.after.back()) + ".";
        p.name = c.what.good == us ? "What you get" : "What " + they + " gets";
        p.good = c.what.good == us, p.leads = true;
        use.push_back(std::move(p));
    }
    // Several moves did the job: why this one?
    if (vision && vision->way && !told.score.mateIn && vision->way->best == told.line[0]) {
        const Way& way = *vision->way;
        Recap::Part p{Recap::Part::USE, Recap::BEST, sentences(way.text), way.squares, {way.other}};
        p.name = "Why this way";
        use.insert(use.begin(), std::move(p));
        // (Then nobody has to be told about that move once more.)
        std::erase_if(told.parts, [&](const Recap::Part& q) { return q.kind == Recap::Part::ALTERNATIVE && !q.answers && !q.moves.empty() && q.moves[0] == way.other; });
    }
    // What on the board points to it. Two at most, each from another side, and
    // nothing that has been said already.
    if (vision && !told.score.mateIn) {
        int clues = 0;
        std::vector<std::string> names;
        for (const Clue& clue : vision->clues) {
            if (clue.best != told.line[0] || clues == 2) continue;
            const bool mine = color_of(told.start.piece_on(clue.at)) == us;
            const std::string name = mine ? "What holds it together" : "What makes it possible";
            if (std::find(names.begin(), names.end(), name) != names.end()) continue;
            const std::string thing = piece_on_text(told.start, clue.at);
            const auto said = [&](const Recap::Part& p) {
                return (p.kind == Recap::Part::MOVE || p.kind == Recap::Part::USE) && p.text.find(thing) != std::string::npos;
            };
            if (std::any_of(told.parts.begin(), told.parts.end(), said) || std::any_of(use.begin(), use.end(), said)) continue;
            Recap::Part p{Recap::Part::USE, Recap::BEST, sentences(clue.text), clue.squares, {}};
            p.name = name;
            names.push_back(name);
            use.insert(use.begin() + clues++, std::move(p));
        }
    }
    // One that matters more, or less, than it usually does. What the line does
    // something about comes first.
    if (vision && !told.score.mateIn && !told.start.in_check()) {
        std::vector<Recap::Part> keys;
        // First the pawn that it's all about. What else is said about it goes.
        if (!vision->targets.empty()) {
            const KeyTarget& t = vision->targets[0];
            const TargetWords w = target_words(told.start, t, told.line);
            const std::string at = " on " + square_to_string(t.square);
            std::erase_if(see, [&](const Recap::Part& p) { return p.has.empty() && p.name.find(at) != std::string::npos; });
            Recap::Part p{Recap::Part::NOTICE, Recap::BOARD, w.why, square_bb(t.square), {}};
            p.name = w.name, p.good = t.side == us, p.key = p.tested = p.main = true;
            if (!w.how.empty() || t.side != us) {
                const bool planned = target_plan(told.start, t, told.line).has_value();  // (that says why)
                Recap::Part u = used(p, w.how.empty() ? w.proof : planned ? w.how : w.how + " " + w.proof, w.how.empty() ? std::vector<Move>() : w.moves);
                u.main = true;
                use.insert(use.begin(), std::move(u));
            }
            keys.push_back(std::move(p));
        }
        // The file that makes the difference.
        if (vision->file) {
            const KeyFile& k = *vision->file;
            const FileWords w = file_words(told.start, k, told.line);
            std::erase_if(see, [&](const Recap::Part& p) { return p.has.empty() && (p.name == "Open " + file_text(k.file) || (k.other >= 0 && p.name == "Open " + file_text(k.other))); });
            Recap::Part p{Recap::Part::NOTICE, Recap::BOARD, w.why + " " + w.proof, w.squares, {}};
            p.name = w.name, p.good = k.side == us, p.key = p.tested = true, p.main = keys.empty();
            if (!w.how.empty()) {
                Recap::Part u = used(p, w.how, w.moves);
                u.main = p.main;
                use.insert(use.begin() + std::ptrdiff_t(std::min(keys.size(), use.size())), std::move(u));
            }
            keys.push_back(std::move(p));
        }
        const std::size_t targets = keys.size();
        for (const bool used_now : {true, false})
            for (const KeyPiece& k : vision->keys) {
                const KeyWords w = key_words(told.start, k, told.line);
                if (w.name.empty() || w.used != used_now || keys.size() > targets || (targets && keys[0].name.find(" on " + square_to_string(k.square)) != std::string::npos)) continue;
                const std::string at = " on " + square_to_string(k.square);
                // (A pawn next to the king: this says more than the row without the test.)
                const bool king = k.why == KeyPiece::TAKES_SQUARE;
                if (king) std::erase_if(see, [&](const Recap::Part& p) { return p.has.empty() && p.name.find(at) != std::string::npos; });
                // (Another row is about it already.)
                const auto same = [&](const Recap::Part& p) { return p.name.find(at) != std::string::npos || (!p.has.empty() && p.detail.find(at) != std::string::npos); };
                if (!king && (std::any_of(see.begin(), see.end(), same) || std::any_of(told.parts.begin(), told.parts.end(), same) || std::any_of(also.begin(), also.end(), [&](const Link& l) { return same(l.see); }))) continue;
                Recap::Part p{Recap::Part::NOTICE, Recap::BOARD, w.text, w.squares, {}};
                p.name = w.name, p.good = w.good, p.key = w.used, p.tested = true;
                if (!w.does.empty() && use.size() < 2) use.push_back(used(p, (w.by ? "then " : "") + bold(played(told.start, first_of(told.line, std::size_t(w.by))), told.line[std::size_t(w.by)]) + " " + w.does + ".", {told.line[std::size_t(w.by)]}));
                keys.push_back(std::move(p));
            }
        see.insert(see.begin(), keys.begin(), keys.end());
    }
    std::size_t rows = see.size();
    for (const Recap::Part& p : told.parts) if (p.kind == Recap::Part::NOTICE) ++rows, seen |= p.squares; else if (p.kind == Recap::Part::THREAT) seen |= p.squares;
    if (!told.score.mateIn && !told.start.in_check() && rows < 3)
        for (const Recap::Part& p : signs_of(told, seen, 1)) see.push_back(p);
    if (move() != told.parts.end()) told.parts.insert(told.parts.insert(move() + 1, use.begin(), use.end()) + std::ptrdiff_t(use.size()), later.begin(), later.end());
    const auto first = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind != Recap::Part::STAND && p.kind != Recap::Part::NOTICE; });
    // Who has what comes first, the own things before the others.
    std::vector<Recap::Part> have;
    std::erase_if(see, [&](const Recap::Part& p) { if (p.has.empty()) return false; have.push_back(p); return true; });
    for (const Link& l : also) if (const Recap::Part& p = l.see; true) have.insert(p.has.find("xtra") != std::string::npos || p.has.find(" for ") != std::string::npos ? have.begin() : have.end(), p);
    std::stable_sort(have.begin(), have.end(), [](const Recap::Part& x, const Recap::Part& y) { return x.good > y.good; });
    // (The key file says that already.)
    if (vision && vision->file) std::erase_if(have, [&](const Recap::Part& p) { return p.has.find("etter rook") != std::string::npos && p.detail.find(" open " + file_text(vision->file->file)) != std::string::npos && std::any_of(see.begin(), see.end(), [](const Recap::Part& q) { return starts(q.name, "Key file"); }); });
    told.parts.insert(first, see.begin(), see.end());
    told.parts.insert(std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind != Recap::Part::STAND; }), have.begin(), have.end());
    // And the pawn that it's all about before everything else.
    if (const auto it = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::NOTICE && p.main; }); it != told.parts.end()) {
        const Recap::Part main = *it;
        told.parts.erase(it);
        told.parts.insert(std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind != Recap::Part::STAND; }), main);
    }
    // One of the rows says it already.
    if (!links.empty() && !told.parts.empty() && told.parts.back().kind == Recap::Part::LESSON && told.parts.back().text.find("trade pieces") != std::string::npos && links[0].todo.find("trade pieces") != std::string::npos) told.parts.pop_back();
    drop_lonely(told.parts);
    if (vision && vision->finding && !told.score.mateIn && vision->finding->best == told.line[0]) {
        // The whole picture first: who plays along, and who doesn't yet?
        Bitboard squares = 0;
        std::string all = to_you(picture_text(told.start, us, &squares), us);
        // (Who is at home may be in the row about development.)
        if (std::any_of(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.name.find("Your lead in development") != std::string::npos; })) all = all.find(": the ") != std::string::npos ? all.substr(0, all.find(": the ")) + "." : "";
        if (!all.empty())
            for (Recap::Part& p : told.parts) if (p.kind == Recap::Part::STAND) { p.text += " " + all, p.squares |= squares; break; }
        tell_finding(told, *vision->finding);
    }
    if (!told.score.mateIn && !told.start.in_check()) tell_sights(told), tell_structure(told);
    // The same for the longer rows: does the best move, or the plan, do something about it?
    for (Recap::Part& p : told.parts)
        if (p.kind == Recap::Part::LINK || p.kind == Recap::Part::NOTICE) p.key |= std::any_of(told.parts.begin(), told.parts.end(), [&](const Recap::Part& u) { return is_about(u, p); });
    // What the plan builds on stays on the board, however little room there is.
    for (Recap::Part& p : told.parts)
        if (p.kind == Recap::Part::LINK && !p.has.empty())
            for (const std::string& name : builds_on) if (p.name.substr(0, p.name.find(" (")) == name.substr(0, name.find(" ("))) p.whole = p.key = true;
    // (A plan against their king also builds on that king being in danger, whatever it names for it.)
    if (told.wholeKind == PlanText::KING)
        for (Recap::Part& p : told.parts)
            if (is_king_row(p)) p.whole = p.key = true;
    // What a row below draws on is what matters.
    for (Recap::Part& p : told.parts) {
        if (p.kind != Recap::Part::LINK || p.has.empty()) continue;
        const std::string name = p.name.substr(0, p.name.find(" ("));
        p.key |= std::any_of(strengths.begin(), strengths.end(), [&](const Recap::Part& u) { return u.name == name; });
        for (const TradeRow& t : trades) if (std::any_of(strengths.begin(), strengths.end(), [&](const Recap::Part& u) { return u.name == t.part.name; }))
            for (const Imbalance::Kind k : t.because) if (k != Imbalance::COUNT)
                for (const Imbalance& i : balance_of(told.start).all) p.key |= i.kind == k && name_of(i, us).substr(0, name_of(i, us).find(" (")) == name;
    }
    // A piece that only gets to its square later: "the queen (on d8 by then)".
    for (Recap::Part& p : told.parts) if (p.kind == Recap::Part::PLAN) p.text = by_then(p.text, told.start);
    return told;
}

// Finding the move: what does the board point to, what decides, and what pointed
// to the best one (finder.h)?
void tell_finding(Recap& told, const Found& f) {
    const Color us = told.start.side_to_move();
    const std::string they = name_of(opposite(us));
    const auto move = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; });
    if (move == told.parts.end()) return;
    // What speaks for it, the two that count most, and what on the board makes
    // the first of them count for more here.
    struct Speech { std::string text, more, said; Bitboard squares = 0; int board = -1; };  // more: a second reason
    const auto speaks = [&](const std::vector<Hint>& hints, const std::string& known) {
        Speech s;
        std::vector<std::string> all;
        Bitboard hunted = 0;  // each target once
        const auto among = [&](Hint::Kind k) { return std::any_of(hints.begin(), hints.end(), [&](const Hint& h) { return h.kind == k; }); };
        const auto said = [&](const std::string& words) { return known.find(words) != std::string::npos; };
        for (const Hint& h : hints) {
            if (all.size() == 2) break;
            if (h.worth < 0.3 && h.kind != Hint::FREES_SLEEPER) continue;
            const std::string whom = h.squares ? piece_on_text(told.start, lsb(h.squares)) : "", who = whom.substr(0, whom.find(' '));
            const bool hunts = h.kind == Hint::CHASES || h.kind == Hint::ATTACKS || h.kind == Hint::THREATENS || h.kind == Hint::WEAK_PAWN || h.kind == Hint::HITS_CENTER || h.kind == Hint::LEVER;
            if (hunts && (h.squares & hunted)) continue;
            const bool attack = (said(whom) && (said("attacks ") || said("challenges ") || said("puts pressure ") || said("chases "))) || said("attacks the " + whom) || said("attacks the " + who + ".") || said("attacks the " + who + " and");
            std::string text = h.text;
            // The text about the move says it already, in other words. What is new
            // then: that a pawn does it, or why it counts.
            if (h.kind == Hint::CHASES && attack) text = "does that with a pawn, so protecting the " + who + " doesn't help " + they;
            else if (said(text) || (hunts && attack) || (h.kind == Hint::CENTER && (said(" center") || among(Hint::DUO))) || (h.kind == Hint::CASTLES && said("safety")) || (h.kind == Hint::CLEARS_CASTLE && said("castling")) ||
                     ((h.kind == Hint::LEVER || h.kind == Hint::HITS_CENTER) && said("challenges")) || ((h.kind == Hint::HALF_FILE || h.kind == Hint::OPEN_FILE) && said("open ")) || (h.kind == Hint::GIVES_CHECK && said("check")) ||
                     (h.kind == Hint::PASSED && said("passed pawn")) || (h.kind == Hint::FLEES && said("away from")) || (h.kind == Hint::OPENS_WAY && (said("opens the") || said("opens a line")) && said(whom)) || (h.kind == Hint::PINS && said("pins")) || (h.kind == Hint::UNPINS && said("from the pin")) ||
                     (h.kind == Hint::SUPPORTS && said("protects")) || (h.kind == Hint::KING_IN && said("king closer")) || (h.kind == Hint::PREPARES && (said("Next you'd like") || said("is next")))) {
                // (But the fact behind it is new.)
                const char* idea = h.kind == Hint::LEVER ? "a pawn break" : h.kind == Hint::HITS_CENTER ? "pressure on the center" : h.kind == Hint::CENTER || h.kind == Hint::DUO ? "a pawn in the center" : h.kind == Hint::GIVES_CHECK ? "a check" : h.kind == Hint::CASTLES ? "castling" :
                                   h.kind == Hint::OPEN_FILE ? "an open file" : h.kind == Hint::SUPPORTS ? "holding the center" : h.kind == Hint::UNPINS ? "getting out of a pin" : nullptr;
                if (idea && h.board >= 0 && s.board < 0 && all.empty()) s.board = h.board, s.said = idea;
                continue;
            }
            // (What makes it typical may be what was just said.)
            if (h.kind == Hint::USUAL && ((h.squares & s.squares & ~h.reason) || known.find("typical") != std::string::npos)) text = "is typical with these pawns";
            // "Attacks the bishop on b4, and gets away from the bishop on b4."
            if (h.kind == Hint::FLEES && !all.empty() && all[0].find(whom) != std::string::npos) continue;
            if (hunts) hunted |= h.squares;
            if (!h.because.empty() && all.empty()) text += (starts(h.because, "where") ? " " : ", ") + h.because, s.squares |= h.reason;
            if (h.board >= 0 && all.empty() && s.said.empty()) s.board = h.board;
            all.push_back(std::move(text)), s.squares |= h.squares;
        }
        if (!all.empty()) s.text = all[0];
        if (all.size() == 2) s.more = all[1];
        return s;
    };
    // A reason that hangs together with the rest of the board says more than one
    // that stands alone, if it isn't much weaker.
    const auto connected_first = [](std::vector<Hint> hints) {
        const auto value = [](const Hint& h) { return h.worth + (h.board >= 0 || !h.because.empty() ? 0.5 : 0); };
        std::stable_sort(hints.begin(), hints.end(), [&](const Hint& a, const Hint& b) { return value(a) > value(b); });
        return hints;
    };
    std::vector<Recap::Part> rows;
    const auto row = [&](const std::string& name, const std::string& text, Bitboard squares, std::vector<Move> moves, bool good) {
        Recap::Part p{Recap::Part::IDEA, Recap::IDEAS, sentences(text), squares, std::move(moves)};
        p.name = name, p.good = good, p.leads = true;
        rows.push_back(std::move(p));
    };
    // Something they'd like to play, and the best move is what makes it possible.
    for (const BlockedPush& p : blocked_pushes(told.start)) {
        if (p.blocker != told.line[0].from() || p.to == told.line[0].to()) continue;
        row(square_to_string(p.pawn) + "-" + square_to_string(p.to), "would chase the " + piece_on_text(told.start, p.target) + " with a pawn. But your own " + piece_on_text(told.start, p.blocker) + " stands in the way.", square_bb(p.pawn) | square_bb(p.target) | square_bb(p.blocker), {}, true);
        break;
    }
    for (const Rival& r : f.rivals) {
        const Speech speech = speaks(connected_first(r.idea.hints), "");
        const std::string idea = speech.text + (speech.more.empty() ? "" : (speech.text.find(", ") != std::string::npos ? ". It also " : ", and ") + speech.more);
        if (idea.empty() || rows.size() == 3) continue;
        const std::string against = r.verdict == Rival::AS_GOOD || r.verdict == Rival::LOSES ? "" : against_text(r.idea, told.start);
        const Board after = played(told.start, {r.idea.move});
        std::string text = idea + ". ", answer = r.line.empty() ? "" : bold(after, r.line[0]);
        std::vector<Move> moves{r.idea.move};
        const std::string does = r.line.empty() ? "" : purpose_text(after, r.line, 30);
        switch (r.verdict) {
            case Rival::AS_GOOD: text += r.comesLater ? "About as good: the best line plays it a little later." : "About as good."; break;
            case Rival::LESS: text += r.comesLater ? "A bit less good now: the best line plays it a little later." : "Playable, but a bit less good."; if (!against.empty()) text += " " + against + "."; break;
            case Rival::LOSES:
                moves.push_back(r.line[0]);
                text += starts(does, "wins") || starts(does, "mates") || starts(does, "is checkmate") ? "But then " + they + " has " + answer + ", which " + short_clause(does) + "." : "But after " + answer + " it costs you " + (r.lost >= 280 ? "a piece" : "at least a pawn") + ".";
                break;
            case Rival::WORSE:
                moves.push_back(r.line[0]);
                {
                    // What it does if that says something, and where it leaves you.
                    bool strong = false;
                    for (const char* what : {"attacks", "forks", "gives check", "gains", "pins", "puts pressure", "threatens", "chases", "aims", "takes the"}) strong = strong || starts(does, what);
                    const int now = state_of(told.score), then = state_of(r.score);
                    text += "But then comes " + answer + (strong ? ", which " + short_clause(does) : "") + ". ";
                    text += now == then ? "That costs you " + pawns_text(std::max(30, told.score.cp - r.score.cp)) + "." : then == 0 ? "Then the position is only about equal." : then > 0 ? "Then you're only " + std::string(state_text(then)) + "." : "Then " + they + " is " + state_text(-then) + ".";
                    if (!against.empty()) text += " " + against + ".";
                }
                break;
        }
        row(bold(told.start, r.idea.move).substr(2, bold(told.start, r.idea.move).size() - 4), text, square_bb(r.idea.move.from()) | square_bb(r.idea.move.to()), moves, r.verdict == Rival::AS_GOOD || r.verdict == Rival::LESS);
    }
    // And the best one: what could have told you?
    // And what the other side wanted: is it still possible?
    std::string stops;
    Bitboard stopped = 0;
    for (const Recap::Part& p : told.parts) {
        if (p.kind != Recap::Part::WISH || p.moves.size() != 1) continue;
        const Board after = played(told.start, {told.line[0]});
        Board free = told.start;
        free.make_null_move();
        const auto fine = [&](const Board& b) {
            MoveList legal;
            generate_legal_moves(b, legal);
            for (const Move m : legal) if (m == p.moves[0]) return !loose_pieces(played(b, {m}), opposite(us));
            return false;
        };
        if (after.in_check() || !fine(free) || fine(after)) continue;
        MoveList legal;
        generate_legal_moves(after, legal);
        const bool there = std::any_of(legal.begin(), legal.end(), [&](Move m) { return m == p.moves[0]; });
        // (As it's written there, with the right number.)
        const std::size_t open = p.text.find("**"), close = open == std::string::npos ? open : p.text.find("**", open + 2);
        if (close == std::string::npos) continue;
        stops = p.text.substr(open, close + 2 - open) + (there ? ", which would lose the " + piece_on_text(played(after, {p.moves[0]}), lsb(loose_pieces(played(after, {p.moves[0]}), opposite(us)))) + " now" : "");
        stopped = square_bb(p.moves[0].from()) | square_bb(p.moves[0].to());
        break;
    }
    // What none of the equally good ones has comes first: that tells them apart.
    std::vector<Hint> hints = f.hints;
    // (The move that the board gives them says the same as what they really want.)
    if (!stops.empty()) std::erase_if(hints, [&](const Hint& h) { return h.kind == Hint::STOPS_WISH || (h.kind == Hint::STOPS_PUSH && h.squares == stopped); });
    for (Hint& h : hints) if (h.worth >= 0.3 && std::none_of(f.rivals.begin(), f.rivals.end(), [&](const Rival& r) { return r.verdict == Rival::AS_GOOD && std::any_of(r.idea.hints.begin(), r.idea.hints.end(), [&](const Hint& o) { return o.kind == h.kind && o.squares == h.squares; }); })) h.worth += 0.5;
    const Speech best_speech = speaks(connected_first(hints), move->text);
    Bitboard squares = best_speech.squares | stopped;
    std::string points = best_speech.text;
    // (A quiet step with the king looks like nothing, unless you ask what can still go wrong.)
    const auto safe = told.score.mateIn ? std::nullopt : king_first(told.start, told.line);
    const bool home = safe && type_of(told.start.piece_on(told.line[0].from())) == KING;
    if (home) {
        Recap::Part p{Recap::Part::USE, Recap::BEST, "You have more than enough to win, so ask what can still go wrong. That's your king on " + square_to_string(told.start.king_square(us)) + ": it stands in the open.", safe->squares, {}};
        p.name = "What points to it";
        told.parts.insert(move + 1, std::move(p));
    }
    // Nothing that speaks for it by itself? Then what's on the board may: what the
    // move makes use of (sights.h).
    std::string use;
    if (points.empty() && best_speech.board < 0) {
        std::vector<Sight> all = sights_of(told.start, us);
        std::erase_if(all, [&](const Sight& s) {
            const bool place = s.kind == Sight::WEAK_SQUARE || s.kind == Sight::WEAK_PAWN || s.kind == Sight::TARGET || s.kind == Sight::OPEN_FILE || s.kind == Sight::HALF_FILE || s.kind == Sight::PINNED || s.kind == Sight::PASSED_PAWN;
            return !place || s.good != us || !uses(told.start, told.line[0], s);
        });
        std::stable_sort(all.begin(), all.end(), [](const Sight& x, const Sight& y) { return x.weight > y.weight; });
        if (all.size() > 1 && all[1].about == all[0].about) all.erase(all.begin() + 1);
        for (std::size_t i = 0; i < all.size() && i < 2; ++i) {
            std::string name = all[i].name;
            name[0] = char(std::tolower(name[0]));
            use += (i ? " and the " : "the ") + name, squares |= all[i].squares;
        }
        if (!use.empty()) points = use + ": " + bold(told.start, told.line[0]) + (all.size() > 1 ? " makes use of both" : all[0].kind == Sight::WEAK_PAWN || all[0].kind == Sight::TARGET || all[0].kind == Sight::PINNED ? " goes at it" : " makes use of it");
    }
    if (use.empty() && f.hints.empty() && f.rank >= Finder::LOOKED_AT) points = "not much: the board points to other moves first, so this one is hard to find. Compare them, and it's what is left";
    else if (use.empty() && !points.empty()) points = "it " + points;
    if (best_speech.board >= 0) {
        const std::string reason = fact_reason(best_speech.board, us, told.start);
        if (best_speech.said.empty()) points += ", and that counts for more " + reason;
        else points = best_speech.said + " counts for more " + reason + (points.empty() ? "" : ". And " + points);
        // What the reason draws on is on the board, so that's where it's seen first.
        const std::string seen = fact_text(best_speech.board, us, told.start, &squares);
        const bool known = std::any_of(told.parts.begin(), told.parts.end(), [&](const Recap::Part& p) {
            const auto in = [&](const char* w) { return p.name.find(w) != std::string::npos || (p.kind == Recap::Part::STAND && p.text.find(w) != std::string::npos); };
            if (p.kind != Recap::Part::STAND && p.kind != Recap::Part::NOTICE && p.kind != Recap::Part::LINK) return false;
            const int k = best_speech.board;
            return (k == Fact::AHEAD || k == Fact::BEHIND) ? in("development") || in("n't developed ") || in("not developed ") : k == Fact::THEIR_KING_MID || k == Fact::OUR_KING_MID || k == Fact::BARE_KING || k == Fact::OUR_BARE_KING ? in(k == Fact::THEIR_KING_MID || k == Fact::BARE_KING ? (they + "'s exposed king").c_str() : "Your exposed king") || in("king in the middle") : k == Fact::LOCKED && in("locked");
        });
        if (!known) for (Recap::Part& p : told.parts) if (p.kind == Recap::Part::STAND) { p.text += " " + capital(seen) + "."; break; }
    }
    if (!best_speech.more.empty()) points += (best_speech.board >= 0 || best_speech.text.find(", ") != std::string::npos ? ". It also " : ", and ") + best_speech.more;
    if (!stops.empty()) points += (points.empty() ? "it stops " : points.find(". It also ") != std::string::npos ? ". And it stops " : ". It also stops ") + stops;
    if (!points.empty() && !home) {
        Recap::Part p{Recap::Part::USE, Recap::BEST, sentences(capital(points) + "."), squares, {}};
        p.name = "What points to it";
        told.parts.insert(move + 1, std::move(p));
    }
    if (rows.empty()) return;
    // The other moves are in the list: no need to name them twice.
    const auto best = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; });
    if (const std::size_t at = best->text.find(" It isn't the only good move:"); at != std::string::npos) best->text.erase(at, best->text.find("about as good.", at) + 14 - at);
    std::erase_if(told.parts, [&](const Recap::Part& p) { return p.kind == Recap::Part::ALTERNATIVE && !p.answers && !p.moves.empty() && std::any_of(f.rivals.begin(), f.rivals.end(), [&](const Rival& r) { return r.idea.move == p.moves[0]; }); });
    told.parts.insert(std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; }), rows.begin(), rows.end());
}

int plan_rank(const Recap::Part& p) {
    if (p.name.empty()) return 9;  // the goal
    if (p.name == "Why that comes first") return 7;
    if (p.name == "After that" || starts(p.name, "Where the") || p.name == "Where it comes from") return 8;
    if (p.name == "What it's built on") return 7;
    if (p.name == "How" || p.name == "What the best line does") return 6;
    if (p.name == "The bigger picture") return 5;
    if (p.name == "Why now" || p.name == "No hurry") return 4;
    if (p.name == "Where it leads") return 3;
    if (starts(p.name, "If ")) return 2;
    return p.name == "And also" ? 0 : 1;
}

bool shorten(Recap& recap) {
    const auto last = [&](Recap::Part::Kind kind) {
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].kind == kind && !recap.parts[i].main) return int(i);
        return -1;
    };
    // What the best line does about something that was seen goes with it: nothing
    // is answered that isn't on the list any more.
    const auto about = is_about;
    const auto drop = [&](int at) {
        if (at < 0) return false;
        const Recap::Part gone = recap.parts[at];
        recap.parts.erase(recap.parts.begin() + at);
        std::erase_if(recap.parts, [&](const Recap::Part& p) { return about(p, gone); });
        drop_lonely(recap.parts);
        return true;
    };
    const auto many = [&](Recap::Part::Kind kind) { return std::count_if(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return p.kind == kind; }); };
    // Rows of what is seen. A question that is answered below stays with its answer.
    // (Who has what stands in two columns: that is counted by itself.)
    const auto column = [](const Recap::Part& p) { return p.kind == Recap::Part::LINK && !p.has.empty(); };
    const auto rows = [&] { return many(Recap::Part::LINK) + many(Recap::Part::NOTICE) - std::count_if(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return column(p) || (p.kind == Recap::Part::NOTICE && p.tested); }); };
    const auto drop_column = [&](std::ptrdiff_t most) {
        for (const bool good : {true, false}) {
            if (std::count_if(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return column(p) && p.good == good; }) <= most) continue;
            // (What the plan builds on goes last: a plan against a king that nobody
            // called unsafe can't be understood.)
            for (const bool whole : {false, true}) for (const bool material : {false, true}) for (const bool key : {false, true})
                for (std::size_t i = recap.parts.size(); i-- > 0;) if (const Recap::Part& p = recap.parts[i]; column(p) && p.good == good && p.whole == whole && p.material == material && p.key == key) return drop(int(i));
        }
        return false;
    };
    const auto drop_strength = [&](std::ptrdiff_t most) {
        const auto one = [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && p.strength; };
        if (std::count_if(recap.parts.begin(), recap.parts.end(), one) <= most) return false;
        // General advice goes before a trade that was tested, and what the moves do with
        // a strength goes last.
        for (const bool concrete : {false, true})
            for (const bool leads : {true, false})
                for (std::size_t i = recap.parts.size(); i-- > 0;) if (one(recap.parts[i]) && recap.parts[i].leads == leads && recap.parts[i].concrete == concrete) return drop(int(i));
        return false;
    };
    const auto asked = [&](const Recap::Part& p) { return p.kind == Recap::Part::NOTICE && std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& q) { return q.answers && !p.moves.empty() && q.moves[0] == p.moves[0]; }); };
    // First the rows that the best line does nothing about. The first plan is the
    // one that matters most, so of those it's the last to go.
    const auto row = [&] {
        int plan = -1, answered = -1;
        for (std::size_t i = 0; i < recap.parts.size() && plan < 0; ++i) if (recap.parts[i].kind == Recap::Part::LINK && !column(recap.parts[i])) plan = int(i);
        const auto has_use = [&](const Recap::Part& p) { return std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& u) { return about(u, p); }); };
        for (std::size_t i = recap.parts.size(); i-- > 0;) {
            const Recap::Part& p = recap.parts[i];
            if ((p.kind != Recap::Part::LINK && p.kind != Recap::Part::NOTICE) || column(p) || p.tested || asked(p)) continue;
            if (has_use(p)) { if (answered < 0) answered = int(i); }
            else if (int(i) != plan) return int(i);
        }
        return plan >= 0 && !has_use(recap.parts[plan]) ? plan : answered;
    };
    // Another move that nobody asked about.
    const auto other = [&] {
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].kind == Recap::Part::ALTERNATIVE && !recap.parts[i].answers) return int(i);
        return -1;
    };
    if (many(Recap::Part::ALTERNATIVE) > 1 && drop(other())) return true;
    if (rows() > 4 && drop(row())) return true;
    // Two of the short rows share a line, so they go in pairs.
    const auto drop_sights = [&](int most) {
        if (many(Recap::Part::SIGHT) <= most) return false;
        while (many(Recap::Part::SIGHT) > most) drop(last(Recap::Part::SIGHT));
        return true;
    };
    if (drop(last(Recap::Part::LESSON))) return true;
    // The line says it, too, only with less words.
    if (drop(last(Recap::Part::NEXT))) return true;
    // More wishes than the plan itself: the trade, the other square.
    const auto extra = [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && (starts(p.name, "The trade") || starts(p.name, "Where your")); };
    const auto drop_extra = [&](int most) {
        if (std::count_if(recap.parts.begin(), recap.parts.end(), extra) <= most) return false;
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (extra(recap.parts[i])) return drop(int(i));
        return false;
    };
    if (drop_extra(1)) return true;
    if (many(Recap::Part::IDEA) > 2 && drop(last(Recap::Part::IDEA))) return true;
    // True for whoever brings the pieces out: the moves to click through say more.
    for (std::size_t i = 0; i < recap.parts.size(); ++i)
        if (many(Recap::Part::IDEA) && recap.parts[i].kind == Recap::Part::PLAN && !recap.parts[i].name.empty() && starts(recap.parts[i].text, "Then every piece takes part")) return drop(int(i));
    // What points to the best move says more than what is true for any knight.
    if (std::any_of(recap.parts.begin(), recap.parts.end(), [](const Recap::Part& p) { return p.name == "What points to it"; }))
        for (std::size_t i = 0; i < recap.parts.size(); ++i)
            if (recap.parts[i].kind == Recap::Part::PLAN && !recap.parts[i].name.empty() && starts(recap.parts[i].text, "At the edge a knight reaches")) return drop(int(i));
    const auto clue = [](const Recap::Part& p) { return p.name == "What holds it together" || p.name == "What makes it possible"; };
    const auto other_use = [&] { for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].kind == Recap::Part::USE && recap.parts[i].name != "What points to it") return int(i); return -1; };
    if (many(Recap::Part::USE) > 1) {
        // What you have, and how the move uses it ("Up a rook -> ..."), stays longer
        // than a clue, and a clue longer than what is done about a single thing.
        const auto uses = [&](const Recap::Part& p) { return p.kind == Recap::Part::USE && !starts(p.name, "What ") && !starts(p.name, "Why "); };
        const auto single = [&](const Recap::Part& p) { return uses(p) && std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& q) { return q.kind == Recap::Part::NOTICE && about(p, q); }); };
        const auto last_of = [&](const auto& which) { for (std::size_t i = recap.parts.size(); i-- > 0;) if (which(recap.parts[i])) return int(i); return -1; };
        if (last_of(clue) >= 0) {
            if (drop(last_of(single))) return true;
            if (last_of(uses) >= 0) return drop(last_of(clue));
        }
        // (What the line brings is the only reason that is told: that stays.)
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].kind == Recap::Part::USE && !starts(recap.parts[i].name, "What ") && !starts(recap.parts[i].name, "Why ")) return drop(int(i));
        return drop(other_use());
    }
    // That there is no plan helps less than anything that one can use.
    for (std::size_t i = 0; i < recap.parts.size(); ++i) if (recap.parts[i].none) return drop(int(i));
    if (drop_strength(2) || drop_column(2)) return true;
    if (const int at = last(Recap::Part::PLAN); at >= 0 && recap.parts[at].leads && !recap.parts[at].strength && drop(at)) return true;
    // (But if one of them is all there is, it's the plan.)
    if (std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && !extra(p); }) && drop_extra(0)) return true;
    if (rows() > 3 && drop(row())) return true;
    if (drop_sights(4)) return true;
    if (drop(other())) return true;
    if (rows() > 2 && drop(row())) return true;
    // The moves alone say less than what the best one does about what was seen,
    // and the engine shows them, too.
    if (!recap.line.empty()) { recap.line.clear(); return true; }
    // A plan that says what it's built on, how it's done and where it leads says more than
    // single hints: what one can do with this or that goes first.
    const auto in_plan = [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && !p.strength; };
    if (std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return in_plan(p) && p.whole; })) {
        const auto drop_plan = [&](int most) {
            for (int rank = 0; rank <= most; ++rank)
                for (std::size_t i = recap.parts.size(); i-- > 0;) if (in_plan(recap.parts[i]) && plan_rank(recap.parts[i]) == rank) return drop(int(i));
            return false;
        };
        if (drop_plan(0) || drop_strength(1) || drop_sights(0) || drop(row()) || drop_plan(1)) return true;
        if (drop(last(Recap::Part::IDEA)) || drop(last(Recap::Part::USE)) || drop_strength(0)) return true;
        // (What is there and isn't used by the plan.)
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (column(recap.parts[i]) && !recap.parts[i].whole && std::count_if(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return column(p) && p.good == recap.parts[i].good; }) > 1) return drop(int(i));
        if (drop_plan(3) || drop_column(2)) return true;
    }
    // What explains the best move says more than a second thing that is only there.
    if (const int at = last(Recap::Part::USE), seen = row(); at >= 0 && seen >= 0 && rows() > 1) {
        const bool used = std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& u) { return about(u, recap.parts[seen]); });
        if ((clue(recap.parts[at]) || !used) && drop(seen)) return true;
    }
    // What the best move does with something you have says more than what is
    // generally good with it.
    for (std::size_t i = recap.parts.size(); i-- > 0;)
        if (recap.parts[i].kind == Recap::Part::PLAN && recap.parts[i].strength && recap.parts[i].leads) return drop(int(i));
    if (other_use() >= 0 && drop_sights(0)) return true;
    if (drop(other_use())) return true;
    // What points to the best move is what one can learn from it: it stays longer
    // than the details of the longer plan. If it goes, what it draws on goes, too.
    if (const int at = last(Recap::Part::USE); at >= 0) {
        const auto detail = [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && !p.name.empty() && !p.strength; };
        if (std::count_if(recap.parts.begin(), recap.parts.end(), detail) > 1)
            for (const bool any : {false, true}) for (std::size_t i = recap.parts.size(); i-- > 0;) if (detail(recap.parts[i]) && (any || recap.parts[i].name != "After that")) return drop(int(i));
        for (Recap::Part& p : recap.parts) if (p.kind == Recap::Part::STAND)
            for (int f = 0; f < Fact::BOARD_COUNT; ++f) {
                const std::string fact = fact_text(f, recap.start.side_to_move(), recap.start);
                if (const std::size_t from = fact.empty() ? std::string::npos : p.text.find(" " + capital(fact) + "."); from != std::string::npos) p.text.erase(from, fact.size() + 2);
            }
        return drop(at);
    }
    if (drop_sights(2)) return true;
    if (drop_strength(1)) return true;
    if (rows() > 1 && drop(row())) return true;
    if (drop(row())) return true;
    if (drop(last(Recap::Part::IDEA))) return true;
    if (drop_sights(0)) return true;
    // (That their king is in danger says more about a plan against it than why it's urgent.)
    if (recap.wholeKind == PlanText::KING && std::any_of(recap.parts.begin(), recap.parts.end(), is_king_row))
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].kind == Recap::Part::PLAN && recap.parts[i].name == "Why now") return drop(int(i));
    if (drop_column(1)) return true;
    for (std::size_t i = 0; i < recap.parts.size(); ++i) if (recap.parts[i].kind == Recap::Part::NOTICE && recap.parts[i].tested && !recap.parts[i].main) return drop(int(i));
    if (drop(last(Recap::Part::WISH))) return true;
    // A plan without its reasons is only half a plan: they go after all that can be spared.
    if (const int at = last(Recap::Part::PLAN); at >= 0 && !recap.parts[at].name.empty() && drop(at)) return true;
    // What is left are answers, and they go together with their questions.
    if (drop_column(0)) return true;
    const int answer = last(Recap::Part::ALTERNATIVE);
    // (The last strength goes at the very end: only the threat, the move and the plan stay longer.)
    if (answer < 0) {
        if (drop(row()) || drop_strength(0)) return true;
        // The pawn that it's all about: what the move does with it, and then the pawn.
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].main) return drop(int(i));
        return false;
    }
    const Move taken = recap.parts[answer].moves[0];
    std::erase_if(recap.parts, [&](const Recap::Part& p) { return (p.kind == Recap::Part::ALTERNATIVE || p.kind == Recap::Part::NOTICE) && !p.moves.empty() && p.moves[0] == taken; });
    return true;
}
