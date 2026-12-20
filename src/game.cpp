#include "game.h"

#include <algorithm>

#include "movegen.h"
#include "notation.h"

int Game::add_move(int parent, Move move) {
    for (int child : nodes[parent].children)
        if (nodes[child].move == move) return child;

    const int id = int(nodes.size());
    GameNode added;
    added.move = move;
    added.parent = parent;
    nodes.push_back(added);
    nodes[parent].children.push_back(id);
    return id;
}

void Game::remove(int id) {
    // Cutting the branch is enough: without its parent, nothing leads to it.
    std::erase(nodes[nodes[id].parent].children, id);
}

void Game::put_first(int id) {
    std::vector<int>& siblings = nodes[nodes[id].parent].children;
    const auto it = std::find(siblings.begin(), siblings.end(), id);
    std::rotate(siblings.begin(), it, it + 1);  // the ones before it move up by one
}

void Game::make_main_line(int id) {
    for (; id != ROOT; id = nodes[id].parent) put_first(id);
}

std::vector<int> Game::path_to(int id) const {
    std::vector<int> path;
    for (; id != -1; id = nodes[id].parent) path.push_back(id);
    std::reverse(path.begin(), path.end());
    return path;
}

std::vector<int> Game::line_through(int id) const {
    std::vector<int> line = path_to(id);
    while (!nodes[line.back()].children.empty()) line.push_back(nodes[line.back()].children[0]);
    return line;
}

bool Game::in_main_line(int id) const {
    for (; id != ROOT; id = nodes[id].parent)
        if (nodes[nodes[id].parent].children[0] != id) return false;
    return true;
}

Board Game::board_at(int id) const {
    Board board = startBoard;
    for (int step : path_to(id))
        if (step != ROOT) board.make_move(nodes[step].move);
    return board;
}

static void append(std::string& all, const std::string& more) {
    if (!all.empty() && !more.empty()) all += ' ';
    all += more;
}

void Game::add_comment(int id, const std::string& text) { append(nodes[id].comment, text); }
void Game::add_comment_before(int id, const std::string& text) { append(nodes[id].commentBefore, text); }

std::string Game::tag(const std::string& name) const {
    for (const auto& [key, value] : tagList)
        if (key == name) return value;
    return "";
}

void Game::set_tag(const std::string& name, const std::string& value) {
    for (auto& [key, old] : tagList) {
        if (key == name) {
            old = value;
            return;
        }
    }
    tagList.push_back({ name, value });
}

std::optional<double> final_result(const Board& board) {
    MoveList moves;
    generate_legal_moves(board, moves);
    if (moves.size() == 0 && board.in_check()) return board.side_to_move() == WHITE ? 0 : 1;  // checkmate
    if (moves.size() == 0 || board.is_insufficient_material()) return 0.5;
    return std::nullopt;
}

// Writes out one line from this move to its end, with the variations in it.
// `board` is the position before the move (a copy: the line is played on it).
static void write_line(const Game& game, int id, Board board, int depth, std::vector<GameText>& out) {
    // White's moves always get a number. Black's only where it would be
    // unclear: at the start of a line, and after something in between.
    bool needsNumber = true;
    while (true) {
        const GameNode& node = game.node(id);
        if (!node.commentBefore.empty()) out.push_back({ GameText::COMMENT, id, depth, "", node.commentBefore });

        std::string number;
        if (board.side_to_move() == WHITE) number = std::to_string(board.fullmove_number()) + ".";
        else if (needsNumber) number = std::to_string(board.fullmove_number()) + "...";
        out.push_back({ GameText::MOVE, id, depth, number, to_san(board, node.move) });
        needsNumber = false;

        if (!node.comment.empty()) {
            out.push_back({ GameText::COMMENT, id, depth, "", node.comment });
            needsNumber = true;
        }

        // The alternatives to this move. Each is a line of its own, so this
        // function calls itself, one level deeper.
        const std::vector<int>& siblings = game.node(node.parent).children;
        if (siblings[0] == id) {
            for (std::size_t i = 1; i < siblings.size(); ++i) {
                out.push_back({ GameText::VARIATION_START, siblings[i], depth + 1, "", "" });
                write_line(game, siblings[i], board, depth + 1, out);
                out.push_back({ GameText::VARIATION_END, siblings[i], depth + 1, "", "" });
                needsNumber = true;
            }
        }

        if (node.children.empty()) return;
        board.make_move(node.move);
        id = node.children[0];
    }
}

std::vector<GameText> in_reading_order(const Game& game) {
    std::vector<GameText> out;
    const GameNode& root = game.node(Game::ROOT);
    if (!root.comment.empty()) out.push_back({ GameText::COMMENT, Game::ROOT, 0, "", root.comment });
    if (!root.children.empty()) write_line(game, root.children[0], game.start(), 0, out);
    return out;
}
