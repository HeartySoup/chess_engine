#pragma once

#include <string>
#include <vector>

#include "bitboard.h"
#include "move.h"
#include "psqt.h"
#include "types.h"
#include "zobrist.h"

inline constexpr char START_FEN[] = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

// A complete chess position.
//
// The pieces are stored twice, in two different shapes, because each shape
// answers a different question quickly:
//   - bitboards ("where are all the white knights?")  -> fast move generation
//   - mailbox, a 64-entry array ("what is on e4?")    -> fast lookups
// Because the same information lives in two places, every change to the
// pieces must go through put_piece() / remove_piece() so the two can never
// disagree.
class Board {
public:
    Board();  // sets up the standard starting position

    // Load a position from FEN. If the FEN is invalid, returns false and
    // leaves the board exactly as it was.
    bool set_fen(const std::string& fen);

    // Write the position back out as FEN.
    std::string fen() const;

    // ASCII diagram plus the rest of the position, for debugging.
    std::string to_string() const;

    // --- Questions you can ask the board ---
    Piece piece_on(Square s) const { return mailbox[s]; }
    Bitboard pieces(Piece p) const { return byPiece[p]; }
    Bitboard pieces(Color c, PieceType pt) const { return byPiece[make_piece(c, pt)]; }
    Bitboard pieces(Color c) const { return byColor[c]; }
    Bitboard pieces(PieceType pt) const {  // both colors, e.g. pieces(ROOK) = all rooks
        return byPiece[make_piece(WHITE, pt)] | byPiece[make_piece(BLACK, pt)];
    }
    Bitboard occupied() const { return byColor[WHITE] | byColor[BLACK]; }
    Square king_square(Color c) const { return lsb(pieces(c, KING)); }

    // --- Attacks ---
    // Every piece, of either color, that attacks square s.
    Bitboard attackers_to(Square s) const { return attackers_to(s, occupied()); }
    // The same, but with bishops, rooks and queens blocked as if the occupied
    // squares were `occ`. Used to ask "what if a piece weren't here?"
    Bitboard attackers_to(Square s, Bitboard occ) const;
    // Pieces of color c that are pinned: each stands alone between c's king
    // and an enemy bishop, rook or queen, so moving it off that line would
    // expose the king.
    Bitboard pinned_pieces(Color c) const;
    // Does any piece of color `by` attack square s?
    bool is_attacked(Square s, Color by) const;
    // The enemy pieces giving check to the side to move (empty if not in check).
    Bitboard checkers() const;
    bool in_check() const { return checkers() != 0; }

    Color side_to_move() const { return sideToMove; }
    int castling_rights() const { return castling; }
    Square ep_square() const { return epSquare; }
    int halfmove_clock() const { return halfmoveClock; }
    int fullmove_number() const { return fullmoveNumber; }

    // --- Running totals for evaluation ---
    // put_piece and remove_piece keep these up to date as pieces come and
    // go, so evaluation never has to add up the whole board.
    // The value and square bonus of every piece, added up (PSQT in psqt.h),
    // from White's view: plus is good for White.
    Score psq_score() const { return psq; }
    // How much material is left, from PHASE_MAX (24) at the start down to 0
    // with only kings and pawns. See PHASE_WEIGHT in psqt.h.
    int game_phase() const { return phase; }

    // --- The position's key (Zobrist hashing, see zobrist.h) ---
    // A 64-bit fingerprint: the same position always has the same key, and
    // different positions (almost) never do. Kept up to date as moves are
    // made, like the evaluation totals.
    Key key() const { return zobristKey; }
    // The same key, added up from scratch. Slower; for tests and the `key` command.
    Key key_from_scratch() const;
    // Could the side to move capture en passant right now (ignoring pins)?
    // Only then is the en passant square part of the key. After 1. e4 with
    // no black pawn on d4 or f4, nobody can take on e3, so the position is
    // the same as one where that pawn arrived on e4 earlier.
    bool en_passant_possible() const;

    // --- Repetition ---
    // How many times this exact position (same pieces, side to move,
    // castling and en passant rights) occurred earlier in the game.
    // 2 means this is the third time: a draw by threefold repetition.
    int repetitions() const;
    // For search: should this position be scored as a draw by repetition?
    // `searchPly` = how many of the moves played so far are the search's own
    // (the rest are the real game, before the search began). True if it
    // repeats a position from inside the search, or if it's the third time
    // counting the real game. See board.cpp for why.
    bool is_repetition(int searchPly) const;

    // --- Making and taking back moves ---
    // Plays a move. It must be at least pseudo-legal in this position.
    void make_move(Move m);
    // Takes back the last move played with make_move, restoring the position exactly.
    void undo_move();
    // How many moves have been played since the position was set up (= how many can be undone).
    int moves_made() const { return int(history.size()); }
    // The most recent move played. Only call it if moves_made() > 0.
    Move last_move() const { return history.back().move; }

    // "Passing": the turn goes to the other side and nothing else moves. Not a
    // legal chess move; the search uses it for null-move pruning. It shows up
    // as the null move in last_move(). Never call it while in check.
    void make_null_move();
    void undo_null_move();
    // Does this side have anything besides pawns and its king? Positions with
    // only kings and pawns are where zugzwang is common: having to move is a
    // disadvantage, so "passing" would be unrealistically good.
    bool has_non_pawn_material(Color c) const {
        return (pieces(c) & ~pieces(c, PAWN) & ~pieces(c, KING)) != 0;
    }

    // --- Draws by material ---
    // Neither side could ever checkmate, whatever anyone plays: king against
    // king, against king and one knight or bishop, or kings and bishops that
    // all stand on the same color of square. The game is a draw at once
    // (FIDE calls this a "dead position").
    bool is_insufficient_material() const;

private:
    void clear();
    void put_piece(Piece p, Square s);
    void remove_piece(Square s);
    void move_piece(Square from, Square to);
    bool parse_fen(const std::string& fen);
    // The part of the key that isn't pieces: castling rights, en passant, side to move.
    Key state_key() const;

    // Everything make_move changes that undo_move can't work out on its own.
    // (Where the piece came from and went to is in the move itself; what was
    // captured, or what the castling rights were, is not.)
    struct UndoInfo {
        Move move;
        Piece captured;     // NO_PIECE if nothing was captured
        int castling;
        Square epSquare;
        int halfmoveClock;
        Key key;            // the key before the move: also the list of earlier positions, for repetitions
    };
    std::vector<UndoInfo> history;  // one entry per move played, newest last

    // Piece placement
    Bitboard byPiece[PIECE_NB];   // one bitboard per piece, e.g. byPiece[W_KNIGHT]
    Bitboard byColor[COLOR_NB];   // all white pieces / all black pieces
    Piece mailbox[SQUARE_NB];     // what is on each square (NO_PIECE if empty)

    // The rest of the position
    Color sideToMove;
    int castling;        // CastlingRight flags OR'd together
    Square epSquare;     // square a pawn can capture onto en passant, or NO_SQUARE
    int halfmoveClock;   // moves since the last capture or pawn move (50-move rule)
    int fullmoveNumber;  // starts at 1, goes up after each black move

    // Running totals for evaluation (see psq_score and game_phase)
    Score psq;
    int phase;

    Key zobristKey;  // see key()
};
