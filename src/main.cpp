#include <iostream>
#include <sstream>
#include <string>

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

int main() {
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
        else if (cmd == "quit") {
            break;
        }
    }
}
