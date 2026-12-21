#include "tactics.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

#include "bitboard.h"
#include "movegen.h"

namespace {

// ---------------------------------------------------------------------------
// Piece values, in pawns times 100. These are the textbook values, not the
// engine's evaluation: the rules below ask questions like "is the forked
// piece worth more than the knight?", and the answer should be the one a
// player would give.
// ---------------------------------------------------------------------------
constexpr int VALUE[PIECE_TYPE_NB] = {100, 300, 300, 500, 900, 0};
constexpr int KING_VALUE = 100'000;

int value(Piece p) { return p == NO_PIECE ? 0 : VALUE[type_of(p)]; }
// The same, with the king worth more than everything: "attacking something
// worth more than the attacker" then includes giving check.
int king_value(Piece p) { return p != NO_PIECE && type_of(p) == KING ? KING_VALUE : value(p); }

bool is_slider(Piece p) {
    if (p == NO_PIECE) return false;
    const PieceType t = type_of(p);
    return t == BISHOP || t == ROOK || t == QUEEN;
}

int popcount(Bitboard b) { return std::popcount(b); }
bool has(Bitboard b, Square s) { return (b & square_bb(s)) != 0; }

// The larger of the file and rank distance: how many king steps apart.
int distance(Square a, Square b) {
    return std::max(std::abs(file_of(a) - file_of(b)), std::abs(rank_of(a) - rank_of(b)));
}

// The material of one side, kings left out.
int material(const Board& b, Color c) {
    int sum = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN})
        sum += popcount(b.pieces(c, t)) * VALUE[t];
    return sum;
}
int material_diff(const Board& b, Color c) { return material(b, c) - material(b, opposite(c)); }

// The squares the piece on s attacks.
Bitboard attacks_from(const Board& b, Square s) {
    return b.piece_on(s) == NO_PIECE ? 0 : piece_attacks(b.piece_on(s), s, b.occupied());
}
// The pieces of color c that attack square s.
Bitboard attackers(const Board& b, Square s, Color c) { return b.attackers_to(s) & b.pieces(c); }

bool is_checkmate(const Board& b) {
    if (!b.in_check()) return false;
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size() == 0;
}

int legal_move_count(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size();
}

// Is the piece on s defended by its own side? A piece counts as defended also
// when the defender stands behind an enemy bishop, rook or queen that attacks
// it: if that enemy piece takes, the defender behind it takes back.
bool is_defended(const Board& b, Square s) {
    const Color own = color_of(b.piece_on(s));
    if (attackers(b, s, own)) return true;
    Bitboard enemySliders = attackers(b, s, opposite(own));
    while (enemySliders) {
        const Square x = pop_lsb(enemySliders);
        if (!is_slider(b.piece_on(x))) continue;
        const Bitboard occ = b.occupied() ^ square_bb(x);
        if (b.attackers_to(s, occ) & occ & b.pieces(own)) return true;
    }
    return false;
}
bool is_hanging(const Board& b, Square s) { return !is_defended(b, s); }

// Can a cheaper enemy piece (not the king) take the piece on s?
bool can_be_taken_by_lower_piece(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    Bitboard enemies = attackers(b, s, opposite(color_of(p))) & ~b.pieces(KING);
    while (enemies) {
        if (king_value(b.piece_on(pop_lsb(enemies))) < king_value(p)) return true;
    }
    return false;
}

// Is the piece on s about to be lost: attacked, and either not defended or
// attacked by something cheaper?
bool is_in_bad_spot(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    if (!attackers(b, s, opposite(color_of(p)))) return false;
    if (type_of(p) == KING) return true;  // a king that's attacked is in check
    return is_hanging(b, s) || can_be_taken_by_lower_piece(b, s);
}

// Is the piece on s trapped: in a bad spot, with every move it has leading
// to another bad spot (or to taking something cheaper)? Its side must be to
// move. Kings and pawns are never called trapped, and neither are pinned
// pieces (that is a pin) or pieces whose king is in check.
bool is_trapped(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    if (p == NO_PIECE || color_of(p) != b.side_to_move()) return false;
    if (b.in_check() || has(b.pinned_pieces(b.side_to_move()), s)) return false;
    if (type_of(p) == PAWN || type_of(p) == KING) return false;
    if (!is_in_bad_spot(b, s)) return false;
    MoveList moves;
    generate_legal_moves(b, moves);
    for (Move m : moves) {
        if (m.from() != s) continue;
        if (m.is_capture() && value(b.piece_on(m.to())) >= value(p)) return false;
        Board after = b;
        after.make_move(m);
        if (!is_in_bad_spot(after, m.to())) return false;
    }
    return true;
}

// Squares one step from s (on the board), like a king's moves.
Bitboard neighbours(Square s) { return king_attacks(s); }

// ---------------------------------------------------------------------------
// The line, with the position before every move kept, so each rule can look
// back and forward freely.
// ---------------------------------------------------------------------------
struct Line {
    const std::vector<Move>& moves;
    std::vector<Board> boards;  // boards[i]: before moves[i]; boards[size()]: after the last move
    Color attacker;
    Color defender;
    int first;                  // index of the attacker's first move

    Line(const Board& start, const std::vector<Move>& line, int firstAttackerMove)
        : moves(line), first(firstAttackerMove) {
        boards.reserve(line.size() + 1);
        boards.push_back(start);
        for (Move m : line) {
            boards.push_back(boards.back());
            boards.back().make_move(m);
        }
        attacker = first < int(boards.size()) ? boards[first].side_to_move() : start.side_to_move();
        defender = opposite(attacker);
    }

    int size() const { return int(moves.size()); }
    const Board& before(int i) const { return boards[i]; }
    const Board& after(int i) const { return boards[i + 1]; }
    const Board& final() const { return boards.back(); }
    bool valid(int i) const { return i >= 0 && i < size(); }
    bool by_attacker(int i) const { return i >= first && i < size() && (i - first) % 2 == 0; }

    Square from(int i) const { return moves[i].from(); }
    Square to(int i) const { return moves[i].to(); }
    // The piece that moves (before a promotion: the pawn).
    Piece mover(int i) const { return before(i).piece_on(from(i)); }
    // The piece that stands on the target square after the move (after a promotion: the new piece).
    Piece landed(int i) const { return after(i).piece_on(to(i)); }
    bool is_capture(int i) const { return moves[i].is_capture(); }
    Piece captured(int i) const {
        if (moves[i].flag() == EP_CAPTURE) return make_piece(opposite(color_of(mover(i))), PAWN);
        return moves[i].is_capture() ? before(i).piece_on(to(i)) : NO_PIECE;
    }
    bool gives_check(int i) const { return after(i).in_check(); }
    bool is_king_move(int i) const { return type_of(mover(i)) == KING; }
    bool is_castling(int i) const { return moves[i].flag() == KING_CASTLE || moves[i].flag() == QUEEN_CASTLE; }
    bool ends_in_mate() const { return size() > 0 && by_attacker(size() - 1) && is_checkmate(final()); }

    // A pawn move to the 6th rank or further (the attacker's view), or a promotion.
    bool is_advanced_pawn_move(int i) const {
        if (moves[i].is_promotion()) return true;
        if (type_of(mover(i)) != PAWN) return false;
        const int rank = relative_rank(to(i), color_of(mover(i)));
        return rank >= 5;
    }
    // A pawn move to the 7th rank or a promotion.
    bool is_very_advanced_pawn_move(int i) const {
        if (moves[i].is_promotion()) return true;
        if (type_of(mover(i)) != PAWN) return false;
        return relative_rank(to(i), color_of(mover(i))) >= 6;
    }
    static int relative_rank(Square s, Color c) { return c == WHITE ? rank_of(s) : 7 - rank_of(s); }
};

using Found = std::vector<Tactic>;

void add(Found& out, Motif m, int ply, Square piece = NO_SQUARE, Bitboard targets = 0) {
    for (const Tactic& t : out)
        if (t.motif == m) return;  // each motif once, at its first place
    out.push_back({m, ply, piece, targets});
}

// ---------------------------------------------------------------------------
// Checkmates
// ---------------------------------------------------------------------------

// The squares next to the king that its own pieces don't block: where it
// would go if they weren't covered.
Bitboard escape_squares(const Board& b, Square king) {
    return neighbours(king) & ~b.pieces(color_of(b.piece_on(king)));
}

// More mating patterns, each named on its own (a mate can fit two).
// They're only asked about when none of the classic patterns in find_mates
// fits, as Lichess does.
//
// Lichess added these later, and the rules it uses for them aren't public.
// Each rule below was worked out from its puzzles (tools/mate_rules.py
// searches for the facts that match Lichess's tags best) and then written as
// the pattern it describes. How well each agrees is in tactics.h; for the
// ones marked "rough" there, the name is a guess more often than not.
void find_more_mates(const Line& L, Found& out) {
    const int last = L.size() - 1;
    const Board& b = L.final();
    const Color def = L.defender, att = L.attacker;
    const Square king = b.king_square(def);
    const Bitboard kingBB = square_bb(king);
    const Bitboard checkers = b.checkers();
    const Bitboard escapes = escape_squares(b, king);  // next to the king, not blocked by its own pieces
    const Square checker = lsb(checkers);
    const Bitboard checkerBB = square_bb(checker);
    const PieceType checkerType = type_of(b.piece_on(checker));
    const bool oneChecker = popcount(checkers) == 1;
    const Bitboard occ = b.occupied() ^ kingBB;
    const Bitboard rooks = b.pieces(att, ROOK), bishops = b.pieces(att, BISHOP);
    const Bitboard queens = b.pieces(att, QUEEN), knights = b.pieces(att, KNIGHT);
    const Bitboard guards = attackers(b, checker, att);  // what protects the checking piece
    const Bitboard ownAround = neighbours(king) & b.pieces(def);
    const bool orthogonal = file_of(checker) == file_of(king) || rank_of(checker) == rank_of(king);
    const bool lastMoverChecks = L.to(last) == checker;

    // What a set of the attacker's pieces covers, seen through the king (a
    // square behind the king on a checking line is covered too).
    auto cover = [&](Bitboard pieces) {
        Bitboard c = 0;
        while (pieces) {
            const Square s = pop_lsb(pieces);
            c |= piece_attacks(b.piece_on(s), s, occ);
        }
        return c;
    };
    // Is this kind of piece needed: without it (the checker kept), would the
    // king have somewhere to go?
    auto needed = [&](PieceType t) {
        return (escapes & ~cover((b.pieces(att) & ~b.pieces(att, t)) | checkerBB)) != 0;
    };
    // Does one of our pieces stand on a square next to the king (guarded, so
    // the king can't take it)? Then that piece is part of the net too.
    const bool attackerNextToKing = (escapes & b.pieces(att)) != 0;
    const bool emptyEscape = (escapes & ~b.occupied()) != 0;

    // Epaulette mate: a check along a rank or file, and both squares beside
    // the king (across the line of the check) are taken.
    bool epaulette = false;
    if (oneChecker && (checkerType == ROOK || checkerType == QUEEN) && orthogonal) {
        const int step = file_of(checker) == file_of(king) ? 1 : 8;  // across a file: sideways
        const bool onEdge = step == 1 ? (file_of(king) == 0 || file_of(king) == 7) : (rank_of(king) == 0 || rank_of(king) == 7);
        if (!onEdge && b.piece_on(Square(king - step)) != NO_PIECE && b.piece_on(Square(king + step)) != NO_PIECE) {
            add(out, Motif::EPAULETTE_MATE, last, checker, kingBB);
            epaulette = true;
        }
    }

    // Pillsbury's mate: a rook mates, and a bishop is needed to cover an
    // escape square.
    if ((checkers & rooks) && needed(BISHOP) && !attackerNextToKing)
        add(out, Motif::PILLSBURYS_MATE, last, lsb(checkers & rooks), kingBB);

    // Morphy's mate: a bishop mates, and a rook covers an escape square.
    if (oneChecker && checkerType == BISHOP && (cover(rooks) & escapes) && !attackerNextToKing)
        add(out, Motif::MORPHYS_MATE, last, checker, kingBB);

    // Opera mate: a rook moves next to the king to mate, guarded by a bishop.
    bool opera = false;
    if (oneChecker && checkerType == ROOK && lastMoverChecks && distance(checker, king) == 1
        && (guards & bishops) && emptyEscape) {
        add(out, Motif::OPERA_MATE, last, checker, kingBB);
        opera = true;
    }

    // Balestra mate: a bishop mates from a distance, and the queen covers the
    // rest: the two of them do it alone.
    if (oneChecker && checkerType == BISHOP && distance(checker, king) == 2
        && (escapes & ~cover(queens | checkerBB)) == 0 && (escapes & ~cover(checkerBB))
        && (escapes & ~cover(queens)))
        add(out, Motif::BALESTRA_MATE, last, checker, kingBB);

    // Corner mate: a knight mates a king in the corner, a rook or queen
    // fencing it in.
    if (oneChecker && checkerType == KNIGHT && (king == A1 || king == H1 || king == A8 || king == H8)
        && (cover(rooks | queens) & escapes & ~cover(checkerBB)))
        add(out, Motif::CORNER_MATE, last, checker, kingBB);

    // Triangle mate: queen and rook, both diagonally next to the king, on one
    // rank or file with one square between them; the queen mates, guarded by
    // the rook.
    bool triangle = false;
    if (oneChecker && checkerType == QUEEN && distance(checker, king) == 1 && !orthogonal && (guards & rooks)) {
        Bitboard rs = rooks & neighbours(king) & guards;
        while (rs) {
            const Square r = pop_lsb(rs);
            if (file_of(r) == file_of(king) || rank_of(r) == rank_of(king)) continue;
            const bool sameRank = rank_of(checker) == rank_of(r) && std::abs(file_of(checker) - file_of(r)) == 2;
            const bool sameFile = file_of(checker) == file_of(r) && std::abs(rank_of(checker) - rank_of(r)) == 2;
            if (sameRank || sameFile) {
                add(out, Motif::TRIANGLE_MATE, last, checker, kingBB | square_bb(r));
                triangle = true;
            }
        }
    }

    // Swallow's tail: the queen mates from right next to the king (on its
    // rank or file), and the two squares diagonally behind the king are its
    // own pieces, like the two points of a tail.
    if (oneChecker && checkerType == QUEEN && distance(checker, king) == 1 && orthogonal && !epaulette
        && popcount(ownAround) < 3 && !(neighbours(checker) & bishops)) {
        const int df = file_of(king) - file_of(checker), dr = rank_of(king) - rank_of(checker);
        const int bf = file_of(king) + df, br = rank_of(king) + dr;  // one step further from the queen
        int own = 0;
        for (int side : {-1, 1}) {
            const int f = df == 0 ? bf + side : bf, r = dr == 0 ? br + side : br;
            if (f < 0 || f > 7 || r < 0 || r > 7) continue;
            const Piece p = b.piece_on(make_square(f, r));
            if (p != NO_PIECE && color_of(p) == def) ++own;
        }
        if (own == 2) add(out, Motif::SWALLOWSTAIL_MATE, last, checker, kingBB);
    }

    // Blind swine mate: two rooks side by side next to the king, one of them
    // giving check.
    if (oneChecker && checkerType == ROOK && distance(checker, king) == 1
        && popcount(rooks & neighbours(king)) >= 2 && (rooks & neighbours(checker)))
        add(out, Motif::BLIND_SWINE_MATE, last, checker, kingBB | (rooks & neighbours(checker)));

    // Kill box mate: a rook next to the king and the queen two squares away
    // from it diagonally, with the king inside the 3 by 3 box they make.
    if (!epaulette && !opera && !triangle) {
        Bitboard rs = rooks & neighbours(king);
        while (rs) {
            const Square r = pop_lsb(rs);
            Bitboard qs = queens;
            while (qs) {
                const Square q = pop_lsb(qs);
                if (std::abs(file_of(q) - file_of(r)) != 2 || std::abs(rank_of(q) - rank_of(r)) != 2) continue;
                const bool inside = file_of(king) >= std::min(file_of(q), file_of(r)) && file_of(king) <= std::max(file_of(q), file_of(r))
                    && rank_of(king) >= std::min(rank_of(q), rank_of(r)) && rank_of(king) <= std::max(rank_of(q), rank_of(r));
                if (inside) add(out, Motif::KILL_BOX_MATE, last, r, kingBB | square_bb(q));
            }
        }
    }

    // Vukovic mate: a rook mates from next to a king on the edge, guarded by
    // another piece, and a knight beside the rook covers an escape square.
    if (oneChecker && checkerType == ROOK && distance(checker, king) == 1 && guards && !epaulette
        && (file_of(king) == 0 || file_of(king) == 7 || rank_of(king) == 0 || rank_of(king) == 7)
        && !(neighbours(checker) & rooks)) {
        const Bitboard ks = knights & neighbours(checker);
        if (cover(ks) & escapes & ~cover(checkerBB))
            add(out, Motif::VUKOVIC_MATE, last, checker, kingBB);
    }
}

// The mating patterns. The classic ones are named alone (the first that
// fits, in this order), because the most specific name is best; the others
// (find_more_mates) only when none of them fits.
void find_mates(const Line& L, Found& out) {
    if (!L.ends_in_mate()) return;
    const int last = L.size() - 1;
    const Board& b = L.final();
    const Color def = L.defender, att = L.attacker;
    const Square king = b.king_square(def);
    const Bitboard checkers = b.checkers();
    add(out, Motif::MATE, last, L.to(last), square_bb(king));

    // Smothered: a knight mates a king boxed in by its own pieces.
    {
        Bitboard knights = checkers & b.pieces(KNIGHT);
        if (knights && (neighbours(king) & ~b.pieces(def)) == 0) {
            add(out, Motif::SMOTHERED_MATE, last, lsb(knights), square_bb(king));
            return;
        }
    }

    // Back rank: a rook or queen mates along the back rank, and the king's
    // own pieces block the squares in front of it.
    {
        const int backRank = def == WHITE ? 0 : 7;
        const int forward = def == WHITE ? 1 : -1;
        if (rank_of(king) == backRank) {
            bool blocked = true;
            for (int df = -1; df <= 1; ++df) {
                const int f = file_of(king) + df;
                if (f < 0 || f > 7) continue;
                const Square s = make_square(f, backRank + forward);
                const Piece p = b.piece_on(s);
                if (p == NO_PIECE || color_of(p) != def || attackers(b, s, att)) blocked = false;
            }
            Bitboard onRank = checkers;
            bool checkerOnRank = false;
            while (onRank)
                if (rank_of(pop_lsb(onRank)) == backRank) checkerOnRank = true;
            if (blocked && checkerOnRank) {
                add(out, Motif::BACK_RANK_MATE, last, lsb(checkers), square_bb(king));
                return;
            }
        }
    }

    const Square lastTo = L.to(last);
    const PieceType lastType = type_of(L.landed(last));

    // Anastasia's mate: king on the edge file, held in by its own piece next
    // to it, a knight three files in covering the escape squares, and a rook
    // or queen mating along the edge file.
    if ((file_of(king) == 0 || file_of(king) == 7) && rank_of(king) != 0 && rank_of(king) != 7
        && (lastType == ROOK || lastType == QUEEN) && file_of(lastTo) == file_of(king)) {
        const int inward = file_of(king) == 0 ? 1 : -1;
        const Square beside = make_square(file_of(king) + inward, rank_of(king));
        const Square knightSq = make_square(file_of(king) + 3 * inward, rank_of(king));
        const Piece besidePiece = b.piece_on(beside);
        if (besidePiece != NO_PIECE && color_of(besidePiece) == def
            && b.piece_on(knightSq) == make_piece(att, KNIGHT)) {
            add(out, Motif::ANASTASIA_MATE, last, lastTo, square_bb(king));
            return;
        }
    }

    // Hook mate: a rook next to the king, guarded by a knight that is guarded by a pawn.
    if (lastType == ROOK && distance(lastTo, king) == 1) {
        Bitboard knights = attackers(b, lastTo, att) & b.pieces(att, KNIGHT) & neighbours(king);
        while (knights) {
            const Square n = pop_lsb(knights);
            if (attackers(b, n, att) & b.pieces(att, PAWN)) {
                add(out, Motif::HOOK_MATE, last, lastTo, square_bb(king));
                break;
            }
        }
    }

    // Arabian mate: king in the corner, a rook next to it, guarded by a
    // knight two squares away diagonally.
    if ((king == A1 || king == H1 || king == A8 || king == H8) && lastType == ROOK && distance(lastTo, king) == 1) {
        Bitboard knights = attackers(b, lastTo, att) & b.pieces(att, KNIGHT);
        while (knights) {
            const Square n = pop_lsb(knights);
            if (std::abs(file_of(n) - file_of(king)) == 2 && std::abs(rank_of(n) - rank_of(king)) == 2) {
                add(out, Motif::ARABIAN_MATE, last, lastTo, square_bb(king));
                break;
            }
        }
    }

    // Two bishops do all the work: every square around the king (and the
    // king's own) is attacked by bishops only, or not at all.
    {
        const Bitboard bishops = b.pieces(att, BISHOP);
        if (popcount(bishops) >= 2) {
            bool onlyBishops = true;
            Bitboard zone = neighbours(king) | square_bb(king);
            while (zone && onlyBishops) {
                const Square s = pop_lsb(zone);
                const Bitboard a = attackers(b, s, att);
                if (a & ~bishops) onlyBishops = false;
            }
            if (onlyBishops) {
                Bitboard bb = bishops;
                const Square b1 = pop_lsb(bb), b2 = pop_lsb(bb);
                const bool b1Left = file_of(b1) < file_of(king), b2Right = file_of(b2) > file_of(king);
                // Bishops on both sides of the king's file: Boden's mate (criss-cross).
                add(out, b1Left == b2Right ? Motif::BODEN_MATE : Motif::DOUBLE_BISHOP_MATE, last, lastTo, square_bb(king));
                return;
            }
        }
    }

    // Dovetail mate: the queen, diagonally next to the king, covers every
    // escape by itself; the king's own pieces block the rest.
    if (lastType == QUEEN && distance(lastTo, king) == 1 && file_of(lastTo) != file_of(king)
        && rank_of(lastTo) != rank_of(king) && file_of(king) != 0 && file_of(king) != 7
        && rank_of(king) != 0 && rank_of(king) != 7) {
        bool fits = true;
        Bitboard around = neighbours(king) & ~square_bb(lastTo);
        while (around && fits) {
            const Square s = pop_lsb(around);
            const Bitboard a = attackers(b, s, att);
            if (a & ~square_bb(lastTo)) fits = false;                    // something else helps
            else if (a && b.piece_on(s) != NO_PIECE) fits = false;       // the queen covers an occupied square
        }
        if (fits) {
            add(out, Motif::DOVETAIL_MATE, last, lastTo, square_bb(king));
            return;
        }
    }
    find_more_mates(L, out);
}

// ---------------------------------------------------------------------------
// Tactics
// ---------------------------------------------------------------------------

// Fork: one move attacks two or more enemy pieces at once, and they can't all
// be saved. A piece counts as a target if it's worth more than the forking
// piece (the king always is: that's check), or if it's undefended and can't
// just take the forking piece. Pawns aren't counted as targets, and a forking
// piece that can simply be taken doesn't fork anything.
void find_forks(const Line& L, Found& out) {
    for (int i = L.first; i < L.size() - 1; i += 2) {
        const Board& b = L.after(i);
        const Square s = L.to(i);
        const Piece forker = b.piece_on(s);
        if (is_in_bad_spot(b, s)) continue;
        Bitboard targets = 0;
        Bitboard attacked = attacks_from(b, s) & b.pieces(L.defender) & ~b.pieces(PAWN);
        const Bitboard hitBack = attackers(b, s, L.defender);
        while (attacked) {
            const Square t = pop_lsb(attacked);
            if (king_value(b.piece_on(t)) > king_value(forker)
                || (is_hanging(b, t) && !has(hitBack, t)))
                targets |= square_bb(t);
        }
        if (popcount(targets) >= 2) {
            add(out, Motif::FORK, i, s, targets);
            return;
        }
    }
}

// The attacker's slider that pins the piece on s to its king, or NO_SQUARE.
Square pinner_of(const Board& b, Square s) {
    const Color own = color_of(b.piece_on(s));
    const Square king = b.king_square(own);
    Bitboard sliders = b.pieces(opposite(own)) & line_bb(king, s);
    while (sliders) {
        const Square x = pop_lsb(sliders);
        const Piece p = b.piece_on(x);
        if (!is_slider(p)) continue;
        if ((between_bb(king, x) & b.occupied()) != square_bb(s)) continue;
        if (!has(between_bb(king, x), s)) continue;
        const bool diagonal = file_of(king) != file_of(x) && rank_of(king) != rank_of(x);
        if (type_of(p) == QUEEN || (diagonal ? type_of(p) == BISHOP : type_of(p) == ROOK)) return x;
    }
    return NO_SQUARE;
}

// Pin: an enemy piece can't move off the line between its king and one of
// our bishops, rooks or queens, and that costs it: either it can't take a
// piece it attacks (one worth more than itself, or an undefended one), or it
// is attacked along the line and can't run away.
void find_pins(const Line& L, Found& out) {
    for (int i = L.first; i < L.size(); i += 2) {
        const Board& b = L.after(i);
        Bitboard pinned = b.pinned_pieces(L.defender);
        while (pinned) {
            const Square p = pop_lsb(pinned);
            const Square pinner = pinner_of(b, p);
            const Square king = b.king_square(L.defender);
            const Bitboard ray = line_bb(king, p);
            const Piece pinnedPiece = b.piece_on(p);
            bool costs = false;

            // It can't take what it attacks off the line.
            Bitboard victims = attacks_from(b, p) & b.pieces(L.attacker) & ~ray;
            while (victims && !costs) {
                const Square v = pop_lsb(victims);
                if (king_value(b.piece_on(v)) > king_value(pinnedPiece) || is_hanging(b, v)) costs = true;
            }

            // It's attacked along the line and can't step off it.
            Bitboard onRay = attackers(b, p, L.attacker) & ray;
            while (onRay && !costs) {
                const Square a = pop_lsb(onRay);
                if (value(pinnedPiece) > value(b.piece_on(a))) { costs = true; break; }
                if (is_hanging(b, p) && !has(attacks_from(b, p), a)) {
                    // ... and it would like to: it has a move off the line.
                    MoveList moves;
                    generate_pseudo_legal_moves(b, moves);
                    for (Move m : moves)
                        if (m.from() == p && !has(ray, m.to())) { costs = true; break; }
                }
            }
            if (costs) {
                add(out, Motif::PIN, i, pinner, square_bb(p) | square_bb(king));
                return;
            }
        }
    }
}

// Skewer: we attack a valuable piece; it moves out of the way, and we take
// the piece behind it, on the same line, with the same bishop, rook or queen.
void find_skewers(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i) || !is_slider(L.mover(i))) continue;
        if (is_checkmate(L.after(i))) continue;
        const int op = i - 1;
        if (!has(between_bb(L.from(i), L.to(i)), L.from(op))) continue;
        if (L.to(op) == L.to(i)) continue;
        const Piece fled = L.landed(op);
        if (king_value(fled) > king_value(L.captured(i)) && is_in_bad_spot(L.before(i), L.to(i))) {
            add(out, Motif::SKEWER, i - 2, L.from(i), square_bb(L.from(op)) | square_bb(L.to(i)));
            return;
        }
    }
}

// Discovered attack: a piece moves out of the way of one of our bishops,
// rooks or queens, which then attacks through. Either it's check, or the
// piece behind takes something on the next move.
//
// A discovered check is named too. A double check (both pieces give check)
// is a discovered check, but it's named for itself (see find_double_check),
// not as a discovered attack.
void find_discovered(const Line& L, Found& out) {
    for (int i = L.first; i < L.size(); i += 2) {
        const Bitboard checkers = L.after(i).checkers();
        const Bitboard uncovered = checkers & ~square_bb(L.to(i));
        if (uncovered) {
            const Bitboard king = square_bb(L.after(i).king_square(L.defender));
            add(out, Motif::DISCOVERED_CHECK, i, lsb(uncovered), king);
            if (popcount(checkers) == 1) {
                add(out, Motif::DISCOVERED_ATTACK, i, lsb(uncovered), king);
                return;
            }
        }
    }
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i)) continue;
        if (L.to(i - 1) == L.to(i)) return;  // a recapture, not a discovery
        const int prev = i - 2;
        if (has(between_bb(L.from(i), L.to(i)), L.from(prev)) && L.to(prev) != L.to(i)
            && L.to(prev) != L.from(i) && !L.is_castling(prev)) {
            add(out, Motif::DISCOVERED_ATTACK, prev, L.from(i), square_bb(L.to(i)));
            return;
        }
    }
}

void find_double_check(const Line& L, Found& out) {
    for (int i = L.first; i < L.size(); i += 2)
        if (popcount(L.after(i).checkers()) >= 2) {
            add(out, Motif::DOUBLE_CHECK, i, L.to(i), square_bb(L.after(i).king_square(L.defender)));
            return;
        }
}

// Hanging piece: the first move just takes a piece that nobody defends
// (not a pawn, and not a piece that just took one of ours of the same worth:
// that's a trade), and we keep what we took.
void find_hanging(const Line& L, Found& out) {
    const int i = L.first;
    if (!L.valid(i) || !L.is_capture(i)) return;
    const Piece victim = L.captured(i);
    if (type_of(victim) == PAWN) return;
    const Board& b = L.before(i);
    if (L.moves[i].flag() != EP_CAPTURE && !is_hanging(b, L.to(i))) return;
    if (L.valid(i - 1) && L.to(i - 1) == L.to(i) && value(L.captured(i - 1)) >= value(victim)) return;
    if (L.size() >= i + 3) {
        // We keep it: after the defender's reply and our answer, we are
        // still as far ahead (a queen trade in between changes nothing).
        if (material_diff(L.after(i + 2), L.attacker) < material_diff(L.after(i), L.attacker)) return;
    }
    add(out, Motif::HANGING_PIECE, i, L.to(i), square_bb(L.to(i)));
}

// Trapped piece: an enemy piece has nowhere safe to go, and we take it.
void find_trapped(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i) || type_of(L.captured(i)) == PAWN) continue;
        Square s = L.to(i);
        if (L.to(i - 1) == s) s = L.from(i - 1);  // it tried to move away: was it trapped where it stood?
        if (is_trapped(L.before(i - 1), s)) {
            add(out, Motif::TRAPPED_PIECE, i - 2, NO_SQUARE, square_bb(s));
            return;
        }
    }
}

// Sacrifice: at some point we are two pawns or more down from where we
// started (counted after our own move, from our second move on), on the way
// to winning. A sacrifice of material that the defender gets back by
// promoting isn't ours, so lines where the defender promotes don't count.
void find_sacrifice(const Line& L, Found& out) {
    if (!L.valid(L.first)) return;
    const int start = material_diff(L.before(L.first), L.attacker);
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (material_diff(L.after(i), L.attacker) <= start - 200) {
            for (int j = L.first + 1; j < L.size(); j += 2)
                if (L.moves[j].is_promotion()) return;
            // The sacrifice is the first of our moves after which (once the
            // defender has taken) we were down.
            int sac = i;
            for (int k = L.first; k < i; k += 2)
                if (material_diff(L.after(k + 1), L.attacker) <= start - 200) { sac = k; break; }
            add(out, Motif::SACRIFICE, sac, L.to(sac));
            return;
        }
    }
}

// X-ray: we take on a square, the defender takes back with a piece that was
// standing between our next capturer and that square, and our capturer takes
// back through where that piece stood.
void find_x_ray(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i)) continue;
        const int op = i - 1, prev = i - 2;
        if (L.to(op) != L.to(i) || L.is_king_move(op)) continue;
        if (L.to(prev) != L.to(i)) continue;
        if (has(between_bb(L.from(i), L.to(i)), L.from(op))) {
            add(out, Motif::X_RAY, i, L.from(i), square_bb(L.to(i)));
            return;
        }
    }
}

// Deflection: our move forces a defender away (it takes our piece, or has to
// answer a check), and then we use a square it was guarding.
void find_deflection(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i) && !L.moves[i].is_promotion()) continue;
        // Taking something worth more than the capturing piece: then the
        // piece already attacked it, and the earlier move was a fork or a
        // plain threat, not a deflection.
        if (L.is_capture(i) && king_value(L.captured(i)) > king_value(L.mover(i))) continue;
        const int op = i - 1, prev = i - 2;
        // The bait: not a capture that won something by itself. (Lichess's
        // rule: what it took is worth less than the taker's type number,
        // pawn 1 ... king 6, in pawns.)
        if (L.is_capture(prev) && value(L.captured(prev)) / 100 >= int(type_of(L.mover(prev))) + 1) continue;
        if (L.to(i) == L.to(op) || L.to(i) == L.to(prev)) continue;
        if (L.to(op) != L.to(prev) && !L.gives_check(prev)) continue;
        // The defender guarded our target square from where it stood ...
        const Board& b1 = L.after(prev);
        const bool guarded = has(attacks_from(b1, L.from(op)), L.to(i))
            || (L.moves[i].is_promotion() && file_of(L.from(op)) == file_of(L.to(i)) && has(attacks_from(b1, L.from(op)), L.from(i)));
        if (!guarded) continue;
        // ... and doesn't any more from where it went.
        if (has(attacks_from(L.after(op), L.to(op)), L.to(i))) continue;
        add(out, Motif::DEFLECTION, prev, L.to(prev), square_bb(L.from(op)));
        return;
    }
}

// Attraction: we give up a piece to lure the king, queen or rook onto a
// square, then attack it there.
void find_attraction(const Line& L, Found& out) {
    for (int i = L.first; i + 2 < L.size(); i += 2) {
        const int op = i + 1;
        if (L.to(op) != L.to(i)) continue;
        const PieceType lured = type_of(L.mover(op));
        if (lured != KING && lured != QUEEN && lured != ROOK) continue;
        const int next = i + 2;
        if (!has(attacks_from(L.after(next), L.to(next)), L.to(i))) continue;
        if (lured == KING || (L.valid(i + 4) && L.to(i + 4) == L.to(i))) {
            add(out, Motif::ATTRACTION, i, L.to(i), square_bb(L.to(i)));
            return;
        }
    }
}

// Capturing the defender: we take the piece that guarded something, and
// then take (or mate on) what it guarded.
void find_capturing_defender(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        const bool mate = is_checkmate(L.after(i));
        if (!mate) {
            if (!L.is_capture(i) || L.is_king_move(i)) continue;
            if (king_value(L.captured(i)) > king_value(L.mover(i))) continue;  // that would be a plain win
            if (!is_hanging(L.before(i), L.to(i))) continue;
            if (L.to(i - 1) == L.to(i)) continue;
        }
        const int prev = i - 2;
        if (L.gives_check(prev) || L.to(prev) == L.from(i)) continue;
        if (!L.is_capture(prev)) continue;
        const Board& b0 = L.before(prev);
        if (b0.in_check()) continue;
        const Square defenderSq = L.to(prev);
        if (has(attacks_from(b0, defenderSq), L.to(i))) {
            add(out, Motif::CAPTURING_DEFENDER, prev, L.to(prev), square_bb(L.to(i)));
            return;
        }
    }
}

// Interference: we put a piece between an enemy piece and what it defends,
// and then take what it defended. (Also when the defender's own move gets in
// the way.)
void find_interference(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i)) continue;
        const Board& b = L.before(i);
        if (!is_hanging(b, L.to(i))) continue;
        // The defender blocked its own piece.
        {
            const Bitboard defenders = attackers(L.after(i - 2), L.to(i), L.defender);
            if (defenders) {
                const Square d = lsb(defenders);
                if (is_slider(L.after(i - 2).piece_on(d)) && has(between_bb(d, L.to(i)), L.to(i - 1))) {
                    add(out, Motif::INTERFERENCE, i - 2, L.to(i - 1), square_bb(L.to(i)));
                    return;
                }
            }
        }
        // We blocked it.
        if (L.to(i - 1) == L.to(i)) continue;
        const Bitboard defenders = attackers(L.before(i - 2), L.to(i), L.defender);
        if (!defenders) continue;
        const Square d = lsb(defenders);
        if (is_slider(L.before(i - 2).piece_on(d)) && has(between_bb(d, L.to(i)), L.to(i - 2))) {
            add(out, Motif::INTERFERENCE, i - 2, L.to(i - 2), square_bb(L.to(i)));
            return;
        }
    }
}

// Intermezzo (in-between move): the defender takes something, and instead of
// taking back at once we first play another move (often a check), and take
// back after.
void find_intermezzo(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        if (!L.is_capture(i)) continue;
        const int op = i - 1, prev = i - 2, theirs = i - 3;
        if (has(attackers(L.after(prev), L.to(i), L.defender), L.from(op))) continue;
        if (L.to(prev) == L.to(i)) return;
        if (!L.valid(theirs) || !L.is_capture(theirs) || L.to(theirs) != L.to(i)) return;
        // We could have taken back straight away.
        MoveList moves;
        generate_legal_moves(L.before(prev), moves);
        for (Move m : moves)
            if (m.from() == L.from(i) && m.to() == L.to(i)) {
                add(out, Motif::INTERMEZZO, prev, L.to(prev), square_bb(L.to(i)));
                return;
            }
        return;
    }
}

// Clearance: we move a piece out of the way (often giving it up) so that a
// bishop, rook or queen can use the square or the line it was on.
void find_clearance(const Line& L, Found& out) {
    for (int i = L.first + 2; i < L.size(); i += 2) {
        // (A pawn promoting to a queen counts: it arrives as a queen.)
        if (L.is_capture(i) || !is_slider(L.landed(i))) continue;
        const int prev = i - 2;
        if (L.moves[prev].is_promotion()) continue;
        if (L.to(prev) == L.from(i) || L.to(prev) == L.to(i)) continue;
        if (L.before(i).in_check()) continue;
        if (L.gives_check(i) && L.is_king_move(i - 1)) continue;
        if (L.from(prev) != L.to(i) && !has(between_bb(L.from(i), L.to(i)), L.from(prev))) continue;
        if (L.is_capture(prev) && !is_in_bad_spot(L.after(prev), L.to(prev))) continue;
        add(out, Motif::CLEARANCE, prev, L.to(prev), square_bb(L.from(prev)));
        return;
    }
}

// Collinear move: our bishop, rook or queen and an enemy one face each other
// on a line (each could take the other), and ours slides along that line
// instead of taking.
void find_collinear(const Line& L, Found& out) {
    for (int i = L.first; i < L.size(); i += 2) {
        if (L.is_capture(i) || !is_slider(L.mover(i))) continue;
        const Board& b = L.before(i);
        const Square o = L.from(i), d = L.to(i);
        Bitboard faced = attacks_from(b, o) & b.pieces(L.defender);
        while (faced) {
            const Square t = pop_lsb(faced);
            // They face each other: each attacks the other.
            if (!is_slider(b.piece_on(t)) || !has(attacks_from(b, t), o) || !has(line_bb(o, t), d)) continue;
            MoveList moves;
            generate_legal_moves(b, moves);
            for (Move m : moves)
                if (m.from() == o && m.to() == t) {
                    add(out, Motif::COLLINEAR_MOVE, i, d, square_bb(t));
                    return;
                }
        }
    }
}

// ---------------------------------------------------------------------------
// Kinds of moves
// ---------------------------------------------------------------------------

// Does the piece that moved attack any enemy piece from where it went?
bool threatens(const Line& L, int i) {
    return (attacks_from(L.after(i), L.to(i)) & L.after(i).pieces(L.defender)) != 0;
}

// Quiet move: a move in the middle of the line that doesn't check, capture,
// threaten anything, push a pawn far or move the king, yet is the only way.
void find_quiet(const Line& L, Found& out) {
    for (int i = L.first; i < L.size() - 1; i += 2) {
        if (L.gives_check(i) || L.before(i).in_check() || L.is_capture(i)) continue;
        if (threatens(L, i) || L.is_advanced_pawn_move(i) || L.is_king_move(i)) continue;
        add(out, Motif::QUIET_MOVE, i, L.to(i));
        return;
    }
}

// Defensive move: the line ends with a calm move that keeps what we have,
// or we get out of a check without checking or capturing.
void find_defensive(const Line& L, Found& out) {
    if (L.size() == 0) return;
    const int last = L.size() - 1;
    if (L.by_attacker(last) && legal_move_count(L.before(last)) >= 3 && !L.gives_check(last)
        && !L.is_capture(last) && !threatens(L, last) && !L.is_advanced_pawn_move(last)) {
        add(out, Motif::DEFENSIVE_MOVE, last, L.to(last));
        return;
    }
    for (int i = L.first; i < L.size(); i += 2) {
        if (L.gives_check(i) || L.is_capture(i) || legal_move_count(L.before(i)) < 3) return;
        if (L.before(i).in_check()) {
            add(out, Motif::DEFENSIVE_MOVE, i, L.to(i));
            return;
        }
    }
}

void find_move_kinds(const Line& L, Found& out) {
    for (int i = L.first; i < L.size(); i += 2) {
        if (L.is_very_advanced_pawn_move(i)) add(out, Motif::ADVANCED_PAWN, i, L.to(i));
        if (L.moves[i].is_promotion()) add(out, Motif::PROMOTION, i, L.to(i));
        if (L.moves[i].flag() == EP_CAPTURE) add(out, Motif::EN_PASSANT, i, L.to(i));
        if (L.is_castling(i)) add(out, Motif::CASTLING, i, L.to(i));
    }
    // Under-promotion: promoting to something less than a queen (a knight
    // that mates counts; a queen promotion that mates ends the question).
    for (int i = L.first; i < L.size(); i += 2) {
        const bool mates = is_checkmate(L.after(i));
        if (mates) {
            if (L.moves[i].is_promotion() && L.moves[i].promotion_type() == KNIGHT)
                add(out, Motif::UNDER_PROMOTION, i, L.to(i));
            break;
        }
        if (L.moves[i].is_promotion() && L.moves[i].promotion_type() != QUEEN) {
            add(out, Motif::UNDER_PROMOTION, i, L.to(i));
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Where the attack goes
// ---------------------------------------------------------------------------

// Exposed king: the defender's king has come forward with no pawns around
// it, and we hunt it with checks.
void find_exposed_king(const Line& L, Found& out) {
    if (!L.valid(L.first)) return;
    const Board& b = L.before(L.first);
    const Square king = b.king_square(L.defender);
    // How far up the board the king is, counted from the attacker's side:
    // 0 = the attacker's back rank, 7 = the defender's own back rank.
    const int fromAttacker = Line::relative_rank(king, L.attacker);
    if (fromAttacker < 5) return;  // only kings still near home: an attack on the castled king
    const int towardAttacker = L.defender == WHITE ? 1 : -1;  // "in front of" the defender's king
    const int f = file_of(king), r = rank_of(king);
    const Bitboard pawns = b.pieces(L.defender, PAWN);
    for (int df = -1; df <= 1; ++df) {
        const int ff = f + df;
        if (ff < 0 || ff > 7) continue;
        const int rr = r + towardAttacker;
        if (rr >= 0 && rr <= 7 && has(pawns, make_square(ff, rr))) return;
        if (df != 0 && has(pawns, make_square(ff, r))) return;
    }
    for (int i = L.first + 2; i < L.size() - 1; i += 2)
        if (L.gives_check(i)) {
            add(out, Motif::EXPOSED_KING, i, L.to(i), square_bb(king));
            return;
        }
}

// Kingside / queenside attack: the defender's king sits on its back rank on
// that side, the board is still full (not an endgame), and our moves (with
// checks and captures near the king) go there.
void find_side_attack(const Line& L, Found& out, bool kingside) {
    if (!L.valid(L.first)) return;
    const Board& start = L.before(L.first);  // after the setup move
    const int minPieces = kingside ? 20 : 18;
    if (popcount(start.occupied()) < minPieces) return;
    const Board& b = L.before(L.first);
    const Square king = b.king_square(L.defender);
    const int backRank = L.defender == WHITE ? 0 : 7;
    if (rank_of(king) != backRank) return;
    const int kf = file_of(king);
    // The king on g or h, or on a, b or c. (Lichess leaves out a white king
    // on a1, but not a black one on a8: that looks like a slip on their side,
    // so both count here. It's most of our disagreement with them on this.)
    if (kingside ? kf < 6 : kf > 2) return;
    const Square corner = make_square(kingside ? 7 : 0, backRank);
    int score = 0;
    bool checked = false;
    for (int i = L.first; i < L.size(); i += 2) {
        const int d = distance(L.to(i), corner);
        // A check counts, and so does a capture near the king (a move can
        // be both); a move far from the king counts against.
        if (L.gives_check(i)) { ++score; checked = true; }
        if (L.is_capture(i) && d <= 3) ++score;
        else if (d >= 5) --score;
    }
    if (checked && score >= 2)
        add(out, kingside ? Motif::KINGSIDE_ATTACK : Motif::QUEENSIDE_ATTACK, L.first, NO_SQUARE, square_bb(king));
}

// Attacking f2 or f7: taking on the weak square next to the uncastled king.
void find_f2_f7(const Line& L, Found& out) {
    for (int i = L.first; i < L.size(); i += 2) {
        if (!L.is_capture(i)) continue;
        if (L.to(i) != F2 && L.to(i) != F7) continue;
        const Square kingHome = L.to(i) == F2 ? E1 : E8;
        if (L.after(i).piece_on(kingHome) == make_piece(L.defender, KING))
            add(out, Motif::ATTACKING_F2_F7, i, L.to(i), square_bb(L.to(i)));
        return;
    }
}

}  // namespace

const char* motif_name(Motif m) {
    switch (m) {
        case Motif::MATE: return "Checkmate";
        case Motif::BACK_RANK_MATE: return "Back-rank mate";
        case Motif::SMOTHERED_MATE: return "Smothered mate";
        case Motif::ANASTASIA_MATE: return "Anastasia's mate";
        case Motif::HOOK_MATE: return "Hook mate";
        case Motif::ARABIAN_MATE: return "Arabian mate";
        case Motif::BODEN_MATE: return "Boden's mate";
        case Motif::DOUBLE_BISHOP_MATE: return "Double bishop mate";
        case Motif::DOVETAIL_MATE: return "Dovetail mate";
        case Motif::PILLSBURYS_MATE: return "Pillsbury's mate";
        case Motif::OPERA_MATE: return "Opera mate";
        case Motif::EPAULETTE_MATE: return "Epaulette mate";
        case Motif::CORNER_MATE: return "Corner mate";
        case Motif::SWALLOWSTAIL_MATE: return "Swallow's tail mate";
        case Motif::TRIANGLE_MATE: return "Triangle mate";
        case Motif::MORPHYS_MATE: return "Morphy's mate";
        case Motif::BLIND_SWINE_MATE: return "Blind swine mate";
        case Motif::KILL_BOX_MATE: return "Kill box mate";
        case Motif::VUKOVIC_MATE: return "Vukovic mate";
        case Motif::BALESTRA_MATE: return "Balestra mate";
        case Motif::DISCOVERED_CHECK: return "Discovered check";
        case Motif::COLLINEAR_MOVE: return "Collinear move";
        case Motif::FORK: return "Fork";
        case Motif::PIN: return "Pin";
        case Motif::SKEWER: return "Skewer";
        case Motif::DISCOVERED_ATTACK: return "Discovered attack";
        case Motif::DOUBLE_CHECK: return "Double check";
        case Motif::HANGING_PIECE: return "Hanging piece";
        case Motif::TRAPPED_PIECE: return "Trapped piece";
        case Motif::SACRIFICE: return "Sacrifice";
        case Motif::DEFLECTION: return "Deflection";
        case Motif::ATTRACTION: return "Attraction";
        case Motif::CAPTURING_DEFENDER: return "Capturing the defender";
        case Motif::INTERFERENCE: return "Interference";
        case Motif::CLEARANCE: return "Clearance";
        case Motif::X_RAY: return "X-ray attack";
        case Motif::INTERMEZZO: return "Intermezzo";
        case Motif::QUIET_MOVE: return "Quiet move";
        case Motif::DEFENSIVE_MOVE: return "Defensive move";
        case Motif::PROMOTION: return "Promotion";
        case Motif::UNDER_PROMOTION: return "Under-promotion";
        case Motif::ADVANCED_PAWN: return "Advanced pawn";
        case Motif::EN_PASSANT: return "En passant";
        case Motif::CASTLING: return "Castling";
        case Motif::EXPOSED_KING: return "Exposed king";
        case Motif::KINGSIDE_ATTACK: return "Kingside attack";
        case Motif::QUEENSIDE_ATTACK: return "Queenside attack";
        case Motif::ATTACKING_F2_F7: return "Attacking f2/f7";
        case Motif::COUNT: break;
    }
    return "?";
}

const char* motif_lichess_name(Motif m) {
    switch (m) {
        case Motif::MATE: return "mate";
        case Motif::BACK_RANK_MATE: return "backRankMate";
        case Motif::SMOTHERED_MATE: return "smotheredMate";
        case Motif::ANASTASIA_MATE: return "anastasiaMate";
        case Motif::HOOK_MATE: return "hookMate";
        case Motif::ARABIAN_MATE: return "arabianMate";
        case Motif::BODEN_MATE: return "bodenMate";
        case Motif::DOUBLE_BISHOP_MATE: return "doubleBishopMate";
        case Motif::DOVETAIL_MATE: return "dovetailMate";
        case Motif::PILLSBURYS_MATE: return "pillsburysMate";
        case Motif::OPERA_MATE: return "operaMate";
        case Motif::EPAULETTE_MATE: return "epauletteMate";
        case Motif::CORNER_MATE: return "cornerMate";
        case Motif::SWALLOWSTAIL_MATE: return "swallowstailMate";
        case Motif::TRIANGLE_MATE: return "triangleMate";
        case Motif::MORPHYS_MATE: return "morphysMate";
        case Motif::BLIND_SWINE_MATE: return "blindSwineMate";
        case Motif::KILL_BOX_MATE: return "killBoxMate";
        case Motif::VUKOVIC_MATE: return "vukovicMate";
        case Motif::BALESTRA_MATE: return "balestraMate";
        case Motif::DISCOVERED_CHECK: return "discoveredCheck";
        case Motif::COLLINEAR_MOVE: return "collinearMove";
        case Motif::FORK: return "fork";
        case Motif::PIN: return "pin";
        case Motif::SKEWER: return "skewer";
        case Motif::DISCOVERED_ATTACK: return "discoveredAttack";
        case Motif::DOUBLE_CHECK: return "doubleCheck";
        case Motif::HANGING_PIECE: return "hangingPiece";
        case Motif::TRAPPED_PIECE: return "trappedPiece";
        case Motif::SACRIFICE: return "sacrifice";
        case Motif::DEFLECTION: return "deflection";
        case Motif::ATTRACTION: return "attraction";
        case Motif::CAPTURING_DEFENDER: return "capturingDefender";
        case Motif::INTERFERENCE: return "interference";
        case Motif::CLEARANCE: return "clearance";
        case Motif::X_RAY: return "xRayAttack";
        case Motif::INTERMEZZO: return "intermezzo";
        case Motif::QUIET_MOVE: return "quietMove";
        case Motif::DEFENSIVE_MOVE: return "defensiveMove";
        case Motif::PROMOTION: return "promotion";
        case Motif::UNDER_PROMOTION: return "underPromotion";
        case Motif::ADVANCED_PAWN: return "advancedPawn";
        case Motif::EN_PASSANT: return "enPassant";
        case Motif::CASTLING: return "castling";
        case Motif::EXPOSED_KING: return "exposedKing";
        case Motif::KINGSIDE_ATTACK: return "kingsideAttack";
        case Motif::QUEENSIDE_ATTACK: return "queensideAttack";
        case Motif::ATTACKING_F2_F7: return "attackingF2F7";
        case Motif::COUNT: break;
    }
    return "?";
}

std::vector<Tactic> find_tactics(const Board& start, const std::vector<Move>& line, int firstAttackerMove) {
    std::vector<Tactic> out;
    if (firstAttackerMove < 0 || firstAttackerMove >= int(line.size())) return out;
    const Line L(start, line, firstAttackerMove);

    find_mates(L, out);
    find_forks(L, out);
    find_pins(L, out);
    find_skewers(L, out);
    find_discovered(L, out);
    find_double_check(L, out);
    find_hanging(L, out);
    find_trapped(L, out);
    find_sacrifice(L, out);
    find_deflection(L, out);
    find_attraction(L, out);
    find_capturing_defender(L, out);
    find_interference(L, out);
    find_clearance(L, out);
    find_x_ray(L, out);
    find_intermezzo(L, out);
    find_collinear(L, out);
    find_quiet(L, out);
    find_defensive(L, out);
    find_move_kinds(L, out);
    find_exposed_king(L, out);
    if (!has_motif(out, Motif::BACK_RANK_MATE) && !has_motif(out, Motif::FORK)) {
        find_side_attack(L, out, true);
        if (!has_motif(out, Motif::KINGSIDE_ATTACK)) find_side_attack(L, out, false);
    }
    find_f2_f7(L, out);
    return out;
}

bool motif_is_reliable(Motif m) {
    switch (m) {
        case Motif::CORNER_MATE: case Motif::SWALLOWSTAIL_MATE: case Motif::MORPHYS_MATE:
        case Motif::KILL_BOX_MATE: case Motif::VUKOVIC_MATE: case Motif::BALESTRA_MATE:
            return false;
        default:
            return true;
    }
}

bool has_motif(const std::vector<Tactic>& tactics, Motif m) {
    for (const Tactic& t : tactics)
        if (t.motif == m) return true;
    return false;
}
