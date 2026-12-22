#include "events.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

#include "bitboard.h"
#include "causes.h"
#include "movegen.h"
#include "squares.h"

const char* event_name(EventKind k) {
    static const char* const NAMES[] = {
        "best move is with it", "moves soon", "a piece goes there", "gets taken", "attacked by more", "protected by more", "gets traded or lost",
        "takes a piece", "takes a pawn", "gives check", "steps back", "runs from an attack", "traded for its like", "goes to a better square in steps", "stays where it is",
        "attacks the queen", "attacks something unprotected", "pins something", "gets out of a pin", "blocks a check", "comes to protect the king", "gets behind the passed pawn",
        "rook goes up the board", "lines up with another piece", "goes to the edge", "goes to the long diagonal", "crosses into their half", "protects something under attack",
        "king steps aside", "king leaves a check", "king goes to the center",
        "pawn makes a way out for the king", "pawn takes a pawn", "pawn takes a piece", "pawn locks with theirs", "pawn attacks a piece", "pawn protects something", "pawn goes two steps",
        "rook pawn runs", "pawn queens", "pawn is given up", "pawn takes away a square", "pawn in front of the king moves",
        "file gets opened", "file gets half-opened", "file is taken over", "own weak square gets covered", "more grip on the center", "way in gets closed",
        "gets driven away", "gets less room", "their passed pawn is won", "their king has to move", "their king loses its pawns",
        "goes to an endgame", "goes to a pawn endgame", "position opens up", "center gets locked", "tension stays", "tension is resolved", "queens stay on", "more room for the pieces",
        "less room for their pieces", "play on the kingside", "play on the queenside", "play in the center", "quiet play", "forcing play", "wins a pawn", "wins a piece or more",
        "gives up material", "mates", "bishop for a knight", "knight for a bishop", "trades the bad bishop", "defends", "repeats",
    };
    static_assert(std::size(NAMES) == std::size_t(EVENT_NB));
    return NAMES[int(k)];
}

Trace::Trace(const Board& start, const std::vector<Move>& line) : at{start}, origin(line.size()), victim(line.size(), NO_SQUARE) {
    for (int s = 0; s < 64; ++s) came[s] = start.piece_on(Square(s)) == NO_PIECE ? NO_SQUARE : Square(s);
    at.reserve(line.size() + 1);
    for (std::size_t i = 0; i < line.size(); ++i) {
        const Move m = line[i];
        const Color mover = at.back().side_to_move();
        if (m.is_capture()) {
            const Square on = m.flag() == EP_CAPTURE ? Square(mover == WHITE ? m.to() - 8 : m.to() + 8) : m.to();
            victim[i] = came[on];
            came[on] = NO_SQUARE;
        }
        origin[i] = came[m.from()];
        came[m.to()] = m.is_promotion() ? NO_SQUARE : came[m.from()];
        came[m.from()] = NO_SQUARE;
        if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
            const bool king = m.flag() == KING_CASTLE;
            const Square from = Square(king ? m.from() + 3 : m.from() - 4), to = Square(king ? m.from() + 1 : m.from() - 1);
            came[to] = came[from];
            came[from] = NO_SQUARE;
        }
        at.push_back(at.back());
        at.back().make_move(m);
    }
}

namespace {
constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
constexpr Bitboard DARK = 0xAA55AA55AA55AA55ULL;
constexpr Bitboard CENTER_FILES = (FILE_A_BB << 2) | (FILE_A_BB << 3) | (FILE_A_BB << 4) | (FILE_A_BB << 5);
int many(Bitboard b) { return std::popcount(b); }
Bitboard bit(Square s) { return s == NO_SQUARE ? 0 : square_bb(s); }
}  // namespace

std::vector<Event> find_events(const Board& start, const std::vector<Move>& line) {
    std::vector<Event> events;
    if (line.empty()) return events;
    Bitboard where[EVENT_NB] = {};
    bool any[EVENT_NB] = {};
    auto say = [&](EventKind k, Bitboard b) { if (b) { where[int(k)] |= b; any[int(k)] = true; } };
    auto say_all = [&](EventKind k, bool holds) { if (holds) any[int(k)] = true; };  // about the whole position

    const Trace t(start, line);
    const Board& end = t.at.back();
    const Color us = start.side_to_move(), them = opposite(us);
    const Scene first(start), last(end);
    const Scene::Side &we = first.side[us], &they = first.side[them], &weEnd = last.side[us], &theyEnd = last.side[them];
    const int phase = start.game_phase(), length = int(line.size());
    auto stands = [&](Square s) { return t.came[s] == s; };  // at the end, where it was at the start

    Bitboard movedOurs = 0, movedTheirs = 0;
    int moves[SQUARE_NB] = {}, wing[3] = {}, forcing = 0, captures = 0, ownHalf = 0, ourMoves = 0;
    for (int i = 0; i < length; ++i) {
        const Board &before = t.at[i], &after = t.at[i + 1];
        const Move m = line[i];
        const Square from = m.from(), to = m.to(), was = t.origin[i];
        const PieceType type = type_of(before.piece_on(from));
        const bool ours = before.side_to_move() == us;
        const PieceType victim = m.flag() == EP_CAPTURE ? PAWN : m.is_capture() ? type_of(before.piece_on(to)) : KING;
        (ours ? movedOurs : movedTheirs) |= bit(was);
        if (m.is_capture()) { ++captures; say(ours ? EventKind::TAKEN : EventKind::LOST, bit(t.victim[i])); }
        if (!ours) {
            if (type == KING && !before.in_check() && phase >= 10) say(EventKind::THEIR_KING_MOVES, bit(was));
            // It was attacked by our move just before, wasn't before that, and goes.
            if (i > 0 && !m.is_capture() && type != PAWN && type != KING && before.is_attacked(from, us) && !t.at[i - 1].is_attacked(from, us) && line[i - 1].to() != from)
                say(EventKind::DRIVEN_AWAY, bit(was));
            continue;
        }
        ++ourMoves;
        if (i == 0) say(EventKind::BEST_MOVE, bit(from));
        if (i < 6) { say(EventKind::MOVES_SOON, bit(was)); say(EventKind::GOES_THERE, square_bb(to)); }
        const bool check = after.in_check();
        if (i < 8) {
            forcing += check || m.is_capture();
            const int f = file_of(to);
            ++wing[f <= 2 ? 0 : f <= 4 ? 1 : 2];
            ownHalf += relative_rank(us, to) <= 3 && !m.is_capture() && !check;
        }
        if (was == NO_SQUARE) continue;
        ++moves[was];
        const Bitboard here = square_bb(to), attacks = piece_attacks(after.piece_on(to), to, after.occupied()), attacked = piece_attacks(before.piece_on(from), from, before.occupied());
        if (check) say(EventKind::CHECKS, bit(was));
        if (type == PAWN) {
            if (m.is_promotion()) say(EventKind::PAWN_QUEENS, bit(was));
            if (m.is_capture()) say(victim == PAWN ? EventKind::PAWN_TAKES_PAWN : EventKind::PAWN_TAKES_PIECE, bit(was));
            if (attacks & after.pieces(them) & ~after.pieces(them, PAWN)) say(EventKind::PAWN_KICKS, bit(was) | (attacks & after.pieces(them) & ~after.pieces(them, PAWN) & start.pieces(them)));
            for (Bitboard g = attacks & after.pieces(us) & ~attacked; g;) if (after.is_attacked(pop_lsb(g), them)) { say(EventKind::PAWN_GUARDS, bit(was)); break; }
            if (std::abs(to - from) == 16) say(EventKind::PAWN_TWO_STEPS, bit(was));
            const Square front = Square(us == WHITE ? to + 8 : to - 8);
            if (!m.is_promotion() && !m.is_capture() && after.piece_on(front) == make_piece(them, PAWN)) say(EventKind::PAWN_LOCKS, bit(was) | square_bb(front));
            if ((file_of(from) == 0 || file_of(from) == 7) && relative_rank(us, to) >= 3) say(EventKind::ROOK_PAWN_RUNS, bit(was));
            // Taken right away, and we don't take back.
            if (i + 1 < length && line[i + 1].is_capture() && line[i + 1].to() == to && !(i + 2 < length && line[i + 2].is_capture() && line[i + 2].to() == to) && !m.is_capture())
                say(EventKind::PAWN_GIVEN, bit(was));
            const Square king = before.king_square(us);
            if (phase >= 10 && relative_rank(us, king) == 0 && std::abs(file_of(king) - file_of(from)) <= 1 && relative_rank(us, from) <= 2) {
                say(EventKind::SHIELD_MOVES, bit(was));
                if (relative_rank(us, from) == 1 && !m.is_capture() && !(king_attacks(king) & ~before.pieces(us) & ~square_bb(from) & (us == WHITE ? RANK_2_BB : RANK_7_BB)))
                    say(EventKind::LUFT, bit(was));
            }
            // A square that a knight or bishop of theirs could have gone to
            // safely in our half, and now can't.
            if (!m.is_capture() && i < 6) {
                const Scene s(before);
                Bitboard wanted = 0;
                for (Bitboard x = s.side[them].minors; x;) wanted |= s.reach[pop_lsb(x)];
                const Bitboard half = us == WHITE ? RANK_3_BB | RANK_4_BB : RANK_6_BB | RANK_5_BB;
                if (const Bitboard kept = wanted & attacks & ~s.side[us].byPawn & half) say(EventKind::PAWN_KEEPS_OUT, bit(was) | kept);
            }
            continue;
        }
        if (type == KING) {
            if (before.in_check()) say(EventKind::KING_LEAVES_CHECK, bit(was));
            else if (phase >= 10 && m.flag() != KING_CASTLE && m.flag() != QUEEN_CASTLE && !m.is_capture()) say(EventKind::KING_STEPS_ASIDE, bit(was));
            continue;
        }
        // Knights, bishops, rooks and queens.
        if (m.is_capture()) say(victim == PAWN ? EventKind::TAKES_PAWN : EventKind::TAKES_PIECE, bit(was));
        if (moves[was] == 1) {
            if (relative_rank(us, to) < relative_rank(us, from) && !m.is_capture()) say(EventKind::STEPS_BACK, bit(was));
            if ((we.hanging & bit(was)) && i < 4 && !(i + 1 < length && line[i + 1].to() == to)) say(EventKind::RUNS_FROM_ATTACK, bit(was));
        }
        const Bitboard fresh = attacks & ~attacked & after.pieces(them);
        if (type != QUEEN && (fresh & after.pieces(them, QUEEN))) say(EventKind::HITS_QUEEN, bit(was));
        for (Bitboard x = fresh & ~after.pieces(them, PAWN) & ~after.pieces(them, KING); x;)
            if (!after.is_attacked(pop_lsb(x), them)) { say(EventKind::HITS_LOOSE, bit(was)); break; }
        if (type != KNIGHT)
            for (Bitboard x = after.pinned_pieces(them) & ~before.pinned_pieces(them) & attacks; x;) { pop_lsb(x); say(EventKind::PINS, bit(was)); }
        if (before.in_check() && !m.is_capture()) say(EventKind::BLOCKS_CHECK, bit(was));
        const Bitboard zone = king_attacks(after.king_square(us)) | square_bb(after.king_square(us));
        if (phase >= 10 && !m.is_capture() && (attacks & zone) && !(attacked & zone) && after.is_attacked(after.king_square(us), them) + many(they.attacks & we.zone) >= 2) say(EventKind::DEFENDS_KING, bit(was));
        for (Bitboard g = attacks & after.pieces(us) & ~attacked & ~after.pieces(us, KING); g;) {
            const Square x = pop_lsb(g);
            if (before.is_attacked(x, them) && after.piece_on(x) == before.piece_on(x) && !before.is_attacked(x, us)) { say(EventKind::GUARDS_ATTACKED, bit(was) | bit(x)); break; }
        }
        if (type == ROOK || type == QUEEN) {
            const Bitboard file = file_bb(file_of(to));
            if (file_of(from) != file_of(to) && (passed_pawns(after, us) & file & ahead_of(us, to))) say(EventKind::BACKS_PASSER, bit(was));
            if (type == ROOK && relative_rank(us, from) <= 1 && relative_rank(us, to) >= 2 && relative_rank(us, to) <= 4 && !m.is_capture()) say(EventKind::ROOK_LIFT, bit(was));
        }
        if (type != KNIGHT) {
            // Behind or in front of another one that moves along the same line.
            const Bitboard diagonal = after.pieces(us, BISHOP) | after.pieces(us, QUEEN), straight = after.pieces(us, ROOK) | after.pieces(us, QUEEN);
            const Bitboard mates = ((type != ROOK ? bishop_attacks(to, after.occupied()) & diagonal : 0)
                | (type != BISHOP ? rook_attacks(to, after.occupied()) & file_bb(file_of(to)) & straight : 0));
            if (mates & ~attacked) say(EventKind::LINES_UP, bit(was));
        }
        if (type == KNIGHT && (here & (FILE_A_BB | FILE_H_BB))) say(EventKind::TO_EDGE, bit(was));
        if (type == BISHOP && relative_rank(us, to) == 1 && (file_of(to) == 1 || file_of(to) == 6)) say(EventKind::FIANCHETTO, bit(was));
        if (relative_rank(us, was) <= 3 && relative_rank(us, to) >= 4 && !m.is_capture()) say(EventKind::INTO_THEIR_HALF, bit(was));
    }

    // Trades: one of ours for one of theirs of the same worth, in moves that follow each other.
    for (int i = 0; i + 1 < length; ++i) {
        if (!line[i].is_capture() || !line[i + 1].is_capture() || t.victim[i] == NO_SQUARE || t.victim[i + 1] == NO_SQUARE) continue;
        const PieceType a = type_of(start.piece_on(t.victim[i])), b = type_of(start.piece_on(t.victim[i + 1]));
        if (a == PAWN || VALUE[a] != VALUE[b]) continue;
        const bool weTook = t.at[i].side_to_move() == us;
        const Square ours = weTook ? t.victim[i + 1] : t.victim[i], theirs = weTook ? t.victim[i] : t.victim[i + 1];
        say(EventKind::TRADED_EQUAL, bit(ours) | bit(theirs));
        const PieceType o = type_of(start.piece_on(ours)), e = type_of(start.piece_on(theirs));
        say_all(EventKind::BISHOP_FOR_KNIGHT, o == BISHOP && e == KNIGHT);
        say_all(EventKind::KNIGHT_FOR_BISHOP, o == KNIGHT && e == BISHOP);
        if (o == BISHOP && many(we.pawns & (DARK >> ours & 1 ? DARK : ~DARK)) >= 4) say(EventKind::TRADES_BAD_BISHOP, bit(ours));
    }

    // What changed between the start and the end.
    for (int i = 0; i < 64; ++i) {
        const Square s = Square(i);
        const Piece p = start.piece_on(s);
        if (p == NO_PIECE) continue;
        const bool ours = color_of(p) == us;
        const PieceType type = type_of(p);
        if (stands(s)) {
            if (many(end.attackers_to(s) & end.pieces(us)) > many(start.attackers_to(s) & start.pieces(us))) say(ours ? EventKind::GUARDED_MORE : EventKind::ATTACKED_MORE, bit(s));
            if (ours && type != PAWN && type != KING && length >= 8 && !(movedOurs & bit(s))) say(EventKind::STAYS, bit(s));
            if (!ours && type != PAWN && type != KING && first.room[s] >= last.room[s] + 3) say(EventKind::SHUT_IN, bit(s));
        }
        if (ours && ((we.pinnedToKing | we.pinnedToQueen) & bit(s)) && type != PAWN && t.at.size() > 4) {
            const Scene later(t.at[4]);
            const Square now = [&] { for (int q = 0; q < 64; ++q) if (t.came[q] == s) return Square(q); return NO_SQUARE; }();
            if (now != NO_SQUARE && !((later.side[us].pinnedToKing | later.side[us].pinnedToQueen) & bit(s))) say(EventKind::UNPINNED, bit(s));
        }
    }
    for (int q = 0; q < 64; ++q) {
        const Square s = t.came[q];
        if (s == NO_SQUARE || s == q || color_of(start.piece_on(s)) != us) continue;
        const PieceType type = type_of(start.piece_on(s));
        if (type == PAWN) continue;
        if (type == KING) {
            auto off = [](Square x) { return std::max(std::abs(2 * file_of(x) - 7), std::abs(2 * rank_of(x) - 7)); };
            if (phase <= 10 && off(Square(q)) < off(s)) say(EventKind::KING_TO_CENTER, bit(s));
        } else if (moves[s] >= 2 && last.room[q] >= first.room[s] + 2) say(EventKind::REROUTED, bit(s));
    }
    for (Bitboard p = they.passed; p;) { const Square s = pop_lsb(p); if (where[int(EventKind::TAKEN)] & bit(s)) say(EventKind::PASSER_WON, bit(s)); }
    if (phase >= 10) {
        const Bitboard shield = they.pawns & (they.zone | (them == WHITE ? shift(they.zone, NORTH) : shift(they.zone, SOUTH)));
        if (file_of(start.king_square(them)) != 3 && file_of(start.king_square(them)) != 4) say(EventKind::SHIELD_BROKEN, shield & where[int(EventKind::TAKEN)]);
    }

    // Files and squares.
    say(EventKind::OPENS_FILE, last.open & ~first.open);
    say(EventKind::HALF_OPENS_FILE, weEnd.halfOpen & ~we.halfOpen & ~first.open);
    for (int f = 0; f < 8; ++f) {
        const Bitboard file = file_bb(f);
        auto held = [&](const Scene& s) { return (s.open & file) && (s.side[us].heavy & file) && !(s.side[them].heavy & file); };
        if (held(last) && !held(first)) say(EventKind::TAKES_FILE_OVER, file);
        const Bitboard way = file & (us == WHITE ? RANK_1_BB | RANK_2_BB : RANK_8_BB | RANK_7_BB);
        Bitboard in = 0, inEnd = 0;
        for (Bitboard h = they.heavy; h;) in |= first.reach[pop_lsb(h)];
        for (Bitboard h = theyEnd.heavy; h;) inEnd |= last.reach[pop_lsb(h)];
        say(EventKind::ENTRY_CLOSED, theyEnd.heavy ? way & in & ~inEnd & ~end.pieces(us) : 0);
    }
    for (Bitboard h = we.holes & CENTER_FILES & ~start.occupied(); h;) {
        const Square s = pop_lsb(h);
        if (many(end.attackers_to(s) & end.pieces(us)) > many(start.attackers_to(s) & start.pieces(us)) && end.is_attacked(s, them)) say(EventKind::COVERS_OWN_HOLE, bit(s));
    }
    for (Square s : {Square(27), Square(28), Square(35), Square(36)}) {
        auto grip = [&](const Board& b) { return many(b.attackers_to(s) & b.pieces(us)) - many(b.attackers_to(s) & b.pieces(them)); };
        if (grip(end) >= grip(start) + 1 && grip(end) > 0) say(EventKind::CENTER_GRIP, bit(s));
    }

    // The position as a whole.
    say_all(EventKind::TO_ENDGAME, phase > 8 && end.game_phase() <= 8);
    say_all(EventKind::TO_PAWN_ENDGAME, phase > 0 && end.game_phase() == 0);
    say_all(EventKind::OPENS_UP, many(last.open) >= many(first.open) + 8);
    auto locked = [](const Scene& s) { return many(s.side[WHITE].pawns & CENTER_FILES & shift(s.side[BLACK].pawns, SOUTH)); };
    say_all(EventKind::LOCKS_CENTER, locked(last) > locked(first));
    auto tension = [](const Board& b) { return pawn_attacks_of(b, WHITE) & b.pieces(BLACK, PAWN); };
    if (tension(start) && t.at.size() > 4) {
        say_all(EventKind::KEEPS_TENSION, tension(t.at[4]) & tension(start));
        say_all(EventKind::ENDS_TENSION, !tension(t.at[4]));
    }
    say_all(EventKind::KEEPS_QUEENS, we.count[QUEEN] && they.count[QUEEN] && weEnd.count[QUEEN] && theyEnd.count[QUEEN] && length >= 10);
    auto space = [](const Scene& s, Color c) { int n = 0; for (Bitboard p = s.side[c].pieces; p;) n += s.room[pop_lsb(p)]; return n; };
    const bool same = many(we.pieces) == many(weEnd.pieces) && many(they.pieces) == many(theyEnd.pieces);
    say_all(EventKind::MORE_ROOM, same && space(last, us) >= space(first, us) + 8);
    say_all(EventKind::LESS_ROOM_FOR_THEM, same && space(last, them) <= space(first, them) - 6);
    const int early = wing[0] + wing[1] + wing[2];
    say_all(EventKind::PLAYS_QUEENSIDE, early >= 3 && wing[0] >= 3);
    say_all(EventKind::PLAYS_CENTER, early >= 3 && wing[1] >= 3);
    say_all(EventKind::PLAYS_KINGSIDE, early >= 3 && wing[2] >= 3);
    say_all(EventKind::QUIET_PLAY, length >= 8 && captures == 0);
    say_all(EventKind::FORCING_PLAY, early >= 3 && forcing >= 3);
    say_all(EventKind::PLAYS_IN_OWN_HALF, early >= 3 && ownHalf >= 3 && phase >= 8);
    const int won = (weEnd.material - theyEnd.material) - (we.material - they.material);
    say_all(EventKind::WINS_PAWN, won >= 100 && won < 200);
    say_all(EventKind::WINS_PIECE, won >= 200);
    say_all(EventKind::GIVES_MATERIAL, won <= -100);
    if (end.in_check() && end.side_to_move() == them) {
        // No way out: every square around the king is covered, and it's the end of the line.
        MoveList replies;
        generate_legal_moves(end, replies);
        say_all(EventKind::MATES, replies.size() == 0);
    }
    say_all(EventKind::REPEATS, end.repetitions() >= 1);

    for (int k = 0; k < EVENT_NB; ++k) if (any[k]) events.push_back({EventKind(k), where[k]});
    return events;
}
