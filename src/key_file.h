#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// "Your rook has the open d-file." So what? This asks the board: with one more pawn for
// each side the file is closed and nobody has more. If much of the lead is gone then,
// the open file is what makes the difference. Asked of Stockfish as well, with
// tools/strength_check (3,189 positions of games never used before, 111 with such a file):
// a good part of the lead is gone in 97 of 111, and where we say "most", in 60 of 62. With a limit of 30 centipawns it was only right in 10 of 19 of those that
// come on top, and not more often with a rook against two pieces (7 of 14).
//
// Used like PlanBuilder: search position() with one line and nodes() nodes, and give
// the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct KeyFile {
    Color side = WHITE;    // whose rook has it, and who is better
    int file = 0;
    int other = -1;        // only this one and that one together make the difference
    Square rook = NO_SQUARE;
    int lead = 0;          // centipawns, for that side
    int gain = 0;          // how much of it is gone with the file closed
    bool alone = false;    // no rook or queen of the others is on it
    bool most() const { return 2 * gain >= lead; }
};
// The board with that open file closed by a pawn of each side, face to face: every way
// that attacks nothing new.
std::vector<Board> closed(const Board& b, int file);
// Both of them.
std::vector<Board> closed(const Board& b, const KeyFile& k);

// In words, to the side to move: "Key file: the open d-file", what is there, what it is
// worth, and what the line does with it (may be empty).
struct FileWords { std::string name, why, proof, how; std::vector<Move> moves; Bitboard squares = 0; };
FileWords file_words(const Board& start, const KeyFile& k, const std::vector<Move>& line);

class FileFinder {
public:
    explicit FileFinder(const Board& start);
    bool done() const { return finished; }
    const Board& position() const { return wanted; }
    int line_count() const { return 1; }
    int nodes() const { return size; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 10); }
    const std::optional<KeyFile>& result() const { return found; }

    static constexpr int LOOK = 150000, SURE = 400000;  // nodes
    static constexpr int GAIN = 50;       // centipawns, in both looks
    static constexpr int BETTER = 40;     // only who is better has a lead that needs a reason
    static constexpr int DECIDED = 450;

private:
    struct Missing {};  // as in Commentator (commentary.h)
    int ask(const Board& at, int nodes);
    void study();
    Board start, wanted;
    int size = 0;
    bool finished = false;
    std::map<std::string, int> answers;
    std::optional<KeyFile> found;
};
