#pragma once

// Basic vocabulary of the engine: colors, pieces, squares and bitboards.
// Everything else (board, move generation, search) is built from these.

#include <cstdint>
#include <string>
#include <string_view>

// ---------------------------------------------------------------------------
// Bitboard: a 64-bit number where bit n stands for square n.
// A bit set to 1 means "something is on that square" (what that something is
// depends on which bitboard you are looking at: white pawns, black pieces, ...).
// ---------------------------------------------------------------------------
using Bitboard = std::uint64_t;

// ---------------------------------------------------------------------------
// Colors and piece types
// ---------------------------------------------------------------------------
enum Color : int { WHITE, BLACK };
constexpr int COLOR_NB = 2;

constexpr Color opposite(Color c) { return Color(c ^ 1); }  // WHITE <-> BLACK (0 <-> 1)

enum PieceType : int { PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING };
constexpr int PIECE_TYPE_NB = 6;

// A Piece is a color + type combined into one number 0..11:
// white pieces are 0..5, black pieces are 6..11 (same order as PieceType).
enum Piece : int {
    W_PAWN, W_KNIGHT, W_BISHOP, W_ROOK, W_QUEEN, W_KING,
    B_PAWN, B_KNIGHT, B_BISHOP, B_ROOK, B_QUEEN, B_KING,
    NO_PIECE
};
constexpr int PIECE_NB = 12;

constexpr Piece make_piece(Color c, PieceType pt) { return Piece(c * PIECE_TYPE_NB + pt); }
constexpr Color color_of(Piece p) { return Color(p / PIECE_TYPE_NB); }
constexpr PieceType type_of(Piece p) { return PieceType(p % PIECE_TYPE_NB); }

// The letter for each piece in FEN, indexed by Piece (uppercase = white).
constexpr std::string_view PIECE_CHARS = "PNBRQKpnbrqk";

inline char piece_to_char(Piece p) {
    return p == NO_PIECE ? ' ' : PIECE_CHARS[p];
}

inline Piece piece_from_char(char c) {
    auto i = PIECE_CHARS.find(c);
    return i == std::string_view::npos ? NO_PIECE : Piece(i);
}

// ---------------------------------------------------------------------------
// Squares
//
// Squares are numbered 0..63 starting at a1, going left to right along each
// rank, then up the board:
//
//   8 | 56 57 58 59 60 61 62 63
//   7 | 48 49 50 51 52 53 54 55
//   ...
//   2 |  8  9 10 11 12 13 14 15
//   1 |  0  1  2  3  4  5  6  7
//        a  b  c  d  e  f  g  h
//
// So square = rank * 8 + file, where file and rank both go 0..7.
// Moving "up" one rank is +8, moving "right" one file is +1.
// ---------------------------------------------------------------------------
enum Square : int {
    A1, B1, C1, D1, E1, F1, G1, H1,
    A2, B2, C2, D2, E2, F2, G2, H2,
    A3, B3, C3, D3, E3, F3, G3, H3,
    A4, B4, C4, D4, E4, F4, G4, H4,
    A5, B5, C5, D5, E5, F5, G5, H5,
    A6, B6, C6, D6, E6, F6, G6, H6,
    A7, B7, C7, D7, E7, F7, G7, H7,
    A8, B8, C8, D8, E8, F8, G8, H8,
    NO_SQUARE
};
constexpr int SQUARE_NB = 64;

constexpr Square make_square(int file, int rank) { return Square(rank * 8 + file); }
constexpr int file_of(Square s) { return s % 8; }  // 0 = a-file ... 7 = h-file
constexpr int rank_of(Square s) { return s / 8; }  // 0 = rank 1 ... 7 = rank 8

// "e4" -> E4. Returns NO_SQUARE if the text is not a valid square.
inline Square square_from_string(std::string_view str) {
    if (str.size() != 2) return NO_SQUARE;
    int file = str[0] - 'a';
    int rank = str[1] - '1';
    if (file < 0 || file > 7 || rank < 0 || rank > 7) return NO_SQUARE;
    return make_square(file, rank);
}

// E4 -> "e4". NO_SQUARE -> "-" (which is how FEN writes "no square").
inline std::string square_to_string(Square s) {
    if (s == NO_SQUARE) return "-";
    return { char('a' + file_of(s)), char('1' + rank_of(s)) };
}

// A bitboard with only square s set.
constexpr Bitboard square_bb(Square s) { return Bitboard{1} << s; }

// Masks for whole ranks and files. Rank 1 is the lowest 8 bits, and each
// rank up is the one below shifted by 8. The a-file is the lowest bit of
// every rank, and each file to the right is shifted by 1.
constexpr Bitboard RANK_1_BB = 0x00000000000000FFULL;
constexpr Bitboard RANK_2_BB = RANK_1_BB << 8;
constexpr Bitboard RANK_3_BB = RANK_1_BB << 16;
constexpr Bitboard RANK_4_BB = RANK_1_BB << 24;
constexpr Bitboard RANK_5_BB = RANK_1_BB << 32;
constexpr Bitboard RANK_6_BB = RANK_1_BB << 40;
constexpr Bitboard RANK_7_BB = RANK_1_BB << 48;
constexpr Bitboard RANK_8_BB = RANK_1_BB << 56;
constexpr Bitboard FILE_A_BB = 0x0101010101010101ULL;
constexpr Bitboard FILE_H_BB = FILE_A_BB << 7;

// ---------------------------------------------------------------------------
// Castling rights, stored as 4 bit flags packed into one int.
// e.g. KQkq = 1|2|4|8 = 15, and "only white can castle kingside" = 1.
// ---------------------------------------------------------------------------
enum CastlingRight : int {
    NO_CASTLING = 0,
    WHITE_OO    = 1,  // K: white kingside
    WHITE_OOO   = 2,  // Q: white queenside
    BLACK_OO    = 4,  // k: black kingside
    BLACK_OOO   = 8,  // q: black queenside
};
