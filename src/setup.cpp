#include "setup.h"

#include <algorithm>
#include <bit>
#include <sstream>

#include "bitboard.h"

namespace {

// Where the kings and rooks start, for each castling right.
struct CastlingHome {
    CastlingRight right;
    Square king, rook;
};
constexpr CastlingHome CASTLING_HOMES[] = {
    { WHITE_OO, E1, H1 }, { WHITE_OOO, E1, A1 }, { BLACK_OO, E8, H8 }, { BLACK_OOO, E8, A8 },
};

Bitboard pieces_of(const Setup& setup, Piece piece) {
    Bitboard found = 0;
    for (int s = 0; s < SQUARE_NB; ++s)
        if (setup.squares[s] == piece) found |= square_bb(Square(s));
    return found;
}

Bitboard occupied(const Setup& setup) {
    Bitboard found = 0;
    for (int s = 0; s < SQUARE_NB; ++s)
        if (setup.squares[s] != NO_PIECE) found |= square_bb(Square(s));
    return found;
}

// The pieces of color `by` that attack square s. The same trick as
// Board::attackers_to: stand on s and look outward with each kind of piece.
Bitboard attackers(const Setup& setup, Square s, Color by) {
    const Bitboard occ = occupied(setup);
    const auto own = [&](PieceType type) { return pieces_of(setup, make_piece(by, type)); };
    return (pawn_attacks(opposite(by), s) & own(PAWN))
         | (knight_attacks(s) & own(KNIGHT))
         | (king_attacks(s) & own(KING))
         | (bishop_attacks(s, occ) & (own(BISHOP) | own(QUEEN)))
         | (rook_attacks(s, occ) & (own(ROOK) | own(QUEEN)));
}

const char* side_name(Color c) { return c == WHITE ? "White" : "Black"; }

// The ranks, counted from 0, as seen from color c: its own first rank is 0.
int relative_rank(Color c, Square s) { return c == WHITE ? rank_of(s) : 7 - rank_of(s); }

constexpr Bitboard DARK_SQUARES = 0xAA55AA55AA55AA55ULL;  // a1, c1, ..., b2, d2, ...

// Too many pieces for one side, or "" if not.
std::string too_many(const Setup& setup, Color c) {
    const auto count = [&](PieceType type) { return std::popcount(pieces_of(setup, make_piece(c, type))); };
    const int pawns = count(PAWN);
    if (pawns > 8) return std::string(side_name(c)) + " has more than 8 pawns";
    if (count(PAWN) + count(KNIGHT) + count(BISHOP) + count(ROOK) + count(QUEEN) + count(KING) > 16)
        return std::string(side_name(c)) + " has more than 16 pieces";
    // Every piece beyond the ones each side starts with must be a pawn that
    // promoted, and a pawn that promoted is no longer there. Bishops count by
    // the color of their squares: a side starts with one on each.
    const Bitboard bishops = pieces_of(setup, make_piece(c, BISHOP));
    const int extra = std::max(0, count(QUEEN) - 1) + std::max(0, count(ROOK) - 2) + std::max(0, count(KNIGHT) - 2)
                    + std::max(0, std::popcount(bishops & DARK_SQUARES) - 1) + std::max(0, std::popcount(bishops & ~DARK_SQUARES) - 1);
    if (extra > 8 - pawns)
        return std::string(side_name(c)) + " has more queens, rooks, bishops or knights than its pawns could have promoted to";
    return "";
}

}  // namespace

Setup::Setup() { std::fill(std::begin(squares), std::end(squares), NO_PIECE); }

Setup setup_of(const Board& board) {
    Setup setup;
    for (int s = 0; s < SQUARE_NB; ++s) setup.squares[s] = board.piece_on(Square(s));
    setup.sideToMove = board.side_to_move();
    setup.castling = board.castling_rights();
    setup.epSquare = board.ep_square();
    return setup;
}

std::optional<Setup> read_setup(const std::string& fen) {
    std::istringstream ss(fen);
    std::string placement, side = "w", castling = "-", ep = "-";
    if (!(ss >> placement)) return std::nullopt;
    ss >> side >> castling >> ep;  // the rest may be missing

    // The pieces, from a8 on, as in Board::parse_fen, but without its rules
    // about kings and pawns.
    Setup setup;
    int file = 0, rank = 7;
    for (char c : placement) {
        if (c == '/') {
            if (file != 8 || rank == 0) return std::nullopt;
            --rank;
            file = 0;
        } else if (c >= '1' && c <= '8') {
            file += c - '0';
            if (file > 8) return std::nullopt;
        } else {
            const Piece p = piece_from_char(c);
            if (p == NO_PIECE || file > 7) return std::nullopt;
            setup.squares[make_square(file, rank)] = p;
            ++file;
        }
    }
    if (rank != 0 || file != 8) return std::nullopt;

    if (side == "w") setup.sideToMove = WHITE;
    else if (side == "b") setup.sideToMove = BLACK;
    else return std::nullopt;

    if (castling != "-") {
        for (char c : castling) {
            switch (c) {
                case 'K': setup.castling |= WHITE_OO; break;
                case 'Q': setup.castling |= WHITE_OOO; break;
                case 'k': setup.castling |= BLACK_OO; break;
                case 'q': setup.castling |= BLACK_OOO; break;
                default: return std::nullopt;
            }
        }
    }
    if (ep != "-") {
        setup.epSquare = square_from_string(ep);
        if (setup.epSquare == NO_SQUARE) return std::nullopt;
    }
    return setup;
}

std::string setup_fen(const Setup& setup) {
    std::string fen;
    for (int rank = 7; rank >= 0; --rank) {
        int empty = 0;
        for (int file = 0; file < 8; ++file) {
            const Piece p = setup.squares[make_square(file, rank)];
            if (p == NO_PIECE) {
                ++empty;
                continue;
            }
            if (empty) fen += char('0' + empty);
            empty = 0;
            fen += piece_to_char(p);
        }
        if (empty) fen += char('0' + empty);
        if (rank > 0) fen += '/';
    }
    fen += setup.sideToMove == WHITE ? " w " : " b ";

    const int castling = setup.castling & castling_possible(setup);
    if (castling & WHITE_OO) fen += 'K';
    if (castling & WHITE_OOO) fen += 'Q';
    if (castling & BLACK_OO) fen += 'k';
    if (castling & BLACK_OOO) fen += 'q';
    if (!castling) fen += '-';

    const std::vector<Square> ep = en_passant_squares(setup);
    const bool epPossible = std::find(ep.begin(), ep.end(), setup.epSquare) != ep.end();
    fen += ' ' + square_to_string(epPossible ? setup.epSquare : NO_SQUARE) + " 0 1";
    return fen;
}

int castling_possible(const Setup& setup) {
    int possible = NO_CASTLING;
    for (const CastlingHome& home : CASTLING_HOMES) {
        const Color c = home.king == E1 ? WHITE : BLACK;
        if (setup.squares[home.king] == make_piece(c, KING) && setup.squares[home.rook] == make_piece(c, ROOK))
            possible |= home.right;
    }
    return possible;
}

std::vector<Square> en_passant_squares(const Setup& setup) {
    const Color us = setup.sideToMove, them = opposite(us);
    const int forward = us == WHITE ? 8 : -8;  // towards the other side, in squares
    std::vector<Square> found;
    for (int file = 0; file < 8; ++file) {
        // Their pawn, two squares from where it started: on our fifth rank.
        const Square pawn = make_square(file, us == WHITE ? 4 : 3);
        if (setup.squares[pawn] != make_piece(them, PAWN)) continue;
        const Square passed = Square(pawn + forward), start = Square(pawn + 2 * forward);
        if (setup.squares[passed] != NO_PIECE || setup.squares[start] != NO_PIECE) continue;
        // One of ours next to it.
        const bool left = file > 0 && setup.squares[pawn - 1] == make_piece(us, PAWN);
        const bool right = file < 7 && setup.squares[pawn + 1] == make_piece(us, PAWN);
        if (left || right) found.push_back(passed);
    }
    return found;
}

std::string setup_problem(const Setup& setup) {
    // The kings.
    for (Color c : { WHITE, BLACK }) {
        const int kings = std::popcount(pieces_of(setup, make_piece(c, KING)));
        if (kings == 0) return std::string(side_name(c)) + " has no king";
        if (kings > 1) return std::string(side_name(c)) + " has more than one king";
    }
    const Square kings[2] = { lsb(pieces_of(setup, W_KING)), lsb(pieces_of(setup, B_KING)) };
    if (king_attacks(kings[WHITE]) & square_bb(kings[BLACK])) return "The kings can't stand next to each other";

    // The pawns.
    if ((pieces_of(setup, W_PAWN) | pieces_of(setup, B_PAWN)) & (RANK_1_BB | RANK_8_BB))
        return "A pawn can't stand on the first or the last rank";
    for (Color c : { WHITE, BLACK })
        if (std::string problem = too_many(setup, c); !problem.empty()) return problem;

    // Checks.
    const Color us = setup.sideToMove, them = opposite(us);
    if (attackers(setup, kings[them], us))
        return std::string(side_name(them)) + " is in check, so it must be " + side_name(them) + "'s turn";
    const Bitboard checkers = attackers(setup, kings[us], them);
    if (std::popcount(checkers) > 2)
        return std::string(side_name(us)) + " is in check from " + std::to_string(std::popcount(checkers))
             + " pieces at once, which no move can do";
    if (std::popcount(checkers) == 2) {
        const Bitboard longRange = pieces_of(setup, make_piece(them, BISHOP)) | pieces_of(setup, make_piece(them, ROOK))
                                 | pieces_of(setup, make_piece(them, QUEEN));
        if (!(checkers & longRange))
            return std::string(side_name(us)) + " is in check from two pieces that no single move could have both given check with";
    }

    // Anything else the engine can't take. (There shouldn't be anything
    // left, but this way an editor can never hand it a position it refuses.)
    Board board;
    if (!board.set_fen(setup_fen(setup))) return "This position can't happen in a game";
    return "";
}
