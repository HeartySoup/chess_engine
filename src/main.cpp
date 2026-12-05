#include <format>
#include <iostream>
#include <sstream>
#include <string>

#include "bitboard.h"
#include "board.h"
#include "movegen.h"

// Finds the legal move written in UCI form ("e2e4", "e7e8q", "e1g1" for
// castling) in the current position. Returns the null move if there is none.
static Move find_legal_move(Board& board, const std::string& text) {
    MoveList legal;
    generate_legal_moves(board, legal);
    for (Move m : legal)
        if (m.to_uci() == text)
            return m;
    return Move();
}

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

    // Play the moves listed after "moves", one after another. This is how a
    // GUI tells the engine about the game so far.
    if (token == "moves") {
        std::string text;
        while (args >> text) {
            Move m = find_legal_move(board, text);
            if (m.is_null()) {
                std::cout << "info string illegal move " << text << ", stopped before it\n" << std::flush;
                return;
            }
            board.make_move(m);
        }
    }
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

// Debug command (not UCI): shows the squares a piece would attack from a
// square. Bishops, rooks and queens are blocked by the pieces on the current
// board; the other pieces aren't affected by blockers.
//   attacks N g1   -> knight on g1
//   attacks p e5   -> black pawn on e5 (color matters for pawns)
//   attacks Q d1   -> queen on d1, stopped by whatever is in the way
static void handle_attacks(const Board& board, std::istringstream& args) {
    std::string pieceStr, squareStr;
    args >> pieceStr >> squareStr;

    Piece p = (pieceStr.size() == 1) ? piece_from_char(pieceStr[0]) : NO_PIECE;
    Square s = square_from_string(squareStr);
    if (p == NO_PIECE || s == NO_SQUARE) {
        std::cout << "usage: attacks <piece letter> <square>, e.g. attacks N g1\n" << std::flush;
        return;
    }
    std::cout << bitboard_to_string(piece_attacks(p, s, board.occupied())) << std::flush;
}

// Debug command (not UCI): which pieces, of either color, attack a square.
//   attackers e5
static void handle_attackers(const Board& board, std::istringstream& args) {
    std::string squareStr;
    args >> squareStr;

    Square s = square_from_string(squareStr);
    if (s == NO_SQUARE) {
        std::cout << "usage: attackers <square>, e.g. attackers e5\n" << std::flush;
        return;
    }
    std::cout << bitboard_to_string(board.attackers_to(s)) << std::flush;
}

// Debug command (not UCI): every square one side attacks right now.
//   attacked white
static void handle_attacked(const Board& board, std::istringstream& args) {
    std::string side;
    args >> side;

    Color c;
    if (side == "white") c = WHITE;
    else if (side == "black") c = BLACK;
    else {
        std::cout << "usage: attacked <white|black>\n" << std::flush;
        return;
    }

    Bitboard map = 0;
    for (int i = 0; i < SQUARE_NB; ++i)
        if (board.is_attacked(Square(i), c))
            map |= square_bb(Square(i));
    std::cout << bitboard_to_string(map) << std::flush;
}

// Debug command (not UCI): shows how one square's magic lookup is set up.
//   magic R a1   (R = rook, B = bishop)
static void handle_magic(std::istringstream& args) {
    std::string pieceStr, squareStr;
    args >> pieceStr >> squareStr;

    Square s = square_from_string(squareStr);
    const Magic* m = nullptr;
    if (s != NO_SQUARE) {
        if (pieceStr == "R" || pieceStr == "r") m = &RookMagics[s];
        else if (pieceStr == "B" || pieceStr == "b") m = &BishopMagics[s];
    }
    if (!m) {
        std::cout << "usage: magic <R|B> <square>, e.g. magic R a1\n" << std::flush;
        return;
    }

    int bits = std::popcount(m->mask);
    std::cout << "Squares that can block it (the mask):\n"
              << bitboard_to_string(m->mask) << '\n'
              << std::format("blocker squares : {}, so {} possible layouts = {} table entries\n", bits, 1 << bits, 1 << bits)
              << std::format("magic number    : 0x{:016X}\n", m->magic)
              << std::format("shift           : {} (keep the top {} bits of the product)\n", m->shift, bits)
              << std::flush;
}

// A readable label for a move, in long algebraic notation:
//   e2-e4   e4xd5   e7-e8=Q   e5xf6 e.p.   O-O   O-O-O
static std::string move_label(Move m) {
    if (m.flag() == KING_CASTLE) return "O-O";
    if (m.flag() == QUEEN_CASTLE) return "O-O-O";

    std::string s = square_to_string(m.from()) + (m.is_capture() ? 'x' : '-') + square_to_string(m.to());
    if (m.is_promotion()) {
        s += '=';
        s += PIECE_CHARS[m.promotion_type()];  // uppercase letter: Q, R, B or N
    }
    if (m.flag() == EP_CAPTURE) s += " e.p.";
    return s;
}

// Debug command (not UCI): the legal moves in the current position.
//   moves      -> every move, grouped by piece
//   moves e2   -> where the piece on e2 can go, as a picture
static void handle_moves(Board& board, std::istringstream& args) {
    MoveList list;
    generate_legal_moves(board, list);

    std::string squareStr;
    if (args >> squareStr) {
        Square from = square_from_string(squareStr);
        if (from == NO_SQUARE) {
            std::cout << "usage: moves [square], e.g. moves e2\n" << std::flush;
            return;
        }
        Piece p = board.piece_on(from);
        const char* turn = (board.side_to_move() == WHITE) ? "white" : "black";
        if (p == NO_PIECE) {
            std::cout << "there is no piece on " << squareStr << '\n' << std::flush;
            return;
        }
        if (color_of(p) != board.side_to_move()) {
            std::cout << squareStr << " holds a " << (color_of(p) == WHITE ? "white" : "black")
                      << " piece, but it's " << turn << "'s turn\n" << std::flush;
            return;
        }
        Bitboard targets = 0;
        std::string labels;
        for (Move m : list) {
            if (m.from() != from) continue;
            targets |= square_bb(m.to());
            labels += ' ' + move_label(m);
        }
        std::cout << bitboard_to_string(targets)
                  << "moves   :" << (labels.empty() ? std::string(" none") : labels) << '\n' << std::flush;
        return;
    }

    MoveList pseudo;
    generate_pseudo_legal_moves(board, pseudo);
    std::cout << list.size() << " legal moves";
    if (pseudo.size() != list.size())
        std::cout << " (" << pseudo.size() - list.size() << " more were generated but would leave the king in check)";
    std::cout << '\n';
    if (list.size() == 0)
        std::cout << (board.in_check() ? "  checkmate\n" : "  stalemate\n");

    for (PieceType pt : { PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING }) {
        std::string line;
        for (Move m : list)
            if (type_of(board.piece_on(m.from())) == pt)
                line += ' ' + move_label(m);
        if (!line.empty())
            std::cout << "  " << PIECE_CHARS[pt] << ':' << line << '\n';
    }
    std::cout << std::flush;
}

// Debug command (not UCI): plays one move on the current board and shows it.
//   move e2e4
static void handle_move(Board& board, std::istringstream& args) {
    std::string text;
    args >> text;
    Move m = find_legal_move(board, text);
    if (m.is_null()) {
        std::cout << "not a legal move here: '" << text << "' (type 'moves' to see the legal ones)\n" << std::flush;
        return;
    }
    board.make_move(m);
    std::cout << board.to_string() << std::flush;
}

static void print_help() {
    std::cout <<
        "Debug commands (not part of UCI):\n"
        "  d                     show the board\n"
        "  bb <what>             show a bitboard of the current board:\n"
        "                          a piece letter (P N B R Q K white, p n b r q k black),\n"
        "                          or white, black, all\n"
        "  attacks <piece> <sq>  squares that piece would attack from that square\n"
        "  attackers <sq>        pieces (either color) attacking that square\n"
        "  attacked <side>       every square white or black attacks\n"
        "  magic <R|B> <sq>      how the rook/bishop magic lookup for a square is set up\n"
        "  moves                 every legal move, grouped by piece\n"
        "  moves <sq>            where the piece on that square can move\n"
        "  move <move>           play a move (UCI form, e.g. move e2e4) and show the board\n"
        "  undo                  take back the last move and show the board\n"
        "  help                  this list\n"
        "Position commands (UCI):\n"
        "  position startpos [moves ...]    load the starting position, then play the moves\n"
        "  position fen <fen> [moves ...]   load any position, then play the moves\n"
        "  ucinewgame            reset to the starting position\n"
        "  quit                  exit\n" << std::flush;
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
            handle_attacks(board, args);
        }
        else if (cmd == "attackers") {
            handle_attackers(board, args);
        }
        else if (cmd == "attacked") {
            handle_attacked(board, args);
        }
        else if (cmd == "magic") {
            handle_magic(args);
        }
        else if (cmd == "moves") {
            handle_moves(board, args);
        }
        else if (cmd == "move") {
            handle_move(board, args);
        }
        else if (cmd == "undo") {
            if (board.moves_made() == 0) {
                std::cout << "nothing to undo\n" << std::flush;
            } else {
                board.undo_move();
                std::cout << board.to_string() << std::flush;
            }
        }
        else if (cmd == "help") {
            print_help();
        }
        else if (cmd == "quit") {
            break;
        }
    }
}
