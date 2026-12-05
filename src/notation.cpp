#include "notation.h"

#include <cctype>
#include <string_view>

#include "movegen.h"

std::string to_san(Board& board, Move m) {
    std::string san;

    if (m.flag() == KING_CASTLE) {
        san = "O-O";
    } else if (m.flag() == QUEEN_CASTLE) {
        san = "O-O-O";
    } else {
        const Piece piece = board.piece_on(m.from());
        const PieceType pt = type_of(piece);

        if (pt == PAWN) {
            // Pawns have no letter. A pawn capture starts with the file it
            // came from instead: exd5.
            if (m.is_capture())
                san += char('a' + file_of(m.from()));
        } else {
            san += PIECE_CHARS[pt];  // uppercase letter: N, B, R, Q or K

            // If another piece of the same kind could also legally move to the
            // same square, say which one this is. Prefer the file (Nbd2); if
            // that's shared too, use the rank (N1d2); if both are, use both.
            MoveList legal;
            generate_legal_moves(board, legal);
            bool clash = false, sameFile = false, sameRank = false;
            for (Move other : legal) {
                if (other == m || other.to() != m.to() || board.piece_on(other.from()) != piece)
                    continue;
                clash = true;
                if (file_of(other.from()) == file_of(m.from())) sameFile = true;
                if (rank_of(other.from()) == rank_of(m.from())) sameRank = true;
            }
            if (clash) {
                if (!sameFile)
                    san += char('a' + file_of(m.from()));
                else if (!sameRank)
                    san += char('1' + rank_of(m.from()));
                else
                    san += square_to_string(m.from());
            }
        }

        if (m.is_capture())
            san += 'x';
        san += square_to_string(m.to());
        if (m.is_promotion()) {
            san += '=';
            san += PIECE_CHARS[m.promotion_type()];
        }
    }

    // Check or checkmate? Play the move and look.
    board.make_move(m);
    if (board.in_check()) {
        MoveList replies;
        generate_legal_moves(board, replies);
        san += (replies.size() == 0) ? '#' : '+';
    }
    board.undo_move();
    return san;
}

std::string line_to_san(Board board, const std::vector<Move>& moves) {
    std::string out;
    for (Move m : moves) {
        if (!out.empty())
            out += ' ';
        if (board.side_to_move() == WHITE)
            out += std::to_string(board.fullmove_number()) + ". ";
        else if (out.empty())
            out += std::to_string(board.fullmove_number()) + "... ";  // the line starts with a black move
        out += to_san(board, m);
        board.make_move(m);
    }
    return out;
}

Move parse_san(const Board& board, const std::string& text, std::string& error) {
    // 1. Tidy up: drop check marks, annotations and spaces, and read a zero
    //    as the letter O (people often type 0-0 for castling).
    std::string s;
    for (char c : text) {
        if (c == '+' || c == '#' || c == '!' || c == '?' || c == ' ') continue;
        s += (c == '0') ? 'O' : c;
    }

    MoveList legal;
    generate_legal_moves(board, legal);

    // 2. Castling is written on its own.
    if (s == "O-O" || s == "O-O-O") {
        MoveFlag wanted = (s == "O-O") ? KING_CASTLE : QUEEN_CASTLE;
        for (Move m : legal)
            if (m.flag() == wanted) return m;
        error = "castling that way isn't legal here";
        return Move();
    }

    // 3. Promotion: a piece letter at the very end, maybe after '=' (e8=Q, e8Q).
    bool promotes = false;
    PieceType promoteTo = QUEEN;
    if (!s.empty() && std::string_view("NBRQnbrq").find(s.back()) != std::string_view::npos) {
        promotes = true;
        promoteTo = type_of(piece_from_char(char(std::toupper(s.back()))));
        s.pop_back();
        if (!s.empty() && s.back() == '=') s.pop_back();
    }

    // 4. Which kind of piece: an uppercase letter at the start, or none for a pawn.
    //    (A lowercase letter at the start is a pawn's file, as in bxc3.)
    PieceType pt = PAWN;
    if (!s.empty() && std::string_view("NBRQK").find(s[0]) != std::string_view::npos) {
        pt = type_of(piece_from_char(s[0]));
        s.erase(0, 1);
    }

    // 5. The target square: always the last two characters left.
    Square to = (s.size() >= 2) ? square_from_string(s.substr(s.size() - 2)) : NO_SQUARE;
    if (to == NO_SQUARE) {
        error = "couldn't read '" + text + "' as a move";
        return Move();
    }
    s.resize(s.size() - 2);

    // 6. Whatever is left: an optional x, and the optional file and/or rank
    //    the piece starts on (Nbd2, R1e2, Qa3b2, exd5).
    int fromFile = -1, fromRank = -1;
    for (char c : s) {
        if (c == 'x') continue;
        if (c >= 'a' && c <= 'h') fromFile = c - 'a';
        else if (c >= '1' && c <= '8') fromRank = c - '1';
        else {
            error = "couldn't read '" + text + "' as a move";
            return Move();
        }
    }
    // A pawn move that doesn't name a file is a straight push (captures
    // always name the file), so "d5" never means "exd5".
    if (pt == PAWN && fromFile < 0)
        fromFile = file_of(to);

    // 7. Find the legal moves that fit everything we read.
    Move found;
    int matches = 0;
    for (Move m : legal) {
        if (m.to() != to || type_of(board.piece_on(m.from())) != pt) continue;
        if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) continue;  // castling is only O-O / O-O-O
        if (fromFile >= 0 && file_of(m.from()) != fromFile) continue;
        if (fromRank >= 0 && rank_of(m.from()) != fromRank) continue;
        if (m.is_promotion() != promotes) continue;
        if (promotes && m.promotion_type() != promoteTo) continue;
        found = m;
        ++matches;
    }

    if (matches == 1) return found;
    if (matches > 1)
        error = "'" + text + "' could mean more than one move; say which piece, e.g. Nbd2 or R1e2";
    else if (pt == PAWN && !promotes && (rank_of(to) == 0 || rank_of(to) == 7))
        error = "say which piece to promote to, e.g. " + square_to_string(to) + "=Q";
    else
        error = "'" + text + "' isn't a legal move here";
    return Move();
}

Move parse_uci(const Board& board, const std::string& text) {
    MoveList legal;
    generate_legal_moves(board, legal);
    for (Move m : legal)
        if (m.to_uci() == text) return m;
    return Move();
}

Move parse_move(const Board& board, const std::string& text, std::string& error) {
    Move m = parse_uci(board, text);
    if (!m.is_null()) return m;
    return parse_san(board, text, error);
}
