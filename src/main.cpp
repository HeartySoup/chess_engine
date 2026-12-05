#include <chrono>
#include <format>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "evaluate.h"
#include "movegen.h"
#include "notation.h"
#include "perft.h"

// The moves played so far, written like a scoresheet: "1. e4 e5 2. Nf3".
// Writing a move in SAN needs the position it was played in, so this takes
// a copy of the board, steps back to before the first move, then replays
// the moves one at a time, writing each one down.
static std::string game_so_far(const Board& board) {
    Board b = board;  // a copy: the real board isn't touched
    std::vector<Move> moves;
    while (b.moves_made() > 0) {
        moves.push_back(b.last_move());
        b.undo_move();
    }

    std::string out;
    for (auto it = moves.rbegin(); it != moves.rend(); ++it) {  // oldest move first
        if (!out.empty())
            out += ' ';
        if (b.side_to_move() == WHITE)
            out += std::to_string(b.fullmove_number()) + ". ";
        else if (out.empty())
            out += std::to_string(b.fullmove_number()) + "... ";  // the game starts with a black move
        out += to_san(b, *it);
        b.make_move(*it);
    }
    return out.empty() ? "-" : out;
}

// The board diagram plus the moves played so far.
static void show_board(const Board& board) {
    std::cout << board.to_string()
              << "Moves played : " << game_so_far(board) << '\n' << std::flush;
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
    // GUI tells the engine about the game so far. GUIs send UCI notation
    // (e2e4); standard notation (e4) is accepted too, for typing by hand.
    if (token == "moves") {
        std::string text, error;
        while (args >> text) {
            Move m = parse_move(board, text, error);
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

// Debug command (not UCI): the legal moves in the current position, in standard notation.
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
            labels += ' ' + to_san(board, m);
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
                line += ' ' + to_san(board, m);
        if (!line.empty())
            std::cout << "  " << PIECE_CHARS[pt] << ':' << line << '\n';
    }
    std::cout << std::flush;
}

// Debug command (not UCI): plays one move on the current board and shows it.
// Standard notation or UCI both work:
//   move e4      move Nf3      move O-O      move exd5      move e8=Q
//   move e2e4    move g1f3
static void handle_move(Board& board, std::istringstream& args) {
    std::string text, error;
    args >> text;
    if (text.empty()) {
        std::cout << "usage: move <move>, e.g. move e4 or move Nf3\n" << std::flush;
        return;
    }
    Move m = parse_move(board, text, error);
    if (m.is_null()) {
        std::cout << error << " (type 'moves' to see the legal ones)\n" << std::flush;
        return;
    }
    board.make_move(m);
    show_board(board);
}

// Milliseconds since `start`, for timing.
static double ms_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// Debug command (not UCI): perft with "divide".
//   perft 5
// Prints the count for each first move separately, then the total. When a
// total is wrong, comparing these per-move counts with another engine's
// (Stockfish prints the same list for "go perft 5") shows which first move
// leads to the bug; then play that move and run perft one level shallower,
// and repeat until the exact position with the bug is found.
static void handle_perft(Board& board, std::istringstream& args) {
    int depth = 0;
    if (!(args >> depth) || depth < 1) {
        std::cout << "usage: perft <depth>, e.g. perft 5\n" << std::flush;
        return;
    }

    auto start = std::chrono::steady_clock::now();
    MoveList moves;
    generate_legal_moves(board, moves);
    std::uint64_t total = 0;
    for (Move m : moves) {
        board.make_move(m);
        std::uint64_t n = perft(board, depth - 1);
        board.undo_move();
        std::cout << m.to_uci() << ": " << n << '\n';
        total += n;
    }
    double ms = ms_since(start);
    std::cout << std::format("\nNodes : {}\nTime  : {:.0f} ms\nSpeed : {:.0f} nodes per second\n",
                             total, ms, total / (ms / 1000.0 + 1e-9)) << std::flush;
}

// Debug command (not UCI): runs perft on the standard test positions and
// checks every total against its published value.
static void handle_test() {
    auto start = std::chrono::steady_clock::now();
    std::uint64_t allNodes = 0;
    int passed = 0;
    for (const PerftCase& c : PERFT_SUITE) {
        Board b;
        b.set_fen(c.fen);
        std::uint64_t n = perft(b, c.depth);
        allNodes += n;
        bool ok = (n == c.expected);
        passed += ok;
        std::cout << std::format("{:<12} depth {}  {:>9}  ", c.name, c.depth, n)
                  << (ok ? std::string("ok") : std::format("WRONG, expected {}", c.expected)) << '\n' << std::flush;
    }
    double ms = ms_since(start);
    int total = int(std::size(PERFT_SUITE));
    std::cout << std::format("\n{} of {} passed. {} nodes in {:.0f} ms ({:.0f} nodes per second)\n",
                             passed, total, allNodes, ms, allNodes / (ms / 1000.0 + 1e-9)) << std::flush;
}

// Debug command (not UCI):  eval        the score and what it's made of
//                           eval board  each piece's square bonus on the board
static void handle_eval(const Board& board, std::istringstream& args) {
    std::string what;
    args >> what;
    if (what == "board")
        std::cout << eval_board(board) << std::flush;
    else
        std::cout << eval_breakdown(board) << std::flush;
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
        "  moves                 every legal move in standard notation, grouped by piece\n"
        "  moves <sq>            where the piece on that square can move\n"
        "  move <move>           play a move and show the board: move e4, move Nf3, move O-O,\n"
        "                          move exd5, move e8=Q (UCI form like e2e4 works too)\n"
        "  undo                  take back the last move and show the board\n"
        "  perft <depth>         count all positions <depth> moves ahead, split by first move\n"
        "  test                  run perft on the standard test positions and check the totals\n"
        "  eval                  how the engine scores this position, and what the score is made of\n"
        "  eval board            the board with each piece's square bonus\n"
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
            show_board(board);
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
                show_board(board);
            }
        }
        else if (cmd == "perft") {
            handle_perft(board, args);
        }
        else if (cmd == "test") {
            handle_test();
        }
        else if (cmd == "eval") {
            handle_eval(board, args);
        }
        else if (cmd == "help") {
            print_help();
        }
        else if (cmd == "quit") {
            break;
        }
    }
}
