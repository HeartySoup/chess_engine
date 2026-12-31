#include "move_paths.h"

#include <algorithm>
#include <cctype>
#include <optional>

#include "line_words.h"
#include "movegen.h"
#include "words.h"

namespace {

using Line = std::vector<Move>;

// How many moves are played before this one? "24. Rb7" at move 17: 14.
std::optional<std::size_t> place_of(const Board& start, const std::string& name) {
    std::size_t digits = 0;
    while (digits < name.size() && std::isdigit(static_cast<unsigned char>(name[digits]))) ++digits;
    if (!digits || digits > 3 || name.compare(digits, 1, ".") != 0) return std::nullopt;
    const bool black = name.compare(digits, 3, "...") == 0;
    const int plies = 2 * (std::stoi(name.substr(0, digits)) - start.fullmove_number()) + int(black) - int(start.side_to_move() == BLACK);
    return plies < 0 ? std::nullopt : std::optional<std::size_t>(plies);
}

// The way to a move with this name. `way`: to the one that was named before it.
Line way_to(const Recap& recap, const std::string& name, const Line& way) {
    const std::optional<std::size_t> place = place_of(recap.start, name);
    if (!place) return {};
    const std::size_t at = *place;
    // In a line that is known. The best is one that goes on after `way`.
    const Line* found = nullptr;
    std::size_t most = 0;
    const auto look = [&](const Line& line) {
        if (line.size() <= at) return;
        const std::size_t same = std::size_t(std::mismatch(line.begin(), line.end(), way.begin(), way.end()).first - line.begin());
        if (found && same <= most) return;
        if (move_text(played(recap.start, Line(line.begin(), line.begin() + std::ptrdiff_t(at))), line[at]) != name) return;
        found = &line, most = same;
    };
    look(recap.line);
    for (const Line& line : recap.lines) look(line);
    if (found && most >= std::min(way.size(), at)) return Line(found->begin(), found->begin() + std::ptrdiff_t(at) + 1);
    // Right after the one before it, or another first move.
    if (at == way.size() || at == 0) {
        const Line before = at ? way : Line();
        const Board there = played(recap.start, before);
        MoveList legal;
        generate_legal_moves(there, legal);
        for (const Move m : legal) if (move_text(there, m) == name) { Line way_there = before; way_there.push_back(m); return way_there; }
    }
    return found ? Line(found->begin(), found->begin() + std::ptrdiff_t(at) + 1) : Line();
}

}  // namespace

MovePaths move_paths(const Recap& recap, const Recap::Part& part) {
    using P = Recap::Part;
    MovePaths paths;
    std::vector<std::string> names;
    for (std::size_t from = part.text.find("**"); from != std::string::npos;) {
        const std::size_t to = part.text.find("**", from + 2);
        if (to == std::string::npos) break;
        names.push_back(part.text.substr(from + 2, to - from - 2));
        from = part.text.find("**", to + 2);
    }
    paths.text.resize(names.size());
    // What they want is told as if you didn't move at all.
    if (part.kind == P::THREAT || part.kind == P::WISH) return paths;
    Line way;
    if (part.kind == P::IDEA) way = paths.name = way_to(recap, part.name, {});
    else if ((part.kind == P::MOVE || part.kind == P::USE) && !recap.line.empty()) way = {recap.line[0]};
    for (std::size_t i = 0; i < names.size(); ++i)
        if (Line next = way_to(recap, names[i], way); !next.empty()) way = paths.text[i] = std::move(next);
    return paths;
}
