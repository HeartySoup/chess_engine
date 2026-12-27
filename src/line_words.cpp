#include "line_words.h"

#include <algorithm>
#include <cmath>

#include "explain.h"
#include "movegen.h"
#include "review.h"
#include "why_lost.h"
#include "words.h"

// `b` with the other side to move, as if a move had been made: so the moves
// after it have the right numbers.
Board pass_from(const Board& b) {
    Board next = passed_position(b);
    if (b.side_to_move() == WHITE) return next;
    std::string fen = next.fen();
    fen = fen.substr(0, fen.rfind(' ') + 1) + std::to_string(b.fullmove_number() + 1);
    Board numbered;
    return numbered.set_fen(fen) ? numbered : next;
}

double points(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1.0 : 0.0) : points_for_score(s.cp); }
LineScore flipped(LineScore s) { return {-s.cp, -s.mateIn}; }

bool is_legal(const Board& b, Move m) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return std::find(legal.begin(), legal.end(), m) != legal.end();
}
bool is_over(const Board& b) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return legal.size() == 0 || b.is_insufficient_material();
}
Board played(const Board& b, const std::vector<Move>& moves) {
    Board at = b;
    for (Move m : moves) at.make_move(m);
    return at;
}
std::vector<Move> joined(Move first, const std::vector<Move>& rest) {
    std::vector<Move> all{first};
    all.insert(all.end(), rest.begin(), rest.end());
    return all;
}
std::vector<Move> from(const std::vector<Move>& line, std::size_t i) { return i < line.size() ? std::vector<Move>(line.begin() + i, line.end()) : std::vector<Move>(); }

// "about 0.6 pawns"
std::string pawns_text(int cp) {
    const int tenths = std::max(1, int(std::lround(cp / 10.0)));
    if (tenths == 10) return "about a pawn";
    return "about " + std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " pawns";
}

// The facts worth telling, joined: "attacks the bishop on e3 and gives check".
std::string facts_text(const std::vector<MoveFact>& facts, double least, std::size_t most, Bitboard* squares) {
    std::vector<std::string> told;
    for (const MoveFact& f : facts) {
        if (f.weight < least || told.size() >= most) break;
        // What it takes comes first, it's what happens first.
        const bool takes = f.kind == MoveFact::WINS || f.kind == MoveFact::TAKES || f.kind == MoveFact::TRADES || f.kind == MoveFact::TAKES_BACK;
        told.insert(takes ? told.begin() : told.end(), f.text);
        if (squares) *squares |= f.squares;
    }
    if (told.size() == 2 && !facts.empty() && facts[0].weight >= 78 && facts[1].weight < 48) told.pop_back();  // the first says it all
    if (told.size() == 2 && told[0].find(',') != std::string::npos) return told[0] + ", and it " + told[1];
    return listed(told);
}

// To go on with after "which": without another "which" inside.
std::string short_clause(std::string text) {
    for (const char* tail : {", which was under attack", ", which was attacking it"})
        if (const std::size_t at = text.find(tail); at != std::string::npos) text.erase(at, std::string(tail).size());
    return text;
}

// What a move does that starts a line: what it wins, if it wins something, or
// else what it does on the board.
std::string purpose_text(const Board& b, const std::vector<Move>& moves, double least, Bitboard* squares) {
    const LineStory story = tell(b, to_quiet_end(b, moves), 0);
    if (story.mateIn) return story.what();
    const std::vector<MoveFact> facts = move_facts(b, moves[0], from(moves, 1));
    if (!story.empty()) {
        const bool plain = !facts.empty() && facts[0].kind == MoveFact::WINS;  // it says which piece, too
        if (squares && !facts.empty()) *squares |= facts[0].squares;
        return plain ? short_clause(facts[0].text) : story.what();
    }
    return short_clause(facts_text(facts, least, 1, squares));
}
