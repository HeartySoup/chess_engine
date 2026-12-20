#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// A game with its variations, as a tree.
//
// A plain game is a list: each move has one move after it. When you analyze,
// you also ask "what if Black had played this instead?", and then a position
// has several moves after it. So the moves form a tree:
//
//   (start) -- e4 -- e5 -- Nf3 -- Nc6      the main line
//                |      \- f4              a variation: 2. f4 instead of 2. Nf3
//                 \- c5 -- Nf3             another: 1... c5 instead of 1... e5
//
// Each move is a node. Its children are the moves played from there: the
// first one continues the line the move is in, the others are variations.
//
// Nodes are known by a number, their id. It stays the same as long as the
// game exists, also when other moves are added or deleted.
// ---------------------------------------------------------------------------
struct GameNode {
    Move move;                  // the null move for the root, where no move has been played yet
    int parent = -1;            // the move before this one (-1 for the root)
    std::vector<int> children;  // the moves after this one, the main continuation first
    std::string commentBefore;  // a comment in front of the move (only used at the start of a variation)
    std::string comment;        // a comment after the move
    std::vector<int> nags;      // symbols after the move, as PGN numbers them: 1 is "!", 2 is "?", ...
};

class Game {
public:
    static constexpr int ROOT = 0;  // the id of the root: the starting position

    explicit Game(const Board& start = Board()) : startBoard(start), nodes(1) {}

    const Board& start() const { return startBoard; }
    const GameNode& node(int id) const { return nodes[id]; }

    // --- Moves ---
    // Adds a move after this node, as a new variation if there already is
    // another one. If exactly this move is there, nothing is added. Returns
    // the move's id either way. The move must be legal there.
    int add_move(int parent, Move move);
    // Deletes a move with everything that follows it. Not for the root.
    void remove(int id);
    // Makes the line to this move the main line. What was the main line
    // becomes a variation.
    void make_main_line(int id);
    // Puts a move before its alternatives, so that it's the main continuation
    // of the move before it.
    void put_first(int id);

    // --- Finding your way ---
    // The ids from the root to this node, both included.
    std::vector<int> path_to(int id) const;
    // The same, going on after it along the main continuations to the end.
    std::vector<int> line_through(int id) const;
    bool in_main_line(int id) const;
    // The position after this move. The board knows the moves that led there.
    Board board_at(int id) const;

    // --- Notes ---
    // Each adds to what is there already.
    void add_comment(int id, const std::string& text);
    void add_comment_before(int id, const std::string& text);
    void add_nag(int id, int nag) { nodes[id].nags.push_back(nag); }
    void remove_nag(int id, int nag) { std::erase(nodes[id].nags, nag); }

    // Facts about the game, as PGN stores them: "White" -> "Carlsen, Magnus".
    const std::vector<std::pair<std::string, std::string>>& tags() const { return tagList; }
    std::string tag(const std::string& name) const;  // "" if there is none
    void set_tag(const std::string& name, const std::string& value);

private:
    Board startBoard;
    std::vector<GameNode> nodes;  // a node's id is its place in here; deleted ones stay, but nothing leads to them
    std::vector<std::pair<std::string, std::string>> tagList;
};

// If the game is over on the board: White's points, 1, 0.5 or 0.
std::optional<double> final_result(const Board& board);

// ---------------------------------------------------------------------------
// A tree can't be shown as it is: text goes from left to right. This puts a
// game in reading order, the way chess books do it. After a move come its
// alternatives in brackets, and then the line goes on:
//
//   1. e4 e5 ( 1... c5 2. Nf3 ) 2. Nf3 ( 2. f4 ) 2... Nc6
//
// The move list on the screen and PGN files are both made from this.
// ---------------------------------------------------------------------------
struct GameText {
    enum Kind { MOVE, COMMENT, VARIATION_START, VARIATION_END };
    Kind kind;
    int node = 0;        // the move it is, or is about
    int depth = 0;       // 0 in the main line, 1 in a variation, 2 in a variation of that, ...
    std::string number;  // MOVE: "12." or "12...", or nothing where the number is clear
    std::string text;    // MOVE: the move ("Nf3"). COMMENT: the comment
};
std::vector<GameText> in_reading_order(const Game& game);
