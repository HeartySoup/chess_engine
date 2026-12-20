#include "pgn.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string_view>
#include <utility>

#include "notation.h"

namespace {

// How deep variations can be inside each other. Real games stay far below
// this; it's for broken files, like one with a million opening brackets.
constexpr std::size_t MAX_DEPTH = 100;

// The tags every PGN file should have, in this order, and what to write when
// they aren't known.
constexpr std::pair<const char*, const char*> STANDARD_TAGS[] = {
    { "Event", "?" }, { "Site", "?" }, { "Date", "????.??.??" }, { "Round", "?" },
    { "White", "?" }, { "Black", "?" }, { "Result", "*" },
};

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_result(std::string_view s) { return s == "1-0" || s == "0-1" || s == "1/2-1/2" || s == "*"; }

// Some programs start a text file with these three invisible bytes.
std::size_t skip_byte_order_mark(std::string_view text) { return text.starts_with("\xEF\xBB\xBF") ? 3 : 0; }

// Comments can have line breaks anywhere. Only the words matter.
std::string tidy(const std::string& text) {
    std::istringstream in(text);
    std::string out;
    for (std::string word; in >> word;) out += (out.empty() ? "" : " ") + word;
    return out;
}

// "!" and friends are short for these numbers.
int nag_for(std::string_view suffix) {
    constexpr std::string_view SUFFIXES[] = { "!", "?", "!!", "??", "!?", "?!" };
    for (int i = 0; i < 6; ++i)
        if (suffix == SUFFIXES[i]) return i + 1;
    return 0;
}

// Reads one game from front to back. `at` is how far it has come.
class Reader {
public:
    explicit Reader(const std::string& gameText) : text(gameText), at(skip_byte_order_mark(gameText)) {}

    // Reads the tags at the start into a game without moves.
    Game read_tags(std::string& error);
    void read_moves(Game& game, std::string& error);

private:
    void skip_line() { at = std::min(text.find('\n', at), text.size()); }
    // Everything up to this character, which is skipped too. False if it
    // never comes.
    bool read_until(char end, std::string& out) {
        const std::size_t found = text.find(end, at);
        out = text.substr(at, found == std::string::npos ? found : found - at);
        at = found == std::string::npos ? text.size() : found + 1;
        return found != std::string::npos;
    }

    const std::string& text;
    std::size_t at;
};

Game Reader::read_tags(std::string& error) {
    std::vector<std::pair<std::string, std::string>> tags;
    Board start;
    while (at < text.size()) {
        if (is_space(text[at])) { ++at; continue; }
        if (text[at] == '%') { skip_line(); continue; }
        if (text[at] != '[') break;  // the moves begin

        // [Name "Value"], where \" and \\ in the value mean " and \ themselves.
        ++at;
        std::string name, value;
        while (at < text.size() && text[at] != '"' && text[at] != ']' && text[at] != '\n') name += text[at++];
        if (at < text.size() && text[at] == '"') {
            for (++at; at < text.size() && text[at] != '"' && text[at] != '\n'; ++at) {
                if (text[at] == '\\' && at + 1 < text.size() && text[at + 1] != '\n') ++at;
                value += text[at];
            }
        }
        while (at < text.size() && text[at] != ']' && text[at] != '\n') ++at;
        if (at < text.size()) ++at;

        name = tidy(name);
        value = tidy(value);
        if (name == "FEN") {  // this game doesn't begin at the starting position
            if (!start.set_fen(value)) error = "the game's starting position isn't valid";
        } else if (!name.empty() && name != "SetUp") {
            tags.push_back({ name, value });
        }
    }
    Game game(start);
    for (const auto& [name, value] : tags) game.set_tag(name, value);
    return game;
}

void Reader::read_moves(Game& game, std::string& error) {
    // The line being read. When a variation begins, the line it's in is put
    // aside, and taken up again when the variation ends.
    struct Line {
        int node;                // the last move read
        Board board;             // the position after it
        bool empty = false;      // a variation that has no moves yet
        bool broken = false;     // something couldn't be read: skip the rest of it
        std::string comment;     // a comment before the variation's first move
    };
    std::vector<Line> outer;
    Line line{ Game::ROOT, game.start() };
    int skipped = 0;  // variations inside a broken one that are still open

    const auto problem = [&](const std::string& what) {
        if (error.empty()) error = what;
        line.broken = true;
    };

    while (at < text.size() && !(line.broken && outer.empty())) {
        const char c = text[at];
        if (is_space(c)) {
            ++at;
        } else if (c == '%' && text[at - 1] == '\n') {
            skip_line();  // a line for some other program
        } else if (c == '{' || c == ';') {  // a comment: {until here} or ; until the end of the line
            ++at;
            std::string comment;
            if (!read_until(c == '{' ? '}' : '\n', comment) && c == '{') problem("a comment never ends");
            comment = tidy(comment);
            if (line.broken) continue;
            if (line.empty) line.comment += (line.comment.empty() ? "" : " ") + comment;
            else game.add_comment(line.node, comment);
        } else if (c == '(') {
            ++at;
            if (line.broken) { ++skipped; continue; }
            // Instead of the last move: so it starts from the position before it.
            const bool possible = line.node != Game::ROOT && !line.empty && outer.size() < MAX_DEPTH;
            outer.push_back(line);
            if (possible) {
                line.node = game.node(line.node).parent;
                line.board.undo_move();
                line.empty = true;
            } else {
                problem("a variation starts in a strange place");
            }
        } else if (c == ')') {
            ++at;
            if (skipped > 0) --skipped;
            else if (!outer.empty()) {
                line = std::move(outer.back());
                outer.pop_back();
            }
        } else if (c == '$') {
            ++at;
            int nag = 0;
            while (at < text.size() && is_digit(text[at])) nag = std::min(nag * 10 + (text[at++] - '0'), 1000);
            if (!line.broken && !line.empty && line.node != Game::ROOT && nag > 0 && nag < 256) game.add_nag(line.node, nag);
        } else if (std::string_view("[]}<>").find(c) != std::string_view::npos) {
            ++at;  // means nothing here
        } else {
            // A word: a move number, a move, a result, or a move number and a
            // move in one ("12.Nf3").
            std::string word;
            while (at < text.size() && !is_space(text[at]) && std::string_view("{}();$[]<>").find(text[at]) == std::string_view::npos)
                word += text[at++];
            if (is_result(word)) {
                if (!outer.empty()) continue;
                if (game.tag("Result").empty()) game.set_tag("Result", word);
                return;  // the end of the game
            }
            std::size_t digits = 0;
            while (digits < word.size() && is_digit(word[digits])) ++digits;
            if (digits == word.size() || word[digits] == '.') word.erase(0, std::min(word.find_first_not_of('.', digits), word.size()));
            const std::size_t end = word.find_last_not_of("!?") + 1;  // 0 if there's nothing else
            const int nag = nag_for(std::string_view(word).substr(end));
            word.resize(end);
            if (line.broken || word == "e.p.") continue;

            if (!word.empty()) {
                std::string reason;
                Move move = parse_san(line.board, word, reason);
                if (move.is_null()) move = parse_uci(line.board, word);  // some programs write g1f3
                if (move.is_null()) {
                    problem("move " + std::to_string(line.board.fullmove_number())
                            + (line.board.side_to_move() == WHITE ? ": " : "... : ") + reason);
                    continue;
                }
                line.node = game.add_move(line.node, move);
                // This move goes on with the line, so it comes before any
                // alternatives that are known already. (There can be some if
                // an earlier variation repeated this line's moves.)
                if (!line.empty) game.put_first(line.node);
                else game.add_comment_before(line.node, line.comment);
                line.board.make_move(move);
                line.empty = false;
                line.comment.clear();
            }
            if (nag != 0 && !line.empty && line.node != Game::ROOT) game.add_nag(line.node, nag);
        }
    }
}

// Collects words into lines of at most 80 characters.
class Wrapper {
public:
    void add(const std::string& word) {
        finish_word();
        last = word;
    }
    // Directly behind the last word.
    void stick(char c) { last += c; }
    std::string text() {
        finish_word();
        return out;
    }

private:
    void finish_word() {
        if (last.empty()) return;
        if (!out.empty()) {
            const bool fits = column + 1 + last.size() <= 80;
            out += fits ? ' ' : '\n';
            column = fits ? column + 1 : 0;
        }
        out += last;
        column += last.size();
        last.clear();
    }

    std::string out, last;  // the last word waits: something may stick to it
    std::size_t column = 0;
};

}  // namespace

std::vector<std::string> split_pgn(const std::string& text) {
    std::vector<std::string> games;
    std::size_t start = skip_byte_order_mark(text);
    bool inComment = false;  // in a { } comment, which can go on over several lines
    bool hasTags = false, hasEvent = false, hasMoves = false;  // the game that began at `start`

    const auto cut = [&](std::size_t end) {
        if (hasTags || hasMoves) games.push_back(text.substr(start, end - start));
        start = end;
        inComment = hasTags = hasEvent = hasMoves = false;
    };

    for (std::size_t at = start; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size() - 1) + 1;
        const std::string_view line(text.data() + at, end - at);
        const bool isEvent = line.starts_with("[Event ");
        // A tag after the moves belongs to the next game. A comment can have a
        // line that looks like one, but hardly "[Event": there, somebody
        // forgot to end the comment.
        if ((line[0] == '[' && !inComment) || isEvent) {
            if (hasMoves || (isEvent && hasEvent)) cut(at);
            hasTags = true;
            hasEvent = hasEvent || isEvent;
        } else if (inComment || line[0] != '%') {
            for (char c : line) {
                if (inComment) { if (c == '}') inComment = false; }
                else if (c == ';') break;
                else if (c == '{') inComment = hasMoves = true;
                else if (!is_space(c)) hasMoves = true;
            }
        }
        at = end;
    }
    cut(text.size());
    return games;
}

PgnGame read_pgn(const std::string& text) {
    PgnGame result;
    Reader reader(text);
    result.game = reader.read_tags(result.error);
    if (result.error.empty()) reader.read_moves(result.game, result.error);
    return result;
}

Game read_pgn_tags(const std::string& text) {
    std::string ignored;
    return Reader(text).read_tags(ignored);
}

std::string write_pgn(const Game& game) {
    // If nobody wrote down the result but the game ended on the board, it's clear.
    std::string result = game.tag("Result");
    if (!is_result(result)) result = "*";
    if (result == "*") {
        if (const auto points = final_result(game.board_at(game.line_through(Game::ROOT).back())))
            result = *points == 1 ? "1-0" : *points == 0 ? "0-1" : "1/2-1/2";
    }

    std::string out;
    const auto write_tag = [&](const std::string& name, const std::string& value) {
        out += '[' + name + " \"";
        for (char c : value) {
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        out += "\"]\n";
    };
    for (const auto& [name, unknown] : STANDARD_TAGS) {
        const std::string value = std::string_view(name) == "Result" ? result : game.tag(name);
        write_tag(name, value.empty() ? unknown : value);
    }
    if (game.start().fen() != START_FEN) {
        write_tag("SetUp", "1");
        write_tag("FEN", game.start().fen());
    }
    for (const auto& [name, value] : game.tags()) {
        const bool written = std::any_of(std::begin(STANDARD_TAGS), std::end(STANDARD_TAGS),
                                         [&](const auto& standard) { return name == standard.first; });
        if (!written) write_tag(name, value);
    }
    out += '\n';

    Wrapper moves;
    std::string prefix;  // an opening bracket sticks to the word after it
    const auto add = [&](const std::string& word) { moves.add(prefix + word); prefix.clear(); };
    for (const GameText& piece : in_reading_order(game)) {
        switch (piece.kind) {
        case GameText::MOVE:
            if (!piece.number.empty()) add(piece.number);
            add(piece.text);
            for (int nag : game.node(piece.node).nags) add("$" + std::to_string(nag));
            break;
        case GameText::COMMENT: {
            std::string comment = piece.text;
            std::replace(comment.begin(), comment.end(), '}', ')');  // would end the comment too early
            std::istringstream words('{' + comment + '}');
            for (std::string word; words >> word;) add(word);
            break;
        }
        case GameText::VARIATION_START: prefix += '('; break;
        case GameText::VARIATION_END: moves.stick(')'); break;
        }
    }
    add(result);
    return out + moves.text() + "\n";
}
