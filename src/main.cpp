#include <iostream>
#include <sstream>
#include <string>

#include "bitboard.h"
#include "board.h"

// Handles:  position startpos [moves ...]
//           position fen <fen> [moves ...]
static void handle_position(Board& board, std::istringstream& args) {
    std::string token;
    args >> token;

    std::string fen;
    if (token == "startpos") {
        fen = START_FEN;
        args >> token;  // "moves", if there are any
    } else if (token == "fen") {
        // The FEN is several words; collect them until "moves" or the end.
        while (args >> token && token != "moves")
            fen += token + ' ';
    } else {
        return;
    }

    if (!board.set_fen(fen)) {
        std::cout << "info string invalid FEN, position not changed\n" << std::flush;
        return;
    }

    // TODO: play the moves listed after "moves" once move generation exists.
    if (token == "moves")
        std::cout << "info string moves after 'position' are not supported yet\n" << std::flush;
}

// Debug command (not UCI): shows one of the board's bitboards.
//   bb N      -> where the white knights are   (uppercase = white, lowercase = black)
//   bb white  -> all white pieces   (also: bb black, bb all)
static void handle_bb(const Board& board, std::istringstream& args) {
    std::string what;
    args >> what;

    Bitboard b = 0;
    if (what == "white") b = board.pieces(WHITE);
    else if (what == "black") b = board.pieces(BLACK);
    else if (what == "all") b = board.occupied();
    else if (what.size() == 1 && piece_from_char(what[0]) != NO_PIECE) b = board.pieces(piece_from_char(what[0]));
    else {
        std::cout << "usage: bb <P|N|B|R|Q|K|p|n|b|r|q|k|white|black|all>\n" << std::flush;
        return;
    }
    std::cout << bitboard_to_string(b) << std::flush;
}

// Debug command (not UCI): shows the squares a piece attacks from a square,
// looked up in the attack tables.
//   attacks N g1   -> knight on g1
//   attacks p e5   -> black pawn on e5 (color matters for pawns)
static void handle_attacks(std::istringstream& args) {
    std::string pieceStr, squareStr;
    args >> pieceStr >> squareStr;

    Piece p = (pieceStr.size() == 1) ? piece_from_char(pieceStr[0]) : NO_PIECE;
    Square s = square_from_string(squareStr);
    if (p == NO_PIECE || s == NO_SQUARE) {
        std::cout << "usage: attacks <piece letter> <square>, e.g. attacks N g1\n" << std::flush;
        return;
    }

    Bitboard b = 0;
    switch (type_of(p)) {
        case PAWN:   b = pawn_attacks(color_of(p), s); break;
        case KNIGHT: b = knight_attacks(s); break;
        case KING:   b = king_attacks(s); break;
        default:
            std::cout << "bishop, rook and queen attacks come in part 2\n" << std::flush;
            return;
    }
    std::cout << bitboard_to_string(b) << std::flush;
}

int main() {
    init_attack_tables();  // must run before anything uses the attack tables

    Board board;  // starts in the standard starting position

    std::string line;
    while (std::getline(std::cin, line)) {
        // Split the line into the command word and the rest (its arguments).
        std::istringstream args(line);
        std::string cmd;
        args >> cmd;

        if (cmd == "uci") {
            std::cout << "id name MyEngine\n"
                << "id author Lucas Ma\n"
                << "uciok\n" << std::flush;
        }
        else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        }
        else if (cmd == "ucinewgame") {
            board.set_fen(START_FEN);
        }
        else if (cmd == "position") {
            handle_position(board, args);
        }
        else if (cmd == "d") {
            // Not part of UCI: a debug command (Stockfish has the same one)
            // that prints the current board.
            std::cout << board.to_string() << std::flush;
        }
        else if (cmd == "bb") {
            handle_bb(board, args);
        }
        else if (cmd == "attacks") {
            handle_attacks(args);
        }
        else if (cmd == "quit") {
            break;
        }
    }
}
