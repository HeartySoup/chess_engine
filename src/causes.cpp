#include "causes.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

#include "squares.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};  // by PieceType, as in plan.cpp
constexpr Bitboard ALL = ~Bitboard{0};
constexpr Bitboard DARK = 0xAA55AA55AA55AA55ULL;
constexpr Bitboard MIDDLE_FILES = (FILE_A_BB << 2) | (FILE_A_BB << 3) | (FILE_A_BB << 4) | (FILE_A_BB << 5);
constexpr Bitboard QUEENSIDE = FILE_A_BB | FILE_A_BB << 1 | FILE_A_BB << 2, KINGSIDE = FILE_A_BB << 5 | FILE_A_BB << 6 | FILE_A_BB << 7;
constexpr Bitboard EDGE = FILE_A_BB | FILE_H_BB;

int many(Bitboard b) { return std::popcount(b); }
Bitboard yes(bool b) { return b ? ALL : 0; }
// The rank that is c's first, second ... (0 to 7).
Bitboard rank_for(Color c, int r) { return RANK_1_BB << (8 * (c == WHITE ? r : 7 - r)); }
Bitboard ranks_for(Color c, int first, int last) {
    Bitboard b = 0;
    for (int r = first; r <= last; ++r) b |= rank_for(c, r);
    return b;
}
Bitboard forward(Color c, Bitboard b) { return c == WHITE ? shift(b, NORTH) : shift(b, SOUTH); }
Bitboard files_of(Bitboard b) {
    for (int k : {8, 16, 32}) b |= b << k;
    for (int k : {8, 16, 32}) b |= b >> k;
    return b;
}
Bitboard files_beside(Bitboard files) { return shift(files, EAST) | shift(files, WEST); }
int distance(Square a, Square b) { return std::max(std::abs(file_of(a) - file_of(b)), std::abs(rank_of(a) - rank_of(b))); }

// The squares out of `from` for which `fits` holds.
template <class F>
Bitboard those(Bitboard from, F fits) {
    Bitboard found = 0;
    while (from) {
        const Square s = pop_lsb(from);
        if (fits(s)) found |= square_bb(s);
    }
    return found;
}

}  // namespace

Scene::Scene(const Board& board) : b(board), us(board.side_to_move()), phase(board.game_phase()), occupied(board.occupied()) {
    for (int f = 0; f < 8; ++f)
        if (!(b.pieces(PAWN) & file_bb(f))) open |= file_bb(f);
    for (Color c : {WHITE, BLACK}) {
        Side& s = side[c];
        s.all = b.pieces(c);
        s.pawns = b.pieces(c, PAWN);
        s.minors = b.pieces(c, KNIGHT) | b.pieces(c, BISHOP);
        s.heavy = b.pieces(c, ROOK) | b.pieces(c, QUEEN);
        s.pieces = s.minors | s.heavy;
        s.king = b.king_square(c);
        s.zone = king_attacks(s.king) | square_bb(s.king);
        s.byPawn = pawn_attacks_of(b, c);
        Bitboard byType[PIECE_TYPE_NB] = {};
        for (Bitboard p = s.all; p;) {
            const Square sq = pop_lsb(p);
            const PieceType t = type_of(b.piece_on(sq));
            from[sq] = piece_attacks(b.piece_on(sq), sq, occupied);
            s.twice |= s.attacks & from[sq];
            s.attacks |= from[sq];
            byType[t] |= from[sq];
            ++s.count[t];
            if (t != KING) s.material += VALUE[t];
        }
        // A knight and a bishop are worth the same here.
        s.lesser[KNIGHT] = s.lesser[BISHOP] = byType[PAWN];
        s.lesser[ROOK] = byType[PAWN] | byType[KNIGHT] | byType[BISHOP];
        s.lesser[QUEEN] = s.lesser[ROOK] | byType[ROOK];
        s.lesser[KING] = s.attacks;
        s.holes = ::holes(b, c);
        s.unguarded = never_guarded(b, c);
        s.weak = weak_pawns(b, c);
        s.passed = passed_pawns(b, c);
        s.isolated = those(s.pawns, [&](Square p) { return is_isolated(b, c, p); });
        s.backward = those(s.pawns, [&](Square p) { return is_backward(b, c, p); });
        s.doubled = those(s.pawns, [&](Square p) { return many(s.pawns & file_bb(file_of(p))) > 1; });
        s.halfOpen = files_of(b.pieces(opposite(c), PAWN)) & ~files_of(s.pawns);
    }
    for (Color c : {WHITE, BLACK}) {
        Side& s = side[c];
        const Side& e = side[opposite(c)];
        for (Bitboard p = s.all; p;) {
            const Square sq = pop_lsb(p);
            const PieceType t = type_of(b.piece_on(sq));
            const Bitboard here = square_bb(sq);
            room[sq] = many(from[sq] & ~s.all & ~e.byPawn);
            if (t == PAWN) {
                // One step, or two, to where it attacks an enemy pawn.
                const Bitboard one = forward(c, here) & ~occupied;
                const Bitboard to = one | (forward(c, one & rank_for(c, 2)) & ~occupied);
                reach[sq] = to;
                for (Bitboard q = to; q;) {
                    const Bitboard struck = pawn_attacks(c, pop_lsb(q)) & e.pawns & ~pawn_attacks(c, sq);
                    if (struck) { s.levers |= here; s.hit |= struck; }
                }
            } else {
                // Nothing worth less attacks it there, and it's either not
                // attacked at all or protected by another piece.
                reach[sq] = from[sq] & ~s.all & ~e.lesser[t] & (~e.attacks | (t == KING ? 0 : s.twice | s.byPawn));
            }
            if (t == KING) continue;
            const int attackers = many(b.attackers_to(sq) & e.all), guards = many(b.attackers_to(sq) & s.all);
            if (!guards) s.loose |= here;
            if (attackers && (!guards || (t != PAWN && e.lesser[t] & here))) s.hanging |= here;
            if (attackers > guards) s.outnumbered |= here;
        }
        // Lines: what stands behind the first piece that a bishop, rook or
        // queen meets.
        for (Bitboard sliders = e.all & ~e.minors & ~e.pawns & ~square_bb(e.king) | b.pieces(opposite(c), BISHOP); sliders;) {
            const Square from_ = pop_lsb(sliders);
            const Piece slider = b.piece_on(from_);
            const Bitboard near = from[from_];
            for (Bitboard blockers = near & occupied; blockers;) {
                const Square front = pop_lsb(blockers);
                const Bitboard behind = piece_attacks(slider, from_, occupied ^ square_bb(front)) & ~near & occupied & line_bb(from_, front);
                if (!behind) continue;
                const Square back = lsb(behind);
                const PieceType frontType = type_of(b.piece_on(front)), backType = type_of(b.piece_on(back));
                if (color_of(b.piece_on(back)) != c) continue;
                if (color_of(b.piece_on(front)) == c) {
                    if (backType == KING) s.pinnedToKing |= square_bb(front);
                    else if (backType == QUEEN && type_of(slider) != QUEEN && frontType != QUEEN) s.pinnedToQueen |= square_bb(front);
                    if (frontType != PAWN && VALUE[frontType] > VALUE[type_of(slider)] && backType != PAWN && VALUE[frontType] >= VALUE[backType]) s.skewered |= square_bb(front);
                } else if (frontType != KING && (backType == KING || backType == QUEEN || (backType == ROOK && type_of(slider) == BISHOP))) {
                    side[opposite(c)].masks |= square_bb(front);
                }
            }
        }
    }
}

namespace {

using Side = Scene::Side;

// A question about one side: `c` is whose pawns, pieces or king it's about.
using Ask = std::function<Bitboard(const Scene&, Color c)>;

struct List {
    std::vector<Cause> causes;

    // In a text, {Your} and {your} stand for the side asked about, {Their}
    // and {their} for the other one.
    static std::string put(std::string text, bool ours) {
        const std::pair<std::string, std::string> WORDS[] = {
            {"{Your}", ours ? "Your" : "Their"}, {"{your}", ours ? "your" : "their"},
            {"{Their}", ours ? "Their" : "Your"}, {"{their}", ours ? "their" : "your"},
            {"{yours}", ours ? "yours" : "theirs"}, {"{theirs}", ours ? "theirs" : "yours"}};
        for (const auto& [slot, word] : WORDS)
            for (std::size_t at; (at = text.find(slot)) != std::string::npos;) text.replace(at, slot.size(), word);
        return text;
    }
    void both(Unit unit, const std::string& key, const std::string& text, Ask ask) {
        for (const bool ours : {true, false})
            causes.push_back({(ours ? "your." : "their.") + key, put(text, ours), unit,
                              [ask, ours](const Scene& s) { return ask(s, ours ? s.us : opposite(s.us)); }});
    }
    void one(Unit unit, const std::string& key, const std::string& text, std::function<Bitboard(const Scene&)> ask) {
        causes.push_back({key, text, unit, std::move(ask)});
    }
};

const char* const NAME[] = {"pawn", "knight", "bishop", "rook", "queen", "king"};

// --- Each kind of piece --------------------------------------------------
void add_pieces(List& list) {
    // Asked of every knight, bishop, rook and queen, of both sides.
    struct Question {
        const char* key;
        const char* text;  // after "Your knight"
        std::function<bool(const Scene&, Color, Square, PieceType)> holds;
    };
    auto worth_more = [](const Scene& s, Color c, Square at, PieceType than) {
        // An enemy piece there that is worth more, or that nothing protects.
        const Piece p = s.b.piece_on(at);
        if (p == NO_PIECE || color_of(p) == c || type_of(p) == PAWN) return false;
        return VALUE[type_of(p)] > VALUE[than] + 50 || (s.side[opposite(c)].loose & square_bb(at)) != 0;
    };
    auto hits_after = [worth_more](const Scene& s, Color c, Square from, PieceType t, int wanted) {
        for (Bitboard to = s.reach[from]; to;) {
            const Square q = pop_lsb(to);
            int hits = 0;
            for (Bitboard a = piece_attacks(make_piece(c, t), q, s.occupied ^ square_bb(from)) & s.side[opposite(c)].all & ~s.from[from]; a;) hits += worth_more(s, c, pop_lsb(a), t);
            if (hits >= wanted) return true;
        }
        return false;
    };
    // Would it attack one of these from a square it can safely go to?
    auto any_after = [](const Scene& s, Color, Square from, Bitboard aims) {
        if (!aims) return false;
        const Piece p = s.b.piece_on(from);
        for (Bitboard to = s.reach[from]; to;) if (piece_attacks(p, pop_lsb(to), s.occupied ^ square_bb(from)) & aims) return true;
        return false;
    };
    static const int CRAMPED[] = {0, 2, 3, 3, 5}, FREE[] = {0, 6, 9, 10, 16};
    const Question QUESTIONS[] = {
        {"hit_by_pawn", "is attacked by a pawn", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[opposite(c)].byPawn & square_bb(q)); }},
        {"loose", "has nothing protecting it", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].loose & square_bb(q)); }},
        {"hanging", "can be taken for free, or by something worth less", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].hanging & square_bb(q)); }},
        {"attacked", "is attacked", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[opposite(c)].attacks & square_bb(q)); }},
        {"attacked_guarded_once", "is attacked and has only one protector", [](const Scene& s, Color c, Square q, PieceType) {
             return bool(s.side[opposite(c)].attacks & square_bb(q)) && many(s.b.attackers_to(q) & s.side[c].all) == 1; }},
        {"outnumbered", "has more attackers than protectors", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].outnumbered & square_bb(q)); }},
        {"pinned_king", "is pinned to {your} king", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].pinnedToKing & square_bb(q)); }},
        {"pinned_queen", "is pinned to {your} queen", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].pinnedToQueen & square_bb(q)); }},
        {"masks", "can move away and open a line on {their} king, queen or rook", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].masks & square_bb(q)); }},
        {"skewered", "stands in front of another piece on a line of {theirs}", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].skewered & square_bb(q)); }},
        {"cramped", "has few squares to go to", [](const Scene& s, Color, Square q, PieceType t) { return s.room[q] <= CRAMPED[t]; }},
        {"stuck", "has no safe square to go to", [](const Scene& s, Color, Square q, PieceType) { return !s.reach[q]; }},
        {"free", "has many squares to go to", [](const Scene& s, Color, Square q, PieceType t) { return s.room[q] >= FREE[t]; }},
        {"in_enemy_half", "stands in {their} half", [](const Scene&, Color c, Square q, PieceType) { return relative_rank(c, q) >= 4; }},
        {"at_home", "is still on the back rank", [](const Scene&, Color c, Square q, PieceType) { return relative_rank(c, q) == 0; }},
        {"kickable", "can be attacked by a pawn move", [](const Scene& s, Color c, Square q, PieceType) {
             const Color e = opposite(c);
             for (Bitboard p = s.side[e].pawns; p;)
                 for (Bitboard to = s.reach[pop_lsb(p)]; to;)
                     if (pawn_attacks(e, pop_lsb(to)) & square_bb(q)) return true;
             return false; }},
        {"only_guard", "is the only protector of something under attack", [](const Scene& s, Color c, Square q, PieceType) {
             for (Bitboard x = s.from[q] & s.side[c].all & s.side[opposite(c)].attacks; x;)
                 if (many(s.b.attackers_to(pop_lsb(x)) & s.side[c].all) == 1) return true;
             return false; }},
        {"overworked", "is the only protector of two things under attack", [](const Scene& s, Color c, Square q, PieceType) {
             int n = 0;
             for (Bitboard x = s.from[q] & s.side[c].all & s.side[opposite(c)].attacks; x;) n += many(s.b.attackers_to(pop_lsb(x)) & s.side[c].all) == 1;
             return n >= 2; }},
        {"guards_weak_pawn", "has to look after a weak pawn", [](const Scene& s, Color c, Square q, PieceType) {
             return bool(s.from[q] & s.side[c].weak & s.side[opposite(c)].attacks); }},
        {"can_hit", "can go where it attacks something bigger or unprotected", [hits_after](const Scene& s, Color c, Square q, PieceType t) { return hits_after(s, c, q, t, 1); }},
        {"can_fork", "can go where it attacks two such pieces at once", [hits_after](const Scene& s, Color c, Square q, PieceType t) { return hits_after(s, c, q, t, 2); }},
        {"can_check", "can give check safely", [](const Scene& s, Color c, Square q, PieceType t) {
             return bool(s.reach[q] & piece_attacks(make_piece(opposite(c), t), s.side[opposite(c)].king, s.occupied)); }},
        {"near_hole", "can go to a weak square of {theirs} in one move", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.reach[q] & s.side[opposite(c)].holes); }},
        {"near_center_hole", "can go to a weak square of {theirs} in the center in one move", [](const Scene& s, Color c, Square q, PieceType) {
             return bool(s.reach[q] & s.side[opposite(c)].holes & MIDDLE_FILES); }},
        {"can_enter", "can get into {their} last three ranks safely", [](const Scene& s, Color c, Square q, PieceType) {
             return relative_rank(c, q) < 5 && (s.reach[q] & ranks_for(c, 5, 7)); }},
        {"can_hit_weak_pawn", "can go where it attacks a weak pawn", [](const Scene& s, Color c, Square q, PieceType t) {
             if (s.from[q] & s.side[opposite(c)].weak) return false;
             for (Bitboard to = s.reach[q]; to;)
                 if (piece_attacks(make_piece(c, t), pop_lsb(to), s.occupied ^ square_bb(q)) & s.side[opposite(c)].weak) return true;
             return false; }},
        {"hits_weak_pawn", "attacks a weak pawn", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.from[q] & s.side[opposite(c)].weak); }},
        {"can_improve", "can go where it has much more room", [](const Scene& s, Color c, Square q, PieceType t) {
             for (Bitboard to = s.reach[q]; to;)
                 if (many(piece_attacks(make_piece(c, t), pop_lsb(to), s.occupied ^ square_bb(q)) & ~s.side[c].all & ~s.side[opposite(c)].byPawn) >= s.room[q] + 4) return true;
             return false; }},
        {"can_trade", "can be traded for a piece of the same kind", [](const Scene& s, Color c, Square q, PieceType t) { return bool(s.from[q] & s.b.pieces(opposite(c), t)); }},
        {"at_king", "looks at the squares around {their} king", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.from[q] & s.side[opposite(c)].zone); }},
        {"can_join_attack", "can go where it looks at {their} king", [](const Scene& s, Color c, Square q, PieceType t) {
             if (s.from[q] & s.side[opposite(c)].zone) return false;
             for (Bitboard to = s.reach[q]; to;)
                 if (piece_attacks(make_piece(c, t), pop_lsb(to), s.occupied ^ square_bb(q)) & s.side[opposite(c)].zone) return true;
             return false; }},
        {"near_own_king", "stands next to {your} king", [](const Scene& s, Color c, Square q, PieceType) { return bool(s.side[c].zone & square_bb(q)); }},
        {"in_front_of_passer", "stands in front of a passed pawn of {theirs}", [](const Scene& s, Color c, Square q, PieceType) {
             return bool(forward(opposite(c), s.side[opposite(c)].passed) & square_bb(q)); }},
        {"blocks_own_pawn", "blocks one of {your} pawns", [](const Scene& s, Color c, Square q, PieceType) { return bool(forward(c, s.side[c].pawns) & square_bb(q)); }},
        {"on_own_side_hole", "stands on a square that {your} pawns can't guard any more", [](const Scene& s, Color c, Square q, PieceType) {
             return relative_rank(c, q) >= 2 && relative_rank(c, q) <= 4 && (s.side[c].unguarded & square_bb(q)); }},
        {"settled", "stands where no pawn can ever chase it", [](const Scene& s, Color c, Square q, PieceType) {
             return relative_rank(c, q) >= 3 && (s.side[opposite(c)].unguarded & square_bb(q)); }},
        {"laziest", "has the least room of all {your} pieces", [](const Scene& s, Color c, Square q, PieceType) {
             for (Bitboard x = s.side[c].pieces & ~square_bb(q); x;) if (s.room[pop_lsb(x)] <= s.room[q]) return false;
             return true; }},
        // What it could do with one safe move.
        {"can_pile_up", "can add an attacker to something that is only just held", [any_after](const Scene& s, Color c, Square q, PieceType) {
             const Color e = opposite(c);
             const Bitboard held = those(s.side[e].all & ~square_bb(s.side[e].king) & s.side[c].attacks & ~s.from[q], [&](Square x) {
                 return many(s.b.attackers_to(x) & s.side[c].all) == many(s.b.attackers_to(x) & s.side[e].all); });
             return any_after(s, c, q, held); }},
        {"can_hit_pinned", "can attack a pinned piece", [any_after](const Scene& s, Color c, Square q, PieceType) {
             const Side& e = s.side[opposite(c)];
             return any_after(s, c, q, (e.pinnedToKing | e.pinnedToQueen) & e.pieces & ~s.from[q]); }},
        {"hits_pinned", "attacks a pinned piece", [](const Scene& s, Color c, Square q, PieceType) {
             const Side& e = s.side[opposite(c)];
             return bool(s.from[q] & (e.pinnedToKing | e.pinnedToQueen) & e.pieces); }},
        {"can_take_guard", "can take the only protector of something else under attack", [](const Scene& s, Color c, Square q, PieceType t) {
             const Side& e = s.side[opposite(c)];
             for (Bitboard x = s.from[q] & e.pieces; x;) {
                 const Square guard = pop_lsb(x);
                 if (VALUE[type_of(s.b.piece_on(guard))] < VALUE[t]) continue;
                 for (Bitboard held = s.from[guard] & e.all & s.side[c].attacks; held;) if (many(s.b.attackers_to(pop_lsb(held)) & e.all) == 1) return true;
             }
             return false; }},
        {"can_offer_trade", "can go where it offers a trade for a piece of the same kind", [any_after](const Scene& s, Color c, Square q, PieceType t) {
             return !(s.from[q] & s.b.pieces(opposite(c), t)) && any_after(s, c, q, s.b.pieces(opposite(c), t)); }},
        {"can_block_passer", "can go in front of a passed pawn of {theirs}", [](const Scene& s, Color c, Square q, PieceType) {
             return bool(s.reach[q] & forward(opposite(c), s.side[opposite(c)].passed)); }},
        {"can_guard", "can protect something that is attacked too often", [any_after](const Scene& s, Color c, Square q, PieceType) {
             return any_after(s, c, q, s.side[c].outnumbered & ~s.from[q] & ~square_bb(q)); }},
        {"can_take_free", "can take something for free", [](const Scene& s, Color c, Square q, PieceType) {
             const Side& e = s.side[opposite(c)];
             return bool(s.from[q] & e.loose); }},
        {"can_take_up", "can take something worth more", [](const Scene& s, Color c, Square q, PieceType t) {
             for (Bitboard x = s.from[q] & s.side[opposite(c)].pieces; x;) if (VALUE[type_of(s.b.piece_on(pop_lsb(x)))] > VALUE[t]) return true;
             return false; }},
        {"can_take_equal", "can take a protected piece worth as much", [](const Scene& s, Color c, Square q, PieceType t) {
             for (Bitboard x = s.from[q] & s.side[opposite(c)].pieces & ~s.side[opposite(c)].loose; x;) if (VALUE[type_of(s.b.piece_on(pop_lsb(x)))] == VALUE[t]) return true;
             return false; }},
        {"can_hit_queen", "can attack {their} queen by moving", [any_after](const Scene& s, Color c, Square q, PieceType t) {
             return t != QUEEN && any_after(s, c, q, s.b.pieces(opposite(c), QUEEN) & ~s.from[q]); }},
        {"off_side", "is far away from {their} king", [](const Scene& s, Color c, Square q, PieceType) { return s.phase >= 10 && std::abs(file_of(q) - file_of(s.side[opposite(c)].king)) >= 5; }},
        {"far_from_own_king", "is far away from {your} king", [](const Scene& s, Color c, Square q, PieceType) { return distance(q, s.side[c].king) >= 5; }},
        {"in_way_of_rook", "stands in the way of {your} own rook on an open or half-open file", [](const Scene& s, Color c, Square q, PieceType) {
             return bool((s.open | s.side[c].halfOpen) & square_bb(q)) && (rook_attacks(q, s.occupied) & file_bb(file_of(q)) & s.b.pieces(c, ROOK)); }},
    };
    for (const Question& q : QUESTIONS)
        for (PieceType t : {KNIGHT, BISHOP, ROOK, QUEEN}) {
            std::string text = std::string("{Your} ") + NAME[t] + " " + q.text;
            list.both(Unit::PIECE, std::string(q.key) + "." + NAME[t], text,
                      [holds = q.holds, t](const Scene& s, Color c) { return those(s.b.pieces(c, t), [&](Square x) { return holds(s, c, x, t); }); });
        }

    // Questions that only make sense for one kind.
    auto pieces = [&](const char* key, const char* text, Ask ask) { list.both(Unit::PIECE, key, text, std::move(ask)); };
    pieces("rim_knight", "{Your} knight is on the edge of the board", [](const Scene& s, Color c) { return s.b.pieces(c, KNIGHT) & EDGE; });
    pieces("center_knight", "{Your} knight is in the center", [](const Scene& s, Color c) { return s.b.pieces(c, KNIGHT) & MIDDLE_FILES & ranks_for(c, 3, 5); });
    pieces("knight_near_outpost", "{Your} knight can reach an outpost in one move", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, KNIGHT), [&](Square q) { return bool(those(s.reach[q], [&](Square to) { return is_outpost(s.b, c, to); })); }); });
    pieces("knight_two_from_outpost", "{Your} knight can reach an outpost in two moves", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, KNIGHT), [&](Square q) {
            if (is_outpost(s.b, c, q) || those(s.reach[q], [&](Square to) { return is_outpost(s.b, c, to); })) return false;
            Bitboard two = 0;
            for (Bitboard to = s.reach[q]; to;) two |= knight_attacks(pop_lsb(to));
            return bool(those(two & ~s.side[c].all, [&](Square to) { return is_outpost(s.b, c, to); }));
        }); });
    pieces("knight_two_from_hole", "{Your} knight can reach a weak square in the center in two moves", [](const Scene& s, Color c) {
        const Bitboard aim = s.side[opposite(c)].holes & MIDDLE_FILES & ~s.side[c].all;
        return those(s.b.pieces(c, KNIGHT) & ~s.side[opposite(c)].holes, [&](Square q) {
            if (s.reach[q] & aim) return false;
            for (Bitboard to = s.reach[q]; to;) if (knight_attacks(pop_lsb(to)) & aim) return true;
            return false;
        }); });
    pieces("bishop_near_outpost", "{Your} bishop can reach an outpost in one move", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return bool(those(s.reach[q], [&](Square to) { return is_outpost(s.b, c, to); })); }); });
    pieces("bad_bishop", "{Your} bishop has four or more of {your} pawns on its color", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return many(s.side[c].pawns & (DARK >> q & 1 ? DARK : ~DARK)) >= 4; }); });
    pieces("bishop_shut_in", "{Your} bishop is shut in by {your} own fixed pawns", [](const Scene& s, Color c) {
        const Bitboard fixed = s.side[c].pawns & forward(opposite(c), s.occupied);
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return s.room[q] <= 4 && many(s.from[q] & fixed) >= 2; }); });
    pieces("bishop_alone_on_color", "{Your} bishop has no bishop of {theirs} on its color", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return !(s.b.pieces(opposite(c), BISHOP) & (DARK >> q & 1 ? DARK : ~DARK)); }); });
    pieces("bishop_targets", "{Your} bishop has three or more of {their} pawns on its color", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return many(s.side[opposite(c)].pawns & (DARK >> q & 1 ? DARK : ~DARK)) >= 3; }); });
    pieces("fianchetto", "{Your} bishop is on the long diagonal next to {your} king", [](const Scene& s, Color c) {
        return s.b.pieces(c, BISHOP) & s.side[c].zone & rank_for(c, 1) & (FILE_A_BB << 1 | FILE_A_BB << 6); });
    pieces("bishop_guards_holes", "{Your} bishop is the only guard of two or more weak squares around it", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP), [&](Square q) {
            const Bitboard color = DARK >> q & 1 ? DARK : ~DARK;
            return many(s.side[c].holes & color & MIDDLE_FILES) >= 2 && many(s.b.pieces(c, BISHOP) & color) == 1; }); });
    pieces("minor_undeveloped", "{Your} knight or bishop is still on its first square", [](const Scene& s, Color c) {
        return s.phase < 18 ? 0 : (s.b.pieces(c, KNIGHT) & rank_for(c, 0) & (FILE_A_BB << 1 | FILE_A_BB << 6)) | (s.b.pieces(c, BISHOP) & rank_for(c, 0) & (FILE_A_BB << 2 | FILE_A_BB << 5)); });
    pieces("last_undeveloped", "{Your} last knight or bishop is still on its first square", [](const Scene& s, Color c) {
        const Bitboard home = (s.b.pieces(c, KNIGHT) & rank_for(c, 0) & (FILE_A_BB << 1 | FILE_A_BB << 6)) | (s.b.pieces(c, BISHOP) & rank_for(c, 0) & (FILE_A_BB << 2 | FILE_A_BB << 5));
        return many(home) == 1 ? home : 0; });
    pieces("bishop_behind_pawns", "{Your} bishop isn't developed and its own pawns block both ways out", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP) & rank_for(c, 0), [&](Square q) { return !(s.from[q] & ~s.side[c].all); }); });
    pieces("queen_out_early", "{Your} queen is out while most pieces aren't developed yet", [](const Scene& s, Color c) {
        return s.phase >= 20 && many(s.side[c].minors & rank_for(c, 0)) >= 2 ? s.b.pieces(c, QUEEN) & ~ranks_for(c, 0, 1) : 0; });
    // Rooks and files.
    pieces("rook_not_on_open", "{Your} rook is not on an open file, though there is one", [](const Scene& s, Color c) {
        return s.open ? s.b.pieces(c, ROOK) & ~s.open : 0; });
    pieces("rook_can_take_open", "{Your} rook can go to an open file in one move", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK) & ~s.open, [&](Square q) { return bool(s.reach[q] & s.open); }); });
    pieces("rook_can_take_free_open", "{Your} rook can go to an open file that no rook is on yet", [](const Scene& s, Color c) {
        const Bitboard free = s.open & ~files_of(s.b.pieces(ROOK) | s.b.pieces(QUEEN));
        return those(s.b.pieces(c, ROOK) & ~s.open, [&](Square q) { return bool(s.reach[q] & free); }); });
    pieces("rook_can_take_half_open", "{Your} rook can go to a half-open file in one move", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK) & ~s.open & ~s.side[c].halfOpen, [&](Square q) { return bool(s.reach[q] & s.side[c].halfOpen); }); });
    pieces("rook_can_hit_weak_file", "{Your} rook can go to a half-open file with a weak pawn on it", [](const Scene& s, Color c) {
        const Bitboard aim = s.side[c].halfOpen & files_of(s.side[opposite(c)].weak);
        return those(s.b.pieces(c, ROOK) & ~aim, [&](Square q) { return bool(s.reach[q] & aim); }); });
    pieces("rook_can_double", "{Your} rook can join another rook or the queen on an open file", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK), [&](Square q) { return bool(s.reach[q] & s.open & files_of(s.side[c].heavy & ~square_bb(q)) & ~file_bb(file_of(q))); }); });
    pieces("rook_on_open", "{Your} rook is on an open file", [](const Scene& s, Color c) { return s.b.pieces(c, ROOK) & s.open; });
    pieces("rook_on_half_open", "{Your} rook is on a half-open file", [](const Scene& s, Color c) { return s.b.pieces(c, ROOK) & s.side[c].halfOpen; });
    pieces("rook_behind_own_pawn", "{Your} rook is stuck behind {your} own pawn", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK), [&](Square q) { return bool(ahead_of(c, q) & file_bb(file_of(q)) & s.side[c].pawns & ~s.side[c].passed); }); });
    pieces("rook_in_corner", "{Your} rook is still in the corner", [](const Scene& s, Color c) { return s.b.pieces(c, ROOK) & rank_for(c, 0) & EDGE; });
    pieces("rook_seventh", "{Your} rook is on {their} second rank", [](const Scene& s, Color c) { return s.b.pieces(c, ROOK) & rank_for(c, 6); });
    pieces("rook_can_seventh", "{Your} rook can get to {their} second rank safely", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK) & ~rank_for(c, 6), [&](Square q) { return bool(s.reach[q] & rank_for(c, 6)); }); });
    pieces("rook_behind_own_passer", "{Your} rook is behind {your} passed pawn", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK), [&](Square q) { return bool(ahead_of(c, q) & file_bb(file_of(q)) & s.side[c].passed); }); });
    pieces("rook_behind_their_passer", "{Your} rook is behind {their} passed pawn", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK), [&](Square q) { return bool(ahead_of(opposite(c), q) & file_bb(file_of(q)) & s.side[opposite(c)].passed); }); });
    pieces("rook_not_behind_passer", "{Your} rook is not behind a passed pawn, though there is one", [](const Scene& s, Color c) {
        const Bitboard passed = s.side[c].passed | s.side[opposite(c)].passed;
        return passed ? s.b.pieces(c, ROOK) & ~files_of(passed) : 0; });
    pieces("doubled_rooks", "{Your} rooks are doubled on a file", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, ROOK), [&](Square q) { return bool(s.b.pieces(c, ROOK) & file_bb(file_of(q)) & ~square_bb(q)); }); });
}

// --- Pawns ---------------------------------------------------------------
void add_pawns(List& list) {
    auto pawns = [&](const char* key, const char* text, Ask ask) { list.both(Unit::PIECE, key, text, std::move(ask)); };
    pawns("pawn.isolated", "{Your} pawn is isolated", [](const Scene& s, Color c) { return s.side[c].isolated; });
    pawns("pawn.backward", "{Your} pawn is backward", [](const Scene& s, Color c) { return s.side[c].backward; });
    pawns("pawn.doubled", "{Your} pawn is doubled", [](const Scene& s, Color c) { return s.side[c].doubled; });
    pawns("pawn.doubled_isolated", "{Your} pawn is doubled and isolated", [](const Scene& s, Color c) { return s.side[c].doubled & s.side[c].isolated; });
    pawns("pawn.weak", "{Your} pawn is weak, on a file where rooks can attack it", [](const Scene& s, Color c) { return s.side[c].weak; });
    pawns("pawn.weak_attacked", "{Your} weak pawn is under attack", [](const Scene& s, Color c) { return s.side[c].weak & s.side[opposite(c)].attacks; });
    pawns("pawn.weak_guarded_once", "{Your} weak pawn has at most one protector", [](const Scene& s, Color c) { return s.side[c].weak & ~s.side[c].twice; });
    pawns("pawn.weak_advanced", "{Your} weak pawn has gone past the middle", [](const Scene& s, Color c) { return s.side[c].weak & ranks_for(c, 4, 6); });
    pawns("pawn.weak_heavy_file", "{Your} weak pawn has a rook or queen of {theirs} on its file", [](const Scene& s, Color c) { return s.side[c].weak & files_of(s.side[opposite(c)].heavy); });
    pawns("pawn.isolated_center", "{Your} d-pawn is isolated", [](const Scene& s, Color c) { return s.side[c].isolated & (FILE_A_BB << 3); });
    pawns("pawn.hanging_pair", "{Your} c- and d-pawns stand alone side by side", [](const Scene& s, Color c) {
        const Bitboard p = s.side[c].pawns, cd = FILE_A_BB << 2 | FILE_A_BB << 3;
        return (p & FILE_A_BB << 2) && (p & FILE_A_BB << 3) && !(p & (FILE_A_BB << 1 | FILE_A_BB << 4)) ? p & cd : 0; });
    pawns("pawn.loose", "{Your} pawn has nothing protecting it", [](const Scene& s, Color c) { return s.side[c].loose & s.side[c].pawns; });
    pawns("pawn.hanging", "{Your} pawn is attacked and nothing protects it", [](const Scene& s, Color c) { return s.side[c].hanging & s.side[c].pawns; });
    pawns("pawn.outnumbered", "{Your} pawn has more attackers than protectors", [](const Scene& s, Color c) { return s.side[c].outnumbered & s.side[c].pawns; });
    pawns("pawn.just_held", "{Your} pawn has as many attackers as protectors", [](const Scene& s, Color c) {
        return those(s.side[c].pawns & s.side[opposite(c)].attacks, [&](Square q) { return many(s.b.attackers_to(q) & s.side[c].all) == many(s.b.attackers_to(q) & s.side[opposite(c)].all); }); });
    pawns("pawn.pinned", "{Your} pawn is pinned to {your} king", [](const Scene& s, Color c) { return s.side[c].pinnedToKing & s.side[c].pawns; });
    pawns("pawn.masks", "{Your} pawn can move and open a line on {their} king, queen or rook", [](const Scene& s, Color c) { return s.side[c].masks & s.side[c].pawns; });
    pawns("pawn.fixed", "{Your} pawn is blocked by a pawn of {theirs}", [](const Scene& s, Color c) { return s.side[c].pawns & forward(opposite(c), s.side[opposite(c)].pawns); });
    pawns("pawn.blocked_by_piece", "{Your} pawn is blocked by a piece of {theirs}", [](const Scene& s, Color c) { return s.side[c].pawns & forward(opposite(c), s.side[opposite(c)].pieces); });
    pawns("pawn.chain_base", "{Your} pawn holds up a chain of pawns", [](const Scene& s, Color c) {
        return those(s.side[c].pawns & ~s.side[c].byPawn, [&](Square q) { return bool(pawn_attacks(c, q) & s.side[c].pawns); }); });
    pawns("pawn.chain_head", "{Your} pawn is at the front of a chain of pawns", [](const Scene& s, Color c) {
        return those(s.side[c].pawns & s.side[c].byPawn, [&](Square q) { return !(pawn_attacks(c, q) & s.side[c].pawns); }); });
    pawns("pawn.advanced", "{Your} pawn has gone past the middle", [](const Scene& s, Color c) { return s.side[c].pawns & ranks_for(c, 4, 6); });
    pawns("pawn.advanced_alone", "{Your} pawn has gone past the middle and no pawn protects it", [](const Scene& s, Color c) { return s.side[c].pawns & ranks_for(c, 4, 6) & ~s.side[c].byPawn; });
    pawns("pawn.lever", "{Your} pawn can move up and challenge a pawn of {theirs}", [](const Scene& s, Color c) { return s.side[c].levers; });
    pawns("pawn.safe_lever", "{Your} pawn can challenge a pawn of {theirs} from a protected square", [](const Scene& s, Color c) {
        const Side& e = s.side[opposite(c)];
        return those(s.side[c].levers, [&](Square q) {
            for (Bitboard to = s.reach[q] & (s.side[c].attacks | ~e.attacks) & ~(e.byPawn & ~s.side[c].byPawn); to;) if (pawn_attacks(c, pop_lsb(to)) & e.pawns) return true;
            return false; }); });
    pawns("pawn.lever_center", "{Your} pawn can challenge a pawn of {theirs} in the center", [](const Scene& s, Color c) {
        return those(s.side[c].levers, [&](Square q) {
            for (Bitboard to = s.reach[q]; to;) if (pawn_attacks(c, pop_lsb(to)) & s.side[opposite(c)].pawns & (FILE_A_BB << 3 | FILE_A_BB << 4)) return true;
            return false; }); });
    pawns("pawn.lever_at_base", "{Your} pawn can challenge the pawn that holds up {their} chain", [](const Scene& s, Color c) {
        const Side& e = s.side[opposite(c)];
        const Bitboard base = those(e.pawns & ~e.byPawn, [&](Square q) { return bool(pawn_attacks(opposite(c), q) & e.pawns); });
        return those(s.side[c].levers, [&](Square q) {
            for (Bitboard to = s.reach[q]; to;) if (pawn_attacks(c, pop_lsb(to)) & base) return true;
            return false; }); });
    pawns("pawn.lever_at_king", "{Your} pawn can challenge a pawn in front of {their} king", [](const Scene& s, Color c) {
        const Side& e = s.side[opposite(c)];
        return those(s.side[c].levers, [&](Square q) {
            for (Bitboard to = s.reach[q]; to;) if (pawn_attacks(c, pop_lsb(to)) & e.pawns & (e.zone | forward(opposite(c), e.zone))) return true;
            return false; }); });
    pawns("pawn.challenged", "{Your} pawn can be challenged by a pawn move", [](const Scene& s, Color c) { return s.side[opposite(c)].hit; });
    pawns("pawn.tension", "{Your} pawn and a pawn of {theirs} can take each other", [](const Scene& s, Color c) { return s.side[c].pawns & s.side[opposite(c)].byPawn; });
    pawns("pawn.can_take_pawn", "{Your} pawn can take a pawn", [](const Scene& s, Color c) { return those(s.side[c].pawns, [&](Square q) { return bool(pawn_attacks(c, q) & s.side[opposite(c)].pawns); }); });
    pawns("pawn.can_kick", "{Your} pawn can attack a piece by moving up", [](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square q) {
            for (Bitboard to = s.reach[q] & ~s.side[opposite(c)].byPawn; to;) if (pawn_attacks(c, pop_lsb(to)) & s.side[opposite(c)].pieces & ~pawn_attacks(c, q)) return true;
            return false; }); });
    pawns("pawn.can_fork", "{Your} pawn can attack two pieces by moving up", [](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square q) {
            for (Bitboard to = s.reach[q] & ~s.side[opposite(c)].byPawn; to;) if (many(pawn_attacks(c, pop_lsb(to)) & s.side[opposite(c)].pieces) == 2) return true;
            return false; }); });
    pawns("pawn.opens_bishop", "{Your} pawn is in the way of {your} own bishop", [](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square q) {
            for (Bitboard x = s.b.pieces(c, BISHOP); x;) {
                const Square at = pop_lsb(x);
                if ((s.from[at] & square_bb(q)) && many(bishop_attacks(at, s.occupied ^ square_bb(q)) & ~s.from[at]) >= 3) return true;
            }
            return false; }); });
    pawns("pawn.opens_rook", "{Your} pawn is in the way of {your} own rook", [](const Scene& s, Color c) {
        return those(s.side[c].pawns & ~s.side[c].passed, [&](Square q) { return bool(rook_attacks(q, s.occupied) & file_bb(file_of(q)) & s.b.pieces(c, ROOK) & ~ahead_of(c, q)); }); });
    // Passed pawns, and pawns on their way to become one.
    pawns("pawn.passed", "{Your} pawn is passed", [](const Scene& s, Color c) { return s.side[c].passed; });
    pawns("pawn.passed_guarded", "{Your} passed pawn is protected by a pawn", [](const Scene& s, Color c) { return s.side[c].passed & s.side[c].byPawn; });
    pawns("pawn.passed_far", "{Your} passed pawn is on {their} side of the board", [](const Scene& s, Color c) { return s.side[c].passed & ranks_for(c, 4, 6); });
    pawns("pawn.passed_near_queening", "{Your} passed pawn is two steps or less from queening", [](const Scene& s, Color c) { return s.side[c].passed & ranks_for(c, 5, 6); });
    pawns("pawn.passed_free", "Nothing is in front of {your} passed pawn", [](const Scene& s, Color c) {
        return those(s.side[c].passed, [&](Square q) { return !(ahead_of(c, q) & file_bb(file_of(q)) & s.occupied); }); });
    pawns("pawn.passed_can_step", "{Your} passed pawn can take a step safely", [](const Scene& s, Color c) {
        return s.side[c].passed & forward(opposite(c), ~s.occupied & (~s.side[opposite(c)].attacks | s.side[c].attacks)); });
    pawns("pawn.passed_blocked", "{Your} passed pawn is blocked by a piece", [](const Scene& s, Color c) { return s.side[c].passed & forward(opposite(c), s.side[opposite(c)].all); });
    pawns("pawn.passed_pair", "{Your} passed pawns stand next to each other", [](const Scene& s, Color c) {
        return those(s.side[c].passed, [&](Square q) { return bool(s.side[c].passed & neighbour_files(q)); }); });
    pawns("pawn.passed_outside", "{Your} passed pawn is far away from {their} king", [](const Scene& s, Color c) {
        return those(s.side[c].passed, [&](Square q) { return std::abs(file_of(q) - file_of(s.side[opposite(c)].king)) >= 4; }); });
    pawns("pawn.passed_unstoppable", "{Their} king is too far away to catch {your} passed pawn", [](const Scene& s, Color c) {
        if (s.side[opposite(c)].pieces) return Bitboard{0};
        return those(s.side[c].passed, [&](Square q) {
            const Square goal = Square(file_of(q) + 8 * (c == WHITE ? 7 : 0));
            return distance(s.side[opposite(c)].king, goal) - (s.us != c) > std::min(5, 7 - relative_rank(c, q)); }); });
    pawns("pawn.passed_king_near", "{Your} king is next to {your} passed pawn", [](const Scene& s, Color c) { return s.side[c].passed & s.side[c].zone; });
    pawns("pawn.passed_king_in_way", "{Their} king is in front of {your} passed pawn", [](const Scene& s, Color c) {
        return those(s.side[c].passed, [&](Square q) { return bool(ahead_of(c, q) & (file_bb(file_of(q)) | neighbour_files(q)) & square_bb(s.side[opposite(c)].king)); }); });
    pawns("pawn.candidate", "{Your} pawn can become a passed pawn with help from its neighbours", [](const Scene& s, Color c) {
        const Side& e = s.side[opposite(c)];
        return those(s.side[c].pawns & ~s.side[c].passed & ~files_of(e.pawns), [&](Square q) {
            return many(e.pawns & ahead_of(c, q) & neighbour_files(q)) <= many(s.side[c].pawns & ~ahead_of(c, q) & neighbour_files(q)); }); });
    pawns("pawn.one_guard_from_passed", "Only one pawn of {theirs} stops {your} pawn from being passed", [](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square q) { return many(s.side[opposite(c)].pawns & ahead_of(c, q) & (file_bb(file_of(q)) | neighbour_files(q))) == 1; }); });
    // Pawns around a king.
    pawns("pawn.shield", "{Your} pawn covers {your} king", [](const Scene& s, Color c) { return s.side[c].pawns & (s.side[c].zone | forward(c, s.side[c].zone)); });
    pawns("pawn.shield_moved", "{Your} pawn in front of {your} king has moved up", [](const Scene& s, Color c) {
        return s.side[c].pawns & forward(c, s.side[c].zone) & ~rank_for(c, 1) & files_of(s.side[c].zone); });
    pawns("pawn.f_at_home", "{Your} f-pawn next to {your} king hasn't moved and only the king protects it", [](const Scene& s, Color c) {
        return those(s.side[c].pawns & rank_for(c, 1) & (FILE_A_BB << 5), [&](Square q) { return (s.b.attackers_to(q) & s.side[c].all) == square_bb(s.side[c].king); }); });
    pawns("pawn.facing_king", "{Your} pawn is on the same side as {their} king, and {your} king isn't", [](const Scene& s, Color c) {
        const int k = file_of(s.side[opposite(c)].king);
        if (std::abs(file_of(s.side[c].king) - k) < 3) return Bitboard{0};
        return s.side[c].pawns & (file_bb(k) | file_bb(k - 1) | file_bb(k + 1)); });
    pawns("pawn.rook_pawn_near_king", "{Your} rook pawn can run at {their} king's pawns", [](const Scene& s, Color c) {
        const int k = file_of(s.side[opposite(c)].king);
        return s.side[c].pawns & (k >= 5 ? FILE_H_BB : k <= 2 ? FILE_A_BB : 0); });
    pawns("pawn.center_can_advance", "{Your} center pawn can take two steps' space safely", [](const Scene& s, Color c) {
        return s.side[c].pawns & (FILE_A_BB << 3 | FILE_A_BB << 4) & forward(opposite(c), ~s.occupied & ~s.side[opposite(c)].byPawn) & ranks_for(c, 1, 3); });
    pawns("pawn.majority", "{Your} pawn is part of a majority on its side of the board", [](const Scene& s, Color c) {
        Bitboard m = 0;
        for (Bitboard wing : {QUEENSIDE, KINGSIDE})
            if (many(s.side[c].pawns & wing) > many(s.side[opposite(c)].pawns & wing)) m |= s.side[c].pawns & wing;
        return m; });
    pawns("pawn.minority", "{Your} pawn faces more of {their} pawns on its side of the board", [](const Scene& s, Color c) {
        Bitboard m = 0;
        for (Bitboard wing : {QUEENSIDE, KINGSIDE})
            if (many(s.side[c].pawns & wing) < many(s.side[opposite(c)].pawns & wing)) m |= s.side[c].pawns & wing;
        return m; });
}

// --- Squares -------------------------------------------------------------
void add_squares(List& list) {
    // `c` is whose camp it is: "Your camp has a weak square".
    auto squares = [&](const char* key, const char* text, Ask ask) { list.both(Unit::SQUARE, key, text, std::move(ask)); };
    squares("hole", "{Your} pawns can't guard this square any more", [](const Scene& s, Color c) { return s.side[c].holes; });
    squares("hole.center", "{Your} pawns can't guard this central square any more", [](const Scene& s, Color c) { return s.side[c].holes & MIDDLE_FILES; });
    squares("hole.outpost", "{Your} weak square is protected by a pawn of {theirs}", [](const Scene& s, Color c) { return s.side[c].holes & s.side[opposite(c)].byPawn; });
    squares("hole.no_guard", "{Your} weak square isn't guarded by any piece", [](const Scene& s, Color c) { return s.side[c].holes & ~s.side[c].attacks; });
    squares("hole.no_minor_guard", "No knight or bishop of {yours} guards the weak square", [](const Scene& s, Color c) {
        Bitboard by = 0;
        for (Bitboard m = s.side[c].minors; m;) by |= s.from[pop_lsb(m)];
        return s.side[c].holes & ~by; });
    squares("hole.contested", "Both sides' pieces look at {your} weak square", [](const Scene& s, Color c) { return s.side[c].holes & s.side[c].attacks & s.side[opposite(c)].attacks; });
    squares("hole.outnumbered", "More of {their} pieces than {your} own look at {your} weak square", [](const Scene& s, Color c) {
        return those(s.side[c].holes, [&](Square q) { return many(s.b.attackers_to(q) & s.side[opposite(c)].all) > many(s.b.attackers_to(q) & s.side[c].all); }); });
    squares("hole.knight_there_next", "A knight of {theirs} can go to {your} weak square", [](const Scene& s, Color c) {
        Bitboard by = 0;
        for (Bitboard n = s.b.pieces(opposite(c), KNIGHT); n;) by |= s.reach[pop_lsb(n)];
        return s.side[c].holes & by; });
    squares("hole.bishop_there_next", "A bishop of {theirs} can go to {your} weak square", [](const Scene& s, Color c) {
        Bitboard by = 0;
        for (Bitboard n = s.b.pieces(opposite(c), BISHOP); n;) by |= s.reach[pop_lsb(n)];
        return s.side[c].holes & by; });
    squares("hole.near_king", "{Your} weak square is next to {your} king", [](const Scene& s, Color c) { return s.side[c].holes & (s.side[c].zone | forward(c, s.side[c].zone)); });
    squares("hole.before_weak_pawn", "The square in front of {your} weak pawn can't be guarded by a pawn", [](const Scene& s, Color c) { return forward(c, s.side[c].weak) & s.side[c].unguarded & ~s.side[c].pawns; });
    squares("hole.before_isolated_d", "The square in front of {your} isolated d-pawn", [](const Scene& s, Color c) { return forward(c, s.side[c].isolated & (FILE_A_BB << 3)) & ~s.side[c].all; });
    squares("hole.on_open_file", "{Your} weak square is on an open or half-open file", [](const Scene& s, Color c) { return s.side[c].holes & (s.open | s.side[opposite(c)].halfOpen); });
    squares("hole.bishopless", "{Your} weak square is of the color {your} missing bishop would guard", [](const Scene& s, Color c) {
        Bitboard covered = 0;
        for (Bitboard x = s.b.pieces(c, BISHOP); x;) covered |= DARK >> pop_lsb(x) & 1 ? DARK : ~DARK;
        return s.side[c].holes & ~covered & MIDDLE_FILES; });
    squares("before_passer", "The square in front of {your} passed pawn", [](const Scene& s, Color c) { return forward(c, s.side[c].passed) & ~s.side[c].all; });
    squares("camp.entry", "A rook or queen of {theirs} can get into {your} camp here safely", [](const Scene& s, Color c) {
        Bitboard by = 0;
        for (Bitboard h = s.side[opposite(c)].heavy; h;) by |= s.reach[pop_lsb(h)];
        return by & ranks_for(c, 0, 2); });
    squares("camp.unwatched", "Nothing of {yours} guards this square in {your} camp", [](const Scene& s, Color c) { return ranks_for(c, 0, 2) & ~s.side[c].attacks & ~s.side[c].all; });
    squares("king.unwatched", "Only {your} king guards this square next to it", [](const Scene& s, Color c) {
        return those(king_attacks(s.side[c].king) & ~s.side[c].all, [&](Square q) { return !(s.b.attackers_to(q) & s.side[c].all & ~square_bb(s.side[c].king)); }); });
    squares("king.attacked_next_to", "A piece of {theirs} attacks this square next to {your} king", [](const Scene& s, Color c) { return king_attacks(s.side[c].king) & s.side[opposite(c)].attacks; });
    squares("king.weak_and_attacked", "A piece of {theirs} attacks this square next to {your} king, and only the king guards it", [](const Scene& s, Color c) {
        return those(king_attacks(s.side[c].king) & s.side[opposite(c)].attacks, [&](Square q) { return !(s.b.attackers_to(q) & s.side[c].all & ~square_bb(s.side[c].king)); }); });
    squares("center.held", "{Your} side attacks this central square more often", [](const Scene& s, Color c) {
        return those(MIDDLE_FILES & (RANK_4_BB | RANK_5_BB), [&](Square q) { return many(s.b.attackers_to(q) & s.side[c].all) > many(s.b.attackers_to(q) & s.side[opposite(c)].all); }); });
    squares("fork_square", "A knight of {yours} can fork from here", [](const Scene& s, Color c) {
        Bitboard to = 0;
        const Color e = opposite(c);
        for (Bitboard n = s.b.pieces(c, KNIGHT); n;) to |= s.reach[pop_lsb(n)];
        return those(to, [&](Square q) { return many(knight_attacks(q) & (s.b.pieces(e, KING) | s.b.pieces(e, QUEEN) | s.b.pieces(e, ROOK) | (s.side[e].loose & s.side[e].minors))) >= 2; }); });
}

// --- Files ---------------------------------------------------------------
void add_files(List& list) {
    list.one(Unit::FILE, "file.open", "The file is open", [](const Scene& s) { return s.open; });
    list.one(Unit::FILE, "file.open_empty", "The file is open and no rook or queen is on it", [](const Scene& s) { return s.open & ~files_of(s.b.pieces(ROOK) | s.b.pieces(QUEEN)); });
    list.one(Unit::FILE, "file.only_open", "It's the only open file", [](const Scene& s) { return many(s.open) == 8 ? s.open : 0; });
    auto files = [&](const char* key, const char* text, Ask ask) { list.both(Unit::FILE, key, text, std::move(ask)); };
    files("file.half_open", "The file is half-open for {your} side", [](const Scene& s, Color c) { return s.side[c].halfOpen; });
    files("file.half_open_weak", "The file is half-open for {your} side, with a weak pawn on it", [](const Scene& s, Color c) { return s.side[c].halfOpen & files_of(s.side[opposite(c)].weak); });
    files("file.open_held", "{Your} rook or queen holds the open file", [](const Scene& s, Color c) { return s.open & files_of(s.side[c].heavy) & ~files_of(s.side[opposite(c)].heavy); });
    files("file.open_contested", "Both sides have a rook or queen on the open file, and it's {your} side", [](const Scene& s, Color c) { return c == s.us ? s.open & files_of(s.side[c].heavy) & files_of(s.side[opposite(c)].heavy) : 0; });
    files("file.rook_can_open", "{Your} rook can go to the open file", [](const Scene& s, Color c) {
        Bitboard by = 0;
        for (Bitboard r = s.b.pieces(c, ROOK); r;) { const Square q = pop_lsb(r); by |= files_of(s.reach[q] & ~file_bb(file_of(q))); }
        return by & s.open; });
    files("file.rook_can_half_open", "{Your} rook can go to the half-open file", [](const Scene& s, Color c) {
        Bitboard by = 0;
        for (Bitboard r = s.b.pieces(c, ROOK); r;) { const Square q = pop_lsb(r); by |= files_of(s.reach[q] & ~file_bb(file_of(q))); }
        return by & s.side[c].halfOpen; });
    files("file.to_king", "The open or half-open file leads to {your} king", [](const Scene& s, Color c) { return (s.open | s.side[opposite(c)].halfOpen) & files_of(s.side[c].zone); });
    files("file.entry", "The open file leads to an unguarded square in {your} camp", [](const Scene& s, Color c) { return s.open & files_of(s.open & ranks_for(c, 0, 1) & ~s.side[c].attacks); });
    files("file.lever", "{Your} pawn can open this file by challenging a pawn", [](const Scene& s, Color c) { return files_of(s.side[c].levers); });
    files("file.passer", "{Your} passed pawn is on this file", [](const Scene& s, Color c) { return files_of(s.side[c].passed); });
}

// --- Kings ---------------------------------------------------------------
void add_kings(List& list) {
    auto king = [&](const char* key, const char* text, std::function<bool(const Scene&, Color)> holds) {
        list.both(Unit::BOARD, key, text, [holds](const Scene& s, Color c) { return yes(holds(s, c)); });
    };
    auto rights = [](const Scene& s, Color c) { return s.b.castling_rights() & (c == WHITE ? 3 : 12); };
    auto home = [](const Scene& s, Color c) { return s.side[c].king == (c == WHITE ? 4 : 60); };
    auto shield = [](const Scene& s, Color c) { return many(s.side[c].pawns & (s.side[c].zone | forward(c, s.side[c].zone)) & ahead_of(c, s.side[c].king)); };
    auto attackers = [](const Scene& s, Color c) {
        int n = 0;
        for (Bitboard p = s.side[opposite(c)].pieces; p;) n += (s.from[pop_lsb(p)] & s.side[c].zone) != 0;
        return n;
    };
    king("king.can_castle", "{Your} king hasn't castled yet, but still can", [=](const Scene& s, Color c) { return rights(s, c) != 0; });
    king("king.can_castle_now", "Nothing stands between {your} king and rook: castling is possible soon", [=](const Scene& s, Color c) {
        const int r = c == WHITE ? 0 : 56, have = rights(s, c);
        const bool king_side = (have & (1 | 4)) && !(s.occupied & (Bitboard{0x60} << r)), queen_side = (have & (2 | 8)) && !(s.occupied & (Bitboard{0x0E} << r));
        return king_side || queen_side; });
    king("king.lost_castling", "{Your} king is in the center and can't castle any more", [=](const Scene& s, Color c) {
        return s.phase >= 14 && !rights(s, c) && (square_bb(s.side[c].king) & MIDDLE_FILES & ~(FILE_A_BB << 2) & ranks_for(c, 0, 1)); });
    king("king.center_open", "{Your} king is in the center and a center file is open", [=](const Scene& s, Color c) {
        return home(s, c) && s.phase >= 14 && ((s.open | s.side[opposite(c)].halfOpen) & (FILE_A_BB << 3 | FILE_A_BB << 4)); });
    king("king.center_facing_heavy", "{Your} king in the center faces a rook or queen on its file", [=](const Scene& s, Color c) {
        return s.phase >= 14 && (square_bb(s.side[c].king) & MIDDLE_FILES) && (file_bb(file_of(s.side[c].king)) & s.side[opposite(c)].heavy); });
    king("king.no_shield", "{Your} king has no pawns in front of it", [=](const Scene& s, Color c) { return s.phase >= 10 && shield(s, c) == 0; });
    king("king.thin_shield", "{Your} king has only one pawn in front of it", [=](const Scene& s, Color c) { return s.phase >= 10 && shield(s, c) == 1; });
    king("king.full_shield", "{Your} king has three pawns in front of it", [=](const Scene& s, Color c) { return shield(s, c) >= 3; });
    king("king.open_file", "There's an open file next to {your} king", [](const Scene& s, Color c) { return s.phase >= 10 && (s.open & files_of(s.side[c].zone)); });
    king("king.half_open_file", "There's a half-open file against {your} king", [](const Scene& s, Color c) { return s.phase >= 10 && (s.side[opposite(c)].halfOpen & files_of(s.side[c].zone)); });
    king("king.heavy_file", "A rook or queen stands on a file next to {your} king", [](const Scene& s, Color c) {
        return s.phase >= 10 && ((s.open | s.side[opposite(c)].halfOpen) & files_of(s.side[c].zone) & s.side[opposite(c)].heavy); });
    king("king.open_diagonal", "{Your} king is open to checks on a diagonal", [](const Scene& s, Color c) { return many(bishop_attacks(s.side[c].king, s.occupied)) >= 6; });
    for (const int n : {1, 2, 3, 4})
        king(("king.attackers" + std::to_string(n)).c_str(), (std::to_string(n) + (n == 4 ? " or more" : "") + (n == 1 ? " of {their} pieces looks" : " of {their} pieces look") + " at {your} king").c_str(),
             [=](const Scene& s, Color c) { return s.phase >= 8 && (n == 4 ? attackers(s, c) >= 4 : attackers(s, c) == n); });
    king("king.more_attackers", "More pieces attack {your} king than protect it", [=](const Scene& s, Color c) {
        int guards = 0;
        for (Bitboard p = s.side[c].pieces; p;) guards += (s.from[pop_lsb(p)] & s.side[c].zone) != 0;
        return s.phase >= 8 && attackers(s, c) >= 2 && attackers(s, c) > guards; });
    king("king.few_guards", "At most one piece protects {your} king", [](const Scene& s, Color c) {
        int guards = 0;
        for (Bitboard p = s.side[c].pieces; p;) guards += (s.from[pop_lsb(p)] & s.side[c].zone) != 0;
        return s.phase >= 12 && guards <= 1; });
    king("king.checkable", "{Your} king can be checked safely", [](const Scene& s, Color c) {
        const Color e = opposite(c);
        for (Bitboard p = s.side[e].pieces; p;) {
            const Square q = pop_lsb(p);
            if (s.reach[q] & piece_attacks(make_piece(c, type_of(s.b.piece_on(q))), s.side[c].king, s.occupied)) return true;
        }
        return false; });
    king("king.back_rank", "{Your} king has no way off the back rank", [](const Scene& s, Color c) {
        return relative_rank(c, s.side[c].king) == 0 && s.side[opposite(c)].heavy && !(king_attacks(s.side[c].king) & ranks_for(c, 1, 1) & ~s.side[c].all & ~s.side[opposite(c)].attacks); });
    king("king.back_rank_bare", "{Your} king has no way off the back rank, and no rook guards the rank", [](const Scene& s, Color c) {
        return relative_rank(c, s.side[c].king) == 0 && s.side[opposite(c)].heavy && !(s.b.pieces(c, ROOK) & rank_for(c, 0))
            && !(king_attacks(s.side[c].king) & ranks_for(c, 1, 1) & ~s.side[c].all & ~s.side[opposite(c)].attacks); });
    king("king.in_check", "{Your} king is in check", [](const Scene& s, Color c) { return c == s.us && s.b.in_check(); });
    king("king.kingside", "{Your} king is on the kingside", [](const Scene& s, Color c) { return s.phase >= 14 && file_of(s.side[c].king) >= 6; });
    king("king.queenside", "{Your} king is on the queenside", [](const Scene& s, Color c) { return s.phase >= 14 && file_of(s.side[c].king) <= 2; });
    king("king.less_safe", "{Your} king is less safe than {theirs}", [=](const Scene& s, Color c) {
        return s.phase >= 10 && attackers(s, c) >= attackers(s, opposite(c)) + 1 && shield(s, c) < shield(s, opposite(c)); });
    king("king.no_way_out", "{Your} king has no safe square to go to", [](const Scene& s, Color c) { return s.phase >= 4 && !s.reach[s.side[c].king]; });
    king("king.can_block_passer", "{Your} king can go in front of a passed pawn of {theirs}", [](const Scene& s, Color c) {
        return bool(s.reach[s.side[c].king] & forward(opposite(c), s.side[opposite(c)].passed)); });
    king("king.can_take_pawn", "{Your} king can take a pawn", [](const Scene& s, Color c) { return bool(s.reach[s.side[c].king] & s.side[opposite(c)].pawns); });
    // In the endgame.
    king("king.passive", "{Your} king is still far back in the endgame", [](const Scene& s, Color c) { return s.phase <= 8 && relative_rank(c, s.side[c].king) <= 1; });
    king("king.active", "{Your} king is in the center or beyond in the endgame", [](const Scene& s, Color c) { return s.phase <= 8 && relative_rank(c, s.side[c].king) >= 3; });
    king("king.ahead", "{Your} king is nearer to the center than {theirs} in the endgame", [](const Scene& s, Color c) {
        auto off = [](Square q) { return std::max(std::abs(2 * file_of(q) - 7), std::abs(2 * rank_of(q) - 7)); };
        return s.phase <= 8 && off(s.side[c].king) < off(s.side[opposite(c)].king); });
    king("king.cut_off", "{Your} king is cut off by a rook in the endgame", [](const Scene& s, Color c) {
        if (s.phase > 8) return false;
        for (Bitboard r = s.b.pieces(opposite(c), ROOK); r;) {
            const Square q = pop_lsb(r);
            if (std::abs(file_of(q) - file_of(s.side[c].king)) == 1 || (relative_rank(c, q) == relative_rank(c, s.side[c].king) + 1)) return true;
        }
        return false; });
    king("king.near_pawns", "{Your} king is next to a pawn of {theirs} in the endgame", [](const Scene& s, Color c) { return s.phase <= 10 && (s.side[c].zone & s.side[opposite(c)].pawns); });
    king("king.can_reach_weak", "{Your} king is within three steps of a weak pawn of {theirs}", [](const Scene& s, Color c) {
        return s.phase <= 8 && those(s.side[opposite(c)].weak, [&](Square q) { return distance(q, s.side[c].king) <= 3; }); });
    list.one(Unit::BOARD, "kings.opposite", "The kings have castled on opposite sides", [](const Scene& s) {
        return yes(s.phase >= 14 && std::abs(file_of(s.side[WHITE].king) - file_of(s.side[BLACK].king)) >= 4); });
    list.one(Unit::BOARD, "kings.opposition", "The kings face each other in a pawn endgame", [](const Scene& s) {
        const int f = std::abs(file_of(s.side[WHITE].king) - file_of(s.side[BLACK].king)), r = std::abs(rank_of(s.side[WHITE].king) - rank_of(s.side[BLACK].king));
        return yes(s.phase == 0 && ((f == 0 && r == 2) || (r == 0 && f == 2))); });
}

// --- The whole board -----------------------------------------------------
void add_board(List& list) {
    auto one = [&](const char* key, const char* text, std::function<bool(const Scene&)> holds) {
        list.one(Unit::BOARD, key, text, [holds](const Scene& s) { return yes(holds(s)); });
    };
    auto side = [&](const char* key, const char* text, std::function<bool(const Scene&, Color)> holds) {
        list.both(Unit::BOARD, key, text, [holds](const Scene& s, Color c) { return yes(holds(s, c)); });
    };
    auto count = [](const Scene& s, PieceType t) { return s.side[WHITE].count[t] + s.side[BLACK].count[t]; };
    auto lead = [](const Scene& s, Color c) { return s.side[c].material - s.side[opposite(c)].material; };

    // Material.
    side("material.pawn_up", "{Your} side is a pawn ahead", [=](const Scene& s, Color c) { return lead(s, c) == 100; });
    side("material.pawns_up", "{Your} side is two pawns ahead", [=](const Scene& s, Color c) { return lead(s, c) == 200 && s.side[c].count[PAWN] >= s.side[opposite(c)].count[PAWN] + 2; });
    side("material.exchange_up", "{Your} side has a rook for a knight or bishop", [](const Scene& s, Color c) {
        const Side &a = s.side[c], &e = s.side[opposite(c)];
        return a.count[ROOK] == e.count[ROOK] + 1 && many(a.minors) == many(e.minors) - 1; });
    side("material.piece_up", "{Your} side is a piece ahead", [](const Scene& s, Color c) {
        const Side &a = s.side[c], &e = s.side[opposite(c)];
        return many(a.minors) == many(e.minors) + 1 && a.count[ROOK] == e.count[ROOK] && a.count[QUEEN] == e.count[QUEEN]; });
    side("material.piece_for_pawns", "{Your} side has a piece for some pawns", [](const Scene& s, Color c) {
        const Side &a = s.side[c], &e = s.side[opposite(c)];
        return many(a.minors) == many(e.minors) + 1 && a.count[ROOK] == e.count[ROOK] && e.count[PAWN] >= a.count[PAWN] + 2; });
    side("material.bishop_pair", "Only {your} side has two bishops", [](const Scene& s, Color c) { return s.side[c].count[BISHOP] >= 2 && s.side[opposite(c)].count[BISHOP] < 2; });
    side("material.knight_for_bishop", "{Your} side has a knight against a bishop", [](const Scene& s, Color c) {
        const Side &a = s.side[c], &e = s.side[opposite(c)];
        return many(a.minors) == 1 && many(e.minors) == 1 && a.count[KNIGHT] && e.count[BISHOP]; });
    side("material.more_pawns_queenside", "{Your} side has more pawns on the queenside", [](const Scene& s, Color c) { return many(s.side[c].pawns & QUEENSIDE) > many(s.side[opposite(c)].pawns & QUEENSIDE); });
    side("material.more_pawns_kingside", "{Your} side has more pawns on the kingside", [](const Scene& s, Color c) { return many(s.side[c].pawns & KINGSIDE) > many(s.side[opposite(c)].pawns & KINGSIDE); });
    side("material.more_pawns_center", "{Your} side has more pawns in the center", [](const Scene& s, Color c) {
        const Bitboard de = FILE_A_BB << 3 | FILE_A_BB << 4;
        return many(s.side[c].pawns & de) > many(s.side[opposite(c)].pawns & de); });
    one("material.even", "Material is even", [=](const Scene& s) { return lead(s, WHITE) == 0; });
    one("material.opposite_bishops", "Each side has one bishop, on opposite colors", [](const Scene& s) {
        const Bitboard w = s.b.pieces(WHITE, BISHOP), k = s.b.pieces(BLACK, BISHOP);
        return many(w) == 1 && many(k) == 1 && !(w & DARK) != !(k & DARK); });
    one("material.same_bishops", "Each side has one bishop, on the same color", [](const Scene& s) {
        const Bitboard w = s.b.pieces(WHITE, BISHOP), k = s.b.pieces(BLACK, BISHOP);
        return many(w) == 1 && many(k) == 1 && !(w & DARK) == !(k & DARK); });
    one("type.queens_on", "Both queens are on the board", [](const Scene& s) { return s.side[WHITE].count[QUEEN] && s.side[BLACK].count[QUEEN]; });
    one("type.queens_off", "The queens are gone but many pieces are left", [=](const Scene& s) { return !count(s, QUEEN) && s.phase >= 10; });
    one("type.pawn_endgame", "Only kings and pawns are left", [](const Scene& s) { return s.phase == 0; });
    one("type.rook_endgame", "Only rooks and pawns are left", [=](const Scene& s) { return count(s, ROOK) && !count(s, QUEEN) && !count(s, KNIGHT) && !count(s, BISHOP); });
    one("type.minor_endgame", "Only knights, bishops and pawns are left", [=](const Scene& s) { return !count(s, ROOK) && !count(s, QUEEN) && s.phase > 0; });
    one("type.queen_endgame", "Only queens and pawns are left", [=](const Scene& s) { return count(s, QUEEN) && !count(s, ROOK) && !count(s, KNIGHT) && !count(s, BISHOP); });
    one("type.heavy_only", "Only queens, rooks and pawns are left", [=](const Scene& s) { return count(s, QUEEN) && count(s, ROOK) && !count(s, KNIGHT) && !count(s, BISHOP); });
    one("type.endgame", "Few pieces are left", [](const Scene& s) { return s.phase <= 8; });
    one("type.opening", "Most pieces are still on the board", [](const Scene& s) { return s.phase >= 20; });
    // The pawn structure as a whole.
    one("center.closed", "The center is blocked by pawns", [](const Scene& s) {
        const Bitboard mid = FILE_A_BB << 3 | FILE_A_BB << 4;
        return many(s.side[WHITE].pawns & mid & forward(BLACK, s.side[BLACK].pawns)) >= 2 || (many(s.side[WHITE].pawns & MIDDLE_FILES & forward(BLACK, s.side[BLACK].pawns)) >= 2 && !(s.open & mid)); });
    one("center.open", "There are no pawns on the d- and e-files", [](const Scene& s) { return !(s.b.pieces(PAWN) & (FILE_A_BB << 3 | FILE_A_BB << 4)); });
    one("center.tension", "Pawns can take each other in the center", [](const Scene& s) { return bool(s.side[WHITE].byPawn & s.side[BLACK].pawns & MIDDLE_FILES); });
    one("files.none_open", "There is no open file", [](const Scene& s) { return !s.open; });
    one("files.many_open", "There are three or more open files", [](const Scene& s) { return many(s.open) >= 24; });
    one("pawns.one_wing", "All pawns are on one side of the board", [](const Scene& s) { return s.b.pieces(PAWN) && (!(s.b.pieces(PAWN) & (QUEENSIDE | FILE_A_BB << 3)) || !(s.b.pieces(PAWN) & (KINGSIDE | FILE_A_BB << 4))); });
    one("pawns.both_wings", "There are pawns on both sides of the board", [](const Scene& s) { return (s.b.pieces(PAWN) & QUEENSIDE) && (s.b.pieces(PAWN) & KINGSIDE); });
    one("pawns.all_left", "At most one pawn has been traded", [=](const Scene& s) { return count(s, PAWN) >= 15; });
    side("center.pawns_abreast", "{Your} center pawns stand side by side on the fourth rank", [](const Scene& s, Color c) { return many(s.side[c].pawns & (FILE_A_BB << 3 | FILE_A_BB << 4) & rank_for(c, 3)) == 2; });
    side("center.pawn_on_fifth", "{Your} center pawn has reached the fifth rank", [](const Scene& s, Color c) { return bool(s.side[c].pawns & (FILE_A_BB << 3 | FILE_A_BB << 4) & rank_for(c, 4)); });
    side("center.no_pawn", "{Your} side has no pawn on the d- or e-file", [](const Scene& s, Color c) { return !(s.side[c].pawns & (FILE_A_BB << 3 | FILE_A_BB << 4)); });
    side("center.controls", "{Your} side attacks more of the center", [](const Scene& s, Color c) {
        int n = 0;
        for (Bitboard q = (FILE_A_BB << 3 | FILE_A_BB << 4) & (RANK_4_BB | RANK_5_BB); q;) {
            const Square x = pop_lsb(q);
            n += many(s.b.attackers_to(x) & s.side[c].all) - many(s.b.attackers_to(x) & s.side[opposite(c)].all);
        }
        return n >= 3; });
    side("space.more", "{Your} side has more space behind its pawns", [](const Scene& s, Color c) {
        auto space = [&](Color k) {
            int n = 0;
            for (Bitboard p = s.side[k].pawns; p;) n += relative_rank(k, pop_lsb(p)) - 1;
            return n;
        };
        return space(c) >= space(opposite(c)) + 4; });
    side("pawns.islands", "{Your} pawns are split into more groups", [](const Scene& s, Color c) {
        auto islands = [&](Color k) {
            const Bitboard f = files_of(s.side[k].pawns) & RANK_1_BB;
            return many(f & ~shift(f, EAST));
        };
        return islands(c) > islands(opposite(c)); });
    side("pawns.two_weak", "{Your} side has two or more weak pawns", [](const Scene& s, Color c) { return many(s.side[c].weak) >= 2; });
    side("pawns.no_weak", "{Your} side has no isolated or backward pawns", [](const Scene& s, Color c) { return !(s.side[c].isolated | s.side[c].backward); });
    side("pawns.has_passed", "{Your} side has a passed pawn", [](const Scene& s, Color c) { return s.side[c].passed != 0; });
    side("pawns.only_passed", "Only {your} side has a passed pawn", [](const Scene& s, Color c) { return s.side[c].passed && !s.side[opposite(c)].passed; });
    side("pawns.has_lever", "{Your} side can challenge a pawn", [](const Scene& s, Color c) { return s.side[c].levers != 0; });
    side("squares.many_holes", "{Your} camp has four or more weak squares in the center files", [](const Scene& s, Color c) { return many(s.side[c].holes & MIDDLE_FILES) >= 4; });
    side("squares.color_weak", "{Your} camp is weak on the color {your} missing bishop would guard", [](const Scene& s, Color c) {
        if (s.phase < 10) return false;
        Bitboard covered = 0;
        for (Bitboard x = s.b.pieces(c, BISHOP); x;) covered |= DARK >> pop_lsb(x) & 1 ? DARK : ~DARK;
        return many(s.side[c].holes & DARK & ~covered) >= 3 || many(s.side[c].holes & ~DARK & ~covered) >= 3; });
    side("pawns.can_queen_race", "{Your} passed pawn is further than {theirs}", [](const Scene& s, Color c) {
        auto best = [&](Color k) { int r = 0; for (Bitboard p = s.side[k].passed; p;) r = std::max(r, relative_rank(k, pop_lsb(p))); return r; };
        return best(c) > best(opposite(c)) && best(opposite(c)) > 0; });
    side("pawns.break_ready", "{Your} pawn can challenge a pawn, and a rook of {yours} stands behind it", [](const Scene& s, Color c) { return bool(files_of(s.side[c].levers) & files_of(s.b.pieces(c, ROOK))); });
    // The pieces together.
    side("pieces.queens_meet", "{Your} queen can take {their} queen", [](const Scene& s, Color c) {
        for (Bitboard q = s.b.pieces(c, QUEEN); q;) if (s.from[pop_lsb(q)] & s.b.pieces(opposite(c), QUEEN)) return true;
        return false; });
    side("pieces.all_guarded", "Every piece of {yours} is protected", [](const Scene& s, Color c) { return s.side[c].pieces && !(s.side[c].loose & s.side[c].pieces); });
    side("pieces.kingside_heavy", "{Your} side has more pieces on the kingside", [](const Scene& s, Color c) {
        const Bitboard k = KINGSIDE | FILE_A_BB << 4;
        return s.phase >= 12 && many(s.side[c].attacks & k & ranks_for(c, 4, 7)) >= many(s.side[opposite(c)].attacks & k & ranks_for(opposite(c), 4, 7)) + 6; });
    side("development.ahead", "{Your} side is ahead in development", [](const Scene& s, Color c) {
        auto at_home = [&](Color k) { return many(s.side[k].minors & rank_for(k, 0)); };
        return s.phase >= 18 && at_home(opposite(c)) >= at_home(c) + 2; });
    side("development.behind_one", "{Your} side has one more piece that isn't developed", [](const Scene& s, Color c) {
        auto at_home = [&](Color k) { return many(s.side[k].minors & rank_for(k, 0)); };
        return s.phase >= 18 && at_home(c) == at_home(opposite(c)) + 1; });
    side("development.done", "All {your} knights and bishops are in play", [](const Scene& s, Color c) { return s.phase >= 18 && !(s.side[c].minors & rank_for(c, 0)); });
    side("rooks.not_connected", "{Your} rooks aren't connected", [](const Scene& s, Color c) {
        const Bitboard r = s.b.pieces(c, ROOK);
        return many(r) == 2 && !(s.from[lsb(r)] & r); });
    side("rooks.connected", "{Your} rooks are connected", [](const Scene& s, Color c) {
        const Bitboard r = s.b.pieces(c, ROOK);
        return many(r) == 2 && (s.from[lsb(r)] & r); });
    side("pieces.more_active", "{Your} pieces have much more room", [](const Scene& s, Color c) {
        auto total = [&](Color k) { int n = 0; for (Bitboard p = s.side[k].pieces; p;) n += s.room[pop_lsb(p)]; return n; };
        return total(c) >= total(opposite(c)) + 10; });
    side("pieces.cramped", "{Your} side is short of space and has many pieces", [](const Scene& s, Color c) {
        int n = 0;
        for (Bitboard p = s.side[c].pieces; p;) n += s.room[pop_lsb(p)];
        return many(s.side[c].pieces) >= 6 && n <= 20; });
    side("pieces.two_loose", "{Your} side has two or more unprotected pieces", [](const Scene& s, Color c) { return many(s.side[c].loose & s.side[c].pieces) >= 2; });
    side("pieces.something_hangs", "{Your} side has a piece that can be taken", [](const Scene& s, Color c) { return (s.side[c].hanging & s.side[c].pieces) != 0; });
    side("pieces.has_pin", "{Your} side has a pinned piece", [](const Scene& s, Color c) { return ((s.side[c].pinnedToKing | s.side[c].pinnedToQueen) & s.side[c].pieces) != 0; });
    side("pieces.queen_exposed", "{Your} queen is attacked, or can be with one move", [](const Scene& s, Color c) {
        const Bitboard q = s.b.pieces(c, QUEEN);
        if (many(q) != 1) return false;
        const Color e = opposite(c);
        if (s.side[e].lesser[QUEEN] & q) return true;
        for (Bitboard p = s.side[e].pieces & ~s.b.pieces(e, QUEEN); p;) {
            const Square x = pop_lsb(p);
            for (Bitboard to = s.reach[x]; to;) if (piece_attacks(s.b.piece_on(x), pop_lsb(to), s.occupied ^ square_bb(x)) & q) return true;
        }
        return false; });
}

// --- Where things are heading ---------------------------------------------
// The causes above are mostly about where a piece stands. A king that joins
// in, a pawn that takes space or a square that becomes weak is about where
// it's going: these ask what is waiting there.

// Squares the king can walk to in so many steps, over squares that nothing
// of the other side attacks.
Bitboard king_walk(const Scene& s, Color c, int steps) {
    const Bitboard free = ~s.occupied & ~s.side[opposite(c)].attacks;
    Bitboard seen = square_bb(s.side[c].king);
    for (int i = 0; i < steps; ++i)
        for (Bitboard edge = seen; edge;) seen |= king_attacks(pop_lsb(edge)) & free;
    return seen & ~square_bb(s.side[c].king);
}
// The pawn moves (no captures) that don't lose the pawn at once.
Bitboard safe_steps(const Scene& s, Color c, Square pawn) {
    const Side& e = s.side[opposite(c)];
    return s.reach[pawn] & (s.side[c].attacks | ~e.attacks) & ~(e.byPawn & ~s.side[c].byPawn);
}
int off_center(Square q) { return std::max(std::abs(2 * file_of(q) - 7), std::abs(2 * rank_of(q) - 7)) / 2; }

void add_goals(List& list) {
    auto pieces = [&](const std::string& key, const std::string& text, Ask ask) { list.both(Unit::PIECE, key, text, std::move(ask)); };
    auto squares = [&](const std::string& key, const std::string& text, Ask ask) { list.both(Unit::SQUARE, key, text, std::move(ask)); };
    auto board = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color)> holds) {
        list.both(Unit::BOARD, key, text, [holds](const Scene& s, Color c) { return yes(holds(s, c)); });
    };

    // The king in the endgame.
    auto walk = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square)> fits) {
        squares("king_walk." + key, "{Your} king can walk to this square, and " + text, [fits](const Scene& s, Color c) {
            return s.phase > 8 ? 0 : those(king_walk(s, c, 4), [&](Square q) { return fits(s, c, q); }); });
    };
    walk("any", "nothing attacks it there", [](const Scene&, Color, Square) { return true; });
    walk("hits_pawn", "from there it attacks a pawn that no pawn protects", [](const Scene& s, Color c, Square q) {
        const Side& e = s.side[opposite(c)];
        return bool(king_attacks(q) & e.pawns & ~e.byPawn & ~s.from[s.side[c].king]); });
    walk("hits_loose", "from there it attacks a pawn that nothing protects", [](const Scene& s, Color c, Square q) {
        const Side& e = s.side[opposite(c)];
        return bool(king_attacks(q) & e.pawns & e.loose & ~s.from[s.side[c].king]); });
    walk("helps_passer", "there it stands next to {your} passed pawn", [](const Scene& s, Color c, Square q) { return bool(king_attacks(q) & s.side[c].passed); });
    walk("stops_passer", "there it stands in the way of {their} passed pawn", [](const Scene& s, Color c, Square q) {
        return bool(those(s.side[opposite(c)].passed, [&](Square p) { return bool(ahead_of(opposite(c), p) & file_bb(file_of(p)) & square_bb(q)); })); });
    walk("guards_pawn", "from there it protects a pawn that is under attack", [](const Scene& s, Color c, Square q) {
        return bool(king_attacks(q) & s.side[c].pawns & s.side[opposite(c)].attacks & ~s.from[s.side[c].king]); });
    walk("center", "it's nearer to the center", [](const Scene& s, Color c, Square q) { return off_center(q) <= 1 && off_center(q) < off_center(s.side[c].king); });
    walk("their_half", "it's in {their} half", [](const Scene&, Color c, Square q) { return relative_rank(c, q) >= 4; });
    walk("meets_king", "there it keeps {their} king from coming closer", [](const Scene& s, Color c, Square q) { return distance(q, s.side[opposite(c)].king) == 2; });
    walk("unguarded_soon", "no pawn of {theirs} can ever guard it", [](const Scene& s, Color c, Square q) { return relative_rank(c, q) >= 3 && (s.side[opposite(c)].unguarded & square_bb(q)); });

    board("king.way_to_center", "{Your} king has a safe way to the center in the endgame", [](const Scene& s, Color c) {
        return s.phase <= 8 && off_center(s.side[c].king) >= 2 && those(king_walk(s, c, 3), [](Square q) { return off_center(q) <= 1; }); });
    board("king.can_step_up", "{Your} king can safely step forward in the endgame", [](const Scene& s, Color c) {
        return s.phase <= 8 && (s.reach[s.side[c].king] & ahead_of(c, s.side[c].king)); });
    board("king.pawn_in_reach", "{Your} king can walk to a pawn of {theirs} that no pawn protects", [](const Scene& s, Color c) {
        const Side& e = s.side[opposite(c)];
        const Bitboard aim = e.pawns & ~e.byPawn & ~s.from[s.side[c].king];
        return s.phase <= 8 && those(king_walk(s, c, 4), [&](Square q) { return bool(king_attacks(q) & aim); }); });
    board("king.far_from_pawns", "{Your} king is far away from all pawns", [](const Scene& s, Color c) {
        return s.phase <= 8 && s.b.pieces(PAWN) && !those(s.b.pieces(PAWN), [&](Square q) { return distance(q, s.side[c].king) <= 2; }); });
    board("king.nearer_to_pawns", "{Your} king is nearer to the pawns than {theirs}", [](const Scene& s, Color c) {
        int ours = 0, theirs = 0;
        for (Bitboard p = s.b.pieces(PAWN); p;) { const Square q = pop_lsb(p); ours += distance(q, s.side[c].king); theirs += distance(q, s.side[opposite(c)].king); }
        return s.phase <= 8 && ours + many(s.b.pieces(PAWN)) <= theirs; });
    board("king.on_edge", "{Your} king is on the edge of the board in the endgame", [](const Scene& s, Color c) { return s.phase <= 8 && off_center(s.side[c].king) == 3; });
    board("king.behind", "{Their} king has come further up the board than {yours}", [](const Scene& s, Color c) {
        return s.phase <= 8 && relative_rank(opposite(c), s.side[opposite(c)].king) >= relative_rank(c, s.side[c].king) + 2; });
    board("king.left_alone", "No piece of {theirs} looks at {your} king in the endgame", [](const Scene& s, Color c) {
        return s.phase <= 8 && !those(s.side[opposite(c)].pieces, [&](Square q) { return bool(s.from[q] & s.side[c].zone); }); });
    board("king.nothing_to_fear", "{Their} side has no queen or rook left", [](const Scene& s, Color c) { return s.phase <= 8 && !s.side[opposite(c)].heavy; });
    board("king.passer_needs_it", "{Your} passed pawn is far away from {your} king", [](const Scene& s, Color c) {
        return s.phase <= 8 && s.side[c].passed && !those(s.side[c].passed, [&](Square q) { return distance(q, s.side[c].king) <= 2; }); });
    board("king.passer_to_stop", "{Their} passed pawn is far away from {your} king", [](const Scene& s, Color c) {
        return s.phase <= 8 && s.side[opposite(c)].passed && !those(s.side[opposite(c)].passed, [&](Square q) { return distance(q, s.side[c].king) <= 2; }); });

    // Pawns on their way to the enemy king, with their own king elsewhere.
    auto runners = [](const Scene& s, Color c) {
        const int king = file_of(s.side[opposite(c)].king), own = file_of(s.side[c].king);
        return s.phase < 10 || std::abs(king - own) < 3 ? 0 : those(s.side[c].pawns, [&](Square q) { return std::abs(file_of(q) - king) <= 1; });
    };
    pieces("pawn.runner", "{Your} pawn stands before {their} king, and {your} own king is elsewhere", runners);
    pieces("pawn.runner_free", "{Your} pawn before {their} king has two free squares ahead", [runners](const Scene& s, Color c) {
        return those(runners(s, c), [&](Square q) {
            const Bitboard one = forward(c, square_bb(q)), two = forward(c, one);
            return !((one | two) & s.occupied) && !(one & s.side[opposite(c)].byPawn); }); });
    pieces("pawn.runner_rook", "{Your} pawn before {their} king has a rook behind it", [runners](const Scene& s, Color c) {
        return those(runners(s, c), [&](Square q) { return bool(ahead_of(opposite(c), q) & file_bb(file_of(q)) & s.b.pieces(c, ROOK)); }); });
    pieces("pawn.runner_ahead", "{Your} pawn before {their} king has reached the middle", [runners](const Scene& s, Color c) { return runners(s, c) & ranks_for(c, 3, 6); });
    pieces("pawn.runner_two_from_hit", "{Your} pawn is two steps from challenging a pawn next to {their} king", [runners](const Scene& s, Color c) {
        return those(runners(s, c), [&](Square q) {
            const Bitboard aim = s.side[opposite(c)].pawns & files_of(s.side[opposite(c)].zone);
            const Bitboard one = forward(c, square_bb(q)) & ~s.occupied, two = forward(c, one) & ~s.occupied;
            return two && (pawn_attacks(c, lsb(two)) & aim) && !(pawn_attacks(c, lsb(one)) & aim); }); });
    pieces("pawn.hook", "{Your} pawn next to {your} king has moved up one square", [](const Scene& s, Color c) {
        return s.phase < 10 ? 0 : s.side[c].pawns & rank_for(c, 2) & files_of(s.side[c].zone) & (relative_rank(c, s.side[c].king) <= 1 ? ALL : 0); });
    board("king.pawns_moved", "A pawn in front of {your} king has moved up", [](const Scene& s, Color c) {
        return s.phase >= 10 && relative_rank(c, s.side[c].king) == 0 && !(square_bb(s.side[c].king) & (FILE_A_BB << 3 | FILE_A_BB << 4))
            && (s.side[c].pawns & ranks_for(c, 2, 3) & files_of(s.side[c].zone)); });
    board("king.files_shut", "There's no open or half-open file towards {your} king", [](const Scene& s, Color c) {
        return s.phase >= 10 && !((s.open | s.side[opposite(c)].halfOpen) & files_of(s.side[c].zone)); });

    // Where a pawn can go with one step, without being lost.
    auto step = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square, Square)> fits) {
        squares("pawn_step." + key, "{Your} pawn can go here, and " + text, [fits](const Scene& s, Color c) {
            Bitboard to = 0;
            for (Bitboard p = s.side[c].pawns; p;) { const Square from = pop_lsb(p); to |= those(safe_steps(s, c, from), [&](Square q) { return fits(s, c, from, q); }); }
            return to; });
        pieces("pawn.can_step_" + key, "{Your} pawn can move up, and then " + text, [fits](const Scene& s, Color c) {
            return those(s.side[c].pawns, [&](Square from) { return bool(those(safe_steps(s, c, from), [&](Square q) { return fits(s, c, from, q); })); }); });
    };
    step("any", "it isn't lost there", [](const Scene&, Color, Square, Square) { return true; });
    step("hits_piece", "it attacks a piece there", [](const Scene& s, Color c, Square, Square q) { return bool(pawn_attacks(c, q) & s.side[opposite(c)].pieces); });
    step("guarded", "another pawn protects it there", [](const Scene& s, Color c, Square, Square q) { return bool(s.side[c].byPawn & square_bb(q)); });
    step("takes_squares", "it takes a square from a knight or bishop there", [](const Scene& s, Color c, Square from, Square q) {
        Bitboard theirs = 0;
        for (Bitboard m = s.side[opposite(c)].minors; m;) theirs |= s.reach[pop_lsb(m)];
        return bool(pawn_attacks(c, q) & ~pawn_attacks(c, from) & theirs & ~s.side[c].byPawn); });
    step("abreast", "it stands next to another pawn there", [](const Scene& s, Color c, Square, Square q) {
        return relative_rank(c, q) >= 3 && ((shift(square_bb(q), EAST) | shift(square_bb(q), WEST)) & s.side[c].pawns); });
    step("fixes", "it blocks a pawn there", [](const Scene& s, Color c, Square, Square q) { return bool(forward(c, square_bb(q)) & s.side[opposite(c)].pawns); });
    step("guards_hole", "it protects a weak square of {theirs} there", [](const Scene& s, Color c, Square from, Square q) {
        return bool(pawn_attacks(c, q) & ~pawn_attacks(c, from) & s.side[opposite(c)].holes); });
    step("then_lever", "it can challenge a pawn with the next step", [](const Scene& s, Color c, Square, Square q) {
        const Bitboard next = forward(c, square_bb(q)) & ~s.occupied, pawns = s.side[opposite(c)].pawns;
        return next && (pawn_attacks(c, lsb(next)) & pawns) && !(pawn_attacks(c, q) & pawns); });
    step("held", "{your} side has more pieces looking at it", [](const Scene& s, Color c, Square, Square q) {
        const Bitboard at = s.b.attackers_to(q);
        return relative_rank(c, q) >= 3 && many(at & s.side[c].all) > many(at & s.side[opposite(c)].all); });
    step("unopposed", "no pawn of {theirs} can ever attack it there", [](const Scene& s, Color c, Square, Square q) {
        return relative_rank(c, q) >= 3 && (s.side[opposite(c)].unguarded & square_bb(q)); });
    pieces("pawn.in_way_of_bishop", "{Your} pawn stands in the way of {your} bishop or queen", [](const Scene& s, Color c) {
        Bitboard seen = 0;
        for (Bitboard x = s.b.pieces(c, BISHOP) | s.b.pieces(c, QUEEN); x;) { const Square q = pop_lsb(x); seen |= bishop_attacks(q, s.occupied) & s.side[c].pawns; }
        return those(seen, [&](Square q) { return bool(safe_steps(s, c, q)); }); });
    pieces("pawn.center_at_home", "{Your} center pawn hasn't moved yet", [](const Scene& s, Color c) { return s.side[c].pawns & rank_for(c, 1) & (FILE_A_BB << 3 | FILE_A_BB << 4); });
    pieces("pawn.king_elsewhere", "{Your} king doesn't need this pawn: it's on the other side of the board", [](const Scene& s, Color c) {
        return s.phase < 10 ? 0 : those(s.side[c].pawns, [&](Square q) { return std::abs(file_of(q) - file_of(s.side[c].king)) >= 4; }); });
    pieces("pawn.makes_air", "{Your} king has no way off the back rank, and this pawn can make one", [](const Scene& s, Color c) {
        const Square k = s.side[c].king;
        if (relative_rank(c, k) || !s.side[opposite(c)].heavy || (king_attacks(k) & rank_for(c, 1) & ~s.side[c].all & ~s.side[opposite(c)].attacks)) return Bitboard{0};
        return those(king_attacks(k) & rank_for(c, 1) & s.side[c].pawns, [&](Square q) { return bool(safe_steps(s, c, q)); }); });

    // Squares that only one pawn can guard: weak as soon as it's gone.
    auto one_guard = [](const Scene& s, Color c, std::function<bool(const Scene&, Color, Square, Square)> fits) {
        if (s.phase < 8) return Bitboard{0};
        return those(MIDDLE_FILES & ranks_for(c, 2, 4) & ~s.side[c].unguarded, [&](Square q) {
            const Bitboard guards = files_beside(file_bb(file_of(q))) & s.side[c].pawns & ahead_of(opposite(c), q);
            return many(guards) == 1 && fits(s, c, q, lsb(guards)); });
    };
    auto nearly = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square, Square)> fits) {
        squares("one_guard." + key, "Only one pawn of {yours} can guard this square" + text, [one_guard, fits](const Scene& s, Color c) { return one_guard(s, c, fits); });
    };
    nearly("any", "", [](const Scene&, Color, Square, Square) { return true; });
    nearly("attacked", ", and that pawn is attacked", [](const Scene& s, Color c, Square, Square p) { return bool(s.side[opposite(c)].attacks & square_bb(p)); });
    nearly("tension", ", and that pawn can take or be taken by a pawn", [](const Scene& s, Color c, Square, Square p) { return bool(pawn_attacks(c, p) & s.side[opposite(c)].pawns); });
    nearly("can_be_hit", ", and a pawn can challenge that one", [](const Scene& s, Color c, Square, Square p) { return bool(s.side[opposite(c)].hit & square_bb(p)); });
    nearly("minor_looks", ", and a knight or bishop of {theirs} looks at it", [](const Scene& s, Color c, Square q, Square) {
        return bool(those(s.side[opposite(c)].minors, [&](Square m) { return bool(s.from[m] & square_bb(q)); })); });
    nearly("outnumbered", ", and more of {their} pieces look at it", [](const Scene& s, Color c, Square q, Square) {
        const Bitboard at = s.b.attackers_to(q);
        return many(at & s.side[opposite(c)].pieces) > many(at & s.side[c].pieces); });
    nearly("minor_there", ", and a knight or bishop of {theirs} stands there", [](const Scene& s, Color c, Square q, Square) { return bool(s.side[opposite(c)].minors & square_bb(q)); });
    pieces("pawn.guards_alone", "{Your} pawn is the only one that can guard two or more squares in the center", [one_guard](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square p) { return many(one_guard(s, c, [p](const Scene&, Color, Square, Square g) { return g == p; })) >= 2; }); });

    // Pawns that lean on one other pawn, and trades that leave them alone.
    auto neighbours = [](const Scene& s, Color c, Square p) { return files_beside(file_bb(file_of(p))) & s.side[c].pawns; };
    pieces("pawn.one_neighbour", "Only one other pawn can protect {your} pawn", [neighbours](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square p) { return many(neighbours(s, c, p)) == 1; }); });
    pieces("pawn.neighbour_attacked", "The only pawn that can protect {your} pawn is under attack", [neighbours](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square p) { const Bitboard n = neighbours(s, c, p); return many(n) == 1 && (n & s.side[opposite(c)].attacks); }); });
    pieces("pawn.neighbour_challenged", "The only pawn that can protect {your} pawn can be traded for a pawn", [neighbours](const Scene& s, Color c) {
        return those(s.side[c].pawns, [&](Square p) { const Bitboard n = neighbours(s, c, p); return many(n) == 1 && (n & (s.side[opposite(c)].byPawn | s.side[opposite(c)].hit)); }); });
    auto pawn_retakes = [](const Scene& s, Color c) {
        // One of c's pieces that can be taken by something worth as much, and
        // that only one pawn takes back, which leaves a file.
        const Color e = opposite(c);
        return those(s.side[c].pieces & s.side[e].attacks, [&](Square q) {
            const Bitboard guards = s.b.attackers_to(q) & s.side[c].all;
            if (many(guards) != 1 || !(guards & s.side[c].pawns)) return false;
            return bool(those(s.b.attackers_to(q) & s.side[e].pieces, [&](Square a) { return VALUE[type_of(s.b.piece_on(a))] <= VALUE[type_of(s.b.piece_on(q))]; })); });
    };
    pieces("only_pawn_takes_back", "Only a pawn can take back if {your} piece is traded", pawn_retakes);
    board("pieces.trade_moves_pawn", "{Your} side has a piece that can be traded so that a pawn has to take back", [pawn_retakes](const Scene& s, Color c) { return pawn_retakes(s, c) != 0; });

    // The queens.
    auto between = [](const Scene& s) {  // how many stand between the queens, or 9
        const Bitboard a = s.b.pieces(WHITE, QUEEN), b = s.b.pieces(BLACK, QUEEN);
        if (many(a) != 1 || many(b) != 1) return 9;
        const Square x = lsb(a), y = lsb(b);
        const Bitboard line = line_bb(x, y);
        if (!line) return 9;
        const int low_f = std::min(file_of(x), file_of(y)), high_f = std::max(file_of(x), file_of(y)), low_r = std::min(rank_of(x), rank_of(y)), high_r = std::max(rank_of(x), rank_of(y));
        return many(those(line & s.occupied & ~a & ~b, [&](Square q) { return file_of(q) >= low_f && file_of(q) <= high_f && rank_of(q) >= low_r && rank_of(q) <= high_r; }));
    };
    list.one(Unit::BOARD, "queens.one_between", "Only one piece or pawn stands between the queens", [between](const Scene& s) { return yes(between(s) == 1); });
    list.one(Unit::BOARD, "queens.facing", "The queens stand on one line, with at most two things between them", [between](const Scene& s) { return yes(between(s) <= 2); });
    board("queens.can_offer", "{Your} queen can go where it offers a queen trade", [](const Scene& s, Color c) {
        const Bitboard q = s.b.pieces(c, QUEEN), e = s.b.pieces(opposite(c), QUEEN);
        if (many(q) != 1 || many(e) != 1 || (s.from[lsb(q)] & e)) return false;
        return bool(those(s.reach[lsb(q)], [&](Square to) { return bool(queen_attacks(to, s.occupied ^ q) & e); })); });
    board("queens.same_target", "{Your} queen attacks something that {their} queen protects", [](const Scene& s, Color c) {
        const Bitboard q = s.b.pieces(c, QUEEN), e = s.b.pieces(opposite(c), QUEEN);
        return many(q) == 1 && many(e) == 1 && (s.from[lsb(q)] & s.from[lsb(e)] & s.side[opposite(c)].all); });
    board("queens.passive", "{Their} queen has much more room than {yours}", [](const Scene& s, Color c) {
        const Bitboard q = s.b.pieces(c, QUEEN), e = s.b.pieces(opposite(c), QUEEN);
        return many(q) == 1 && many(e) == 1 && s.room[lsb(e)] >= s.room[lsb(q)] + 6; });
    board("queens.they_attack", "{Their} queen attacks something of {yours}, or looks at {your} king", [](const Scene& s, Color c) {
        const Bitboard e = s.b.pieces(opposite(c), QUEEN);
        return many(e) == 1 && s.side[c].count[QUEEN] == 1 && (s.from[lsb(e)] & (s.side[c].zone | s.side[c].loose)); });

    // Pieces that do little, and squares where they'd do more.
    for (PieceType t : {KNIGHT, ROOK, QUEEN}) {
        const std::string name = NAME[t];
        pieces("idle." + name, "{Your} " + name + " attacks nothing and guards nothing that needs it", [t](const Scene& s, Color c) {
            const Side &a = s.side[c], &e = s.side[opposite(c)];
            return those(s.b.pieces(c, t), [&](Square q) { return !(s.from[q] & (e.all | e.zone | (a.all & e.attacks))); }); });
        squares("post.any." + name, "{Your} " + name + " can go here", [t](const Scene& s, Color c) {
            Bitboard to = 0;
            for (Bitboard x = s.b.pieces(c, t); x;) to |= s.reach[pop_lsb(x)];
            return to; });
        squares("post.hits." + name, "{Your} " + name + " can go here, and then attacks something no pawn protects", [t](const Scene& s, Color c) {
            const Side& e = s.side[opposite(c)];
            Bitboard to = 0;
            for (Bitboard x = s.b.pieces(c, t); x;) {
                const Square from = pop_lsb(x);
                if (s.from[from] & e.all & ~e.byPawn) continue;
                to |= those(s.reach[from], [&](Square q) { return bool(piece_attacks(make_piece(c, t), q, s.occupied ^ square_bb(from)) & e.all & ~e.byPawn & ~square_bb(e.king)); });
            }
            return to; });
        squares("post.at_king." + name, "{Your} " + name + " can go here, and then looks at {their} king", [t](const Scene& s, Color c) {
            const Side& e = s.side[opposite(c)];
            Bitboard to = 0;
            for (Bitboard x = s.b.pieces(c, t); x && s.phase >= 10;) {
                const Square from = pop_lsb(x);
                if (s.from[from] & e.zone) continue;
                to |= those(s.reach[from], [&](Square q) { return bool(piece_attacks(make_piece(c, t), q, s.occupied ^ square_bb(from)) & e.zone); });
            }
            return to; });
        squares("post.no_kick." + name, "{Your} " + name + " can go here, and no pawn can chase it away with one move", [t](const Scene& s, Color c) {
            const Color e = opposite(c);
            Bitboard to = 0, kicks = s.side[e].byPawn;
            for (Bitboard x = s.b.pieces(c, t); x;) to |= s.reach[pop_lsb(x)];
            for (Bitboard p = s.side[e].pawns; p;) for (Bitboard q = s.reach[pop_lsb(p)]; q;) kicks |= pawn_attacks(e, pop_lsb(q));
            return to & ~kicks & ranks_for(c, 2, 5); });
    }
    pieces("on_line_of_rook", "{Your} queen stands on one line with a rook or bishop of {theirs}, with one thing between them", [](const Scene& s, Color c) {
        const Color e = opposite(c);
        return those(s.b.pieces(c, QUEEN), [&](Square q) {
            auto behind = [&](Bitboard near, auto attacks) { Bitboard x = 0; for (Bitboard b = near & s.occupied; b;) x |= attacks(q, s.occupied ^ square_bb(pop_lsb(b))) & ~near; return x; };
            return bool((behind(rook_attacks(q, s.occupied), [](Square x, Bitboard o) { return rook_attacks(x, o); }) & s.b.pieces(e, ROOK))
                | (behind(bishop_attacks(q, s.occupied), [](Square x, Bitboard o) { return bishop_attacks(x, o); }) & s.b.pieces(e, BISHOP))); }); });

    // Knights that go to the center, or for a bishop.
    const Bitboard center = MIDDLE_FILES & (RANK_4_BB | RANK_5_BB);
    auto knights_to = [](const Scene& s, Color c) { Bitboard to = 0; for (Bitboard n = s.b.pieces(c, KNIGHT) & ~(MIDDLE_FILES & (RANK_4_BB | RANK_5_BB)); n;) to |= s.reach[pop_lsb(n)]; return to; };
    squares("knight_to.any", "{Your} knight can go to this central square", [=](const Scene& s, Color c) { return knights_to(s, c) & center; });
    squares("knight_to.pawn_guards", "{Your} knight can go to this central square, and a pawn protects it there", [=](const Scene& s, Color c) { return knights_to(s, c) & center & s.side[c].byPawn; });
    squares("knight_to.no_kick", "{Your} knight can go to this central square, and no pawn can chase it away with one move", [=](const Scene& s, Color c) {
        const Color e = opposite(c);
        Bitboard kicks = s.side[e].byPawn;
        for (Bitboard p = s.side[e].pawns; p;) for (Bitboard q = s.reach[pop_lsb(p)]; q;) kicks |= pawn_attacks(e, pop_lsb(q));
        return knights_to(s, c) & center & ~kicks; });
    squares("knight_to.hits_two", "{Your} knight can go to this central square, and then attacks two or more things", [=](const Scene& s, Color c) {
        return those(knights_to(s, c) & center, [&](Square q) { return many(knight_attacks(q) & s.side[opposite(c)].all) >= 2; }); });
    squares("knight_to.two_moves", "{Your} knight can get to this central square in two moves, and no pawn guards it", [=](const Scene& s, Color c) {
        Bitboard two = 0;
        for (Bitboard to = knights_to(s, c); to;) two |= knight_attacks(pop_lsb(to));
        return two & center & ~s.side[c].all & ~s.side[opposite(c)].byPawn; });
    pieces("back_knight", "{Your} knight stands on {your} first three ranks, away from the center", [](const Scene& s, Color c) { return s.b.pieces(c, KNIGHT) & ranks_for(c, 0, 2) & ~MIDDLE_FILES; });
    pieces("knight_takes_bishop", "{Your} knight can take a bishop", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, KNIGHT), [&](Square q) { return bool(s.from[q] & s.b.pieces(opposite(c), BISHOP)); }); });
    pieces("knight_can_hit_bishop", "{Your} knight can go where it attacks a bishop", [](const Scene& s, Color c) {
        const Bitboard aim = s.b.pieces(opposite(c), BISHOP);
        return those(s.b.pieces(c, KNIGHT), [&](Square q) { return !(s.from[q] & aim) && those(s.reach[q], [&](Square to) { return bool(knight_attacks(to) & aim); }); }); });
    pieces("bishop_by_knight", "{Your} bishop is attacked by a knight", [](const Scene& s, Color c) {
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return bool(knight_attacks(q) & s.b.pieces(opposite(c), KNIGHT)); }); });
    pieces("bishop_knight_soon", "A knight of {theirs} can go where it attacks {your} bishop", [](const Scene& s, Color c) {
        Bitboard to = 0;
        for (Bitboard n = s.b.pieces(opposite(c), KNIGHT); n;) to |= s.reach[pop_lsb(n)];
        return those(s.b.pieces(c, BISHOP), [&](Square q) { return bool(knight_attacks(q) & to); }); });
}

// --- What's still missing for the rarer ideas -----------------------------
// Weak pawns, queen trades, the bishop pair and pieces that do little: more
// about what could happen next than about what already stands there.
void add_next_moves(List& list) {
    auto pieces = [&](const std::string& key, const std::string& text, Ask ask) { list.both(Unit::PIECE, key, text, std::move(ask)); };
    auto board = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color)> holds) {
        list.both(Unit::BOARD, key, text, [holds](const Scene& s, Color c) { return yes(holds(s, c)); });
    };
    // c's pieces that don't attack (or protect) this square yet, but could with one safe move.
    auto joiners = [](const Scene& s, Color c, Square at) {
        return those(s.side[c].pieces, [&](Square p) {
            return p != at && !(s.from[p] & square_bb(at)) && those(s.reach[p] & ~square_bb(at), [&](Square to) {
                return bool(piece_attacks(s.b.piece_on(p), to, s.occupied ^ square_bb(p)) & square_bb(at)); }); });
    };
    auto attackers = [](const Scene& s, Color c, Square at) { return many(s.b.attackers_to(at) & s.side[c].all); };

    // A weak pawn: how much is it worth going after it now?
    auto weak = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square)> fits) {
        pieces("pawn.weak_" + key, "{Your} weak pawn " + text, [fits](const Scene& s, Color c) { return those(s.side[c].weak, [&](Square p) { return fits(s, c, p); }); });
    };
    weak("outnumbered", "has more attackers than protectors", [](const Scene& s, Color c, Square p) { return bool(s.side[c].outnumbered & square_bb(p)); });
    weak("just_held", "is attacked, and has just enough protectors", [=](const Scene& s, Color c, Square p) {
        const int n = attackers(s, opposite(c), p);
        return n && n == attackers(s, c, p); });
    weak("one_more", "falls if one more piece of {theirs} attacks it, and one can", [=](const Scene& s, Color c, Square p) {
        return attackers(s, opposite(c), p) == attackers(s, c, p) && joiners(s, opposite(c), p); });
    weak("can_be_hit", "isn't attacked yet, but a piece of {theirs} can do it with one move", [=](const Scene& s, Color c, Square p) {
        return !attackers(s, opposite(c), p) && joiners(s, opposite(c), p); });
    weak("two_can_hit", "can be attacked by two or more pieces of {theirs} with one move each", [=](const Scene& s, Color c, Square p) { return many(joiners(s, opposite(c), p)) >= 2; });
    weak("stuck", "can't move: something stands in front of it", [](const Scene& s, Color c, Square p) { return bool(forward(c, square_bb(p)) & s.occupied); });
    weak("only_big_guards", "is only protected by a rook, the queen or the king", [=](const Scene& s, Color c, Square p) {
        const Bitboard guards = s.b.attackers_to(p) & s.side[c].all;
        return guards && !(guards & (s.side[c].minors | s.side[c].pawns)); });
    weak("guard_attacked", "is protected by a piece that is under attack itself", [](const Scene& s, Color c, Square p) {
        return bool(s.b.attackers_to(p) & s.side[c].pieces & s.side[opposite(c)].attacks); });
    weak("can_guard", "is attacked, and one more piece can protect it with one move", [=](const Scene& s, Color c, Square p) { return attackers(s, opposite(c), p) && joiners(s, c, p); });
    weak("rook_next", "stands on a file that a rook of {theirs} can go to", [](const Scene& s, Color c, Square p) {
        const Bitboard file = file_bb(file_of(p));
        return bool(those(s.b.pieces(opposite(c), ROOK) & ~file, [&](Square r) { return bool(s.reach[r] & file & ahead_of(c, p)); })); });
    weak("king_near", "is nearer to {their} king than to {your} own, in the endgame", [](const Scene& s, Color c, Square p) {
        return s.phase <= 8 && distance(p, s.side[opposite(c)].king) < distance(p, s.side[c].king); });
    weak("bishop_color", "stands on a color where {theirs} has a bishop and {your} side has none", [](const Scene& s, Color c, Square p) {
        const Bitboard same = (square_bb(p) & DARK) ? DARK : ~DARK;
        return (s.b.pieces(opposite(c), BISHOP) & same) && !(s.b.pieces(c, BISHOP) & same); });

    // Trading queens: what makes them meet a move or two from now.
    auto queens = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square, Square)> fits) {
        board("queens." + key, text, [fits](const Scene& s, Color c) {
            const Bitboard q = s.b.pieces(c, QUEEN), e = s.b.pieces(opposite(c), QUEEN);
            return many(q) == 1 && many(e) == 1 && fits(s, c, lsb(q), lsb(e)); });
    };
    queens("same_square", "Something of {yours} is attacked by {their} queen and protected by {your} queen", [](const Scene& s, Color c, Square q, Square e) {
        return bool(s.from[q] & s.from[e] & s.side[c].all); });
    queens("line_opens", "The queens stand on one line, and what is between them can take or be taken", [](const Scene& s, Color c, Square q, Square e) {
        const Bitboard line = line_bb(q, e);
        if (!line || (s.from[q] & square_bb(e))) return false;
        const Bitboard near = line & s.occupied & ~square_bb(q) & ~square_bb(e) & (s.from[q] | s.from[e]);
        const Bitboard inside = those(near, [&](Square x) { return distance(x, q) + distance(x, e) == distance(q, e); });
        return inside && many(inside) <= 2 && those(inside, [&](Square x) {
            const Color o = color_of(s.b.piece_on(x));
            return bool((s.from[x] & s.side[opposite(o)].all) | (s.side[opposite(o)].attacks & square_bb(x))); }) == inside && c == s.us; });
    queens("offer_guarded", "{Your} queen can attack {their} queen from a square where something protects it", [](const Scene& s, Color c, Square q, Square e) {
        if (s.from[q] & square_bb(e)) return false;
        return bool(those(s.reach[q] & (s.side[c].byPawn | s.side[c].twice), [&](Square to) { return bool(queen_attacks(to, s.occupied ^ square_bb(q)) & square_bb(e)); })); });
    queens("offer_with_check", "{Your} queen can give check and attack {their} queen with the same move", [](const Scene& s, Color c, Square q, Square e) {
        const Bitboard both = square_bb(e) | square_bb(s.side[opposite(c)].king);
        return bool(those(s.reach[q], [&](Square to) { return (queen_attacks(to, s.occupied ^ square_bb(q)) & both) == both; })); });
    queens("offer_and_hit", "{Your} queen can attack {their} queen and something unprotected with the same move", [](const Scene& s, Color c, Square q, Square e) {
        return bool(those(s.reach[q], [&](Square to) {
            const Bitboard hits = queen_attacks(to, s.occupied ^ square_bb(q));
            return (hits & square_bb(e)) && (hits & s.side[opposite(c)].loose & s.side[opposite(c)].all & ~square_bb(e)); })); });
    queens("can_meet", "{Your} queen attacks {their} queen, or can with one move", [](const Scene& s, Color, Square q, Square e) {
        return bool(those(s.reach[q] | square_bb(q), [&](Square to) { return bool(queen_attacks(to, s.occupied ^ square_bb(q)) & square_bb(e)); })); });
    queens("few_ways_out", "{Their} queen has at most three safe squares", [](const Scene& s, Color, Square, Square e) { return many(s.reach[e]) <= 3; });
    queens("no_way_out", "{Their} queen has at most three safe squares, and {your} queen can attack it", [](const Scene& s, Color, Square q, Square e) {
        return many(s.reach[e]) <= 3 && those(s.reach[q] | square_bb(q), [&](Square to) { return bool(queen_attacks(to, s.occupied ^ square_bb(q)) & square_bb(e)); }); });
    queens("king_under_fire", "{Their} queen and another piece both look at {your} king", [](const Scene& s, Color c, Square, Square e) {
        const Bitboard zone = s.side[c].zone;
        return (s.from[e] & zone) && those(s.side[opposite(c)].pieces & ~square_bb(e), [&](Square p) { return bool(s.from[p] & zone); }); });
    queens("their_active", "{Their} queen is in {your} half of the board", [](const Scene&, Color c, Square, Square e) { return relative_rank(c, e) <= 3; });
    queens("your_king_open", "{Your} king has fewer pawns in front of it than {theirs}, with the queens on", [](const Scene& s, Color c, Square, Square) {
        auto cover = [&](Color k) { return many(s.side[k].pawns & (s.side[k].zone | forward(k, s.side[k].zone))); };
        return cover(c) + 1 < cover(opposite(c)); });
    queens("better_pawns", "{Your} side has fewer weak pawns, or a passed pawn, for an endgame without queens", [](const Scene& s, Color c, Square, Square) {
        const Side &a = s.side[c], &e = s.side[opposite(c)];
        return (a.passed && !e.passed) || many(a.weak) + 1 < many(e.weak); });

    // Getting the bishop pair: often {their} bishop takes a knight first.
    auto bishops = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square)> fits) {
        pieces("bishop." + key, "{Your} bishop " + text, [fits](const Scene& s, Color c) { return those(s.b.pieces(c, BISHOP), [&](Square q) { return fits(s, c, q); }); });
    };
    bishops("on_knight", "attacks a protected knight", [](const Scene& s, Color c, Square q) {
        return bool(s.from[q] & s.b.pieces(opposite(c), KNIGHT) & s.side[opposite(c)].attacks); });
    bishops("pins_knight", "pins a knight to the king or queen", [](const Scene& s, Color c, Square q) {
        const Side& e = s.side[opposite(c)];
        return bool(s.from[q] & s.b.pieces(opposite(c), KNIGHT) & (e.pinnedToKing | e.pinnedToQueen)); });
    bishops("pawn_can_ask", "can be attacked by a pawn with one step", [](const Scene& s, Color c, Square q) {
        const Color e = opposite(c);
        return bool(those(s.side[e].pawns, [&](Square p) { return bool(those(s.reach[p] & ~s.side[c].byPawn, [&](Square to) { return bool(pawn_attacks(e, to) & square_bb(q)); })); })); });
    bishops("asked_on_knight", "attacks a knight, and a pawn attacks it or can with one step", [](const Scene& s, Color c, Square q) {
        const Color e = opposite(c);
        return (s.from[q] & s.b.pieces(e, KNIGHT)) && ((s.side[e].byPawn & square_bb(q))
            || those(s.side[e].pawns, [&](Square p) { return bool(those(s.reach[p], [&](Square to) { return bool(pawn_attacks(e, to) & square_bb(q)); })); })); });
    bishops("few_ways_out", "has at most two safe squares to go to", [](const Scene& s, Color, Square q) { return many(s.reach[q]) <= 2; });
    bishops("knight_no_escape", "can be attacked by a knight with one move, and has at most two safe squares", [](const Scene& s, Color c, Square q) {
        return many(s.reach[q]) <= 2 && those(s.b.pieces(opposite(c), KNIGHT), [&](Square n) { return bool(s.reach[n] & knight_attacks(q)); }); });
    bishops("last_guard_of_color", "is the only one that {your} side has on its color, and a knight attacks it or can", [](const Scene& s, Color c, Square q) {
        const Bitboard same = (square_bb(q) & DARK) ? DARK : ~DARK;
        return many(s.b.pieces(c, BISHOP) & same) == 1 && those(s.b.pieces(opposite(c), KNIGHT), [&](Square n) { return bool((s.reach[n] | square_bb(n)) & knight_attacks(q)); }); });

    // Pieces that could stand better.
    for (PieceType t : {KNIGHT, ROOK, QUEEN}) {
        const std::string name = NAME[t];
        auto mine = [&](const std::string& key, const std::string& text, std::function<bool(const Scene&, Color, Square)> fits) {
            pieces(key + "." + name, "{Your} " + name + " " + text, [fits, t](const Scene& s, Color c) { return those(s.b.pieces(c, t), [&](Square q) { return fits(s, c, q); }); });
        };
        mine("shut_in", "is shut in by {your} own pawns and pieces", [t](const Scene& s, Color c, Square q) {
            const Bitboard near = t == KNIGHT ? knight_attacks(q) : king_attacks(q) & (t == ROOK ? rook_attacks(q, 0) : ALL);
            return 2 * many(near & s.side[c].all) > many(near); });
        mine("on_rim", "stands on the edge of the board, past the first rank", [](const Scene&, Color c, Square q) { return (EDGE & square_bb(q)) && relative_rank(c, q) > 0; });
        mine("can_be_chased", "can be attacked by something worth less, with one move", [t](const Scene& s, Color c, Square q) {
            const Color e = opposite(c);
            if (s.side[e].lesser[t] & square_bb(q)) return false;
            return bool(those(s.side[e].all & ~square_bb(s.side[e].king), [&](Square p) {
                const PieceType by = type_of(s.b.piece_on(p));
                return VALUE[by] < VALUE[t] && those(s.reach[p], [&](Square to) { return bool(piece_attacks(s.b.piece_on(p), to, s.occupied ^ square_bb(p)) & square_bb(q)); }); })); });
        mine("chased", "is attacked by something worth less", [t](const Scene& s, Color c, Square q) { return bool(s.side[opposite(c)].lesser[t] & square_bb(q)); });
        mine("step_to_open", "can go where it reaches at least six squares more", [t](const Scene& s, Color c, Square q) {
            const Color e = opposite(c);
            return bool(those(s.reach[q], [&](Square to) { return many(piece_attacks(make_piece(c, t), to, s.occupied ^ square_bb(q)) & ~s.side[c].all & ~s.side[e].byPawn) >= s.room[q] + 6; })); });
        mine("only_passive", "only protects things: it reaches no square in {their} half", [](const Scene& s, Color c, Square q) {
            return !(s.from[q] & ranks_for(c, 4, 7)) && (s.from[q] & s.side[c].all); });
    }
}

}  // namespace

const std::vector<Cause>& all_causes() {
    static const std::vector<Cause> causes = [] {
        List list;
        add_pieces(list);
        add_pawns(list);
        add_squares(list);
        add_files(list);
        add_kings(list);
        add_board(list);
        add_goals(list);
        add_next_moves(list);
        return list.causes;
    }();
    return causes;
}
