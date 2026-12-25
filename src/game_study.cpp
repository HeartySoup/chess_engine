#include "game_study.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <utility>

#include "notation.h"
#include "review.h"

namespace {

std::string name_of(Color c) { return c == WHITE ? "White" : "Black"; }

double points_of(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1 : 0) : points_for_score(s.cp); }

// Tags end up in a file with one thing per line.
std::string one_line(std::string s) {
    for (char& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

std::string key_of(const std::string& white, const std::string& black, const std::string& date, bool playerWhite, const Board& start, const std::vector<Move>& moves) {
    std::string key = white + "|" + black + "|" + date + "|" + (playerWhite ? "w|" : "b|") + start.fen();
    for (Move m : moves) key += " " + m.to_uci();
    return key;
}

std::vector<Move> main_line(const Game& game) {
    std::vector<Move> moves;
    for (int node : game.line_through(Game::ROOT)) if (node != Game::ROOT) moves.push_back(game.node(node).move);
    return moves;
}

// "?" is how PGN writes that it isn't known.
std::string known_tag(const Game& game, const char* name) {
    const std::string value = one_line(game.tag(name));
    return !value.empty() && value[0] == '?' ? "" : value;
}

std::vector<Motif> motifs_of(const LineStory& story) {
    std::vector<Motif> motifs;
    for (const Tactic& t : story.named) if (std::find(motifs.begin(), motifs.end(), t.motif) == motifs.end()) motifs.push_back(t.motif);
    return motifs;
}

}  // namespace

Board StudiedGame::board_at(int ply) const {
    Board b = start;
    for (int i = 0; i < ply && i < int(moves.size()); ++i) b.make_move(moves[i]);
    return b;
}
std::string StudiedGame::key() const { return key_of(white, black, date, playerWhite, start, moves); }
std::string study_key(const Game& game, bool playerWhite) {
    return key_of(known_tag(game, "White"), known_tag(game, "Black"), known_tag(game, "Date"), playerWhite, game.start(), main_line(game));
}

// ---------------------------------------------------------------------------
// The study
// ---------------------------------------------------------------------------

GameStudy::GameStudy(const Game& from, bool playerWhite) {
    game.white = known_tag(from, "White");
    game.black = known_tag(from, "Black");
    game.date = known_tag(from, "Date");
    game.result = known_tag(from, "Result");
    game.playerWhite = playerWhite;
    game.rating = std::atoi(from.tag(playerWhite ? "WhiteElo" : "BlackElo").c_str());
    game.opponentRating = std::atoi(from.tag(playerWhite ? "BlackElo" : "WhiteElo").c_str());
    game.start = from.start();
    game.moves = main_line(from);
    boards.push_back(game.start);
    for (Move m : game.moves) {
        boards.push_back(boards.back());
        boards.back().make_move(m);
    }
    game.points.assign(boards.size(), 0.5);
    game.lost.assign(game.moves.size(), 0);
    bestMoves.resize(boards.size());
    at = int(boards.size()) - 1;
    if (const std::optional<double> result = final_result(boards.back())) {
        game.points.back() = playerWhite ? *result : 1 - *result;
        --at;  // the result says it all
    }
    if (at < 0 || game.moves.empty()) stage = DONE;
}

const Board& GameStudy::position() const {
    switch (stage) {
        case SCAN: case GIFT: return boards[at];
        case CLOSER: return boards[closer.back()];
        case PASSED: return pass;
        case DONE: return boards.back();
        default: return line->position();
    }
}
int GameStudy::line_count() const { return stage == ALLOWED || stage == MISSED ? 2 : 1; }
int GameStudy::nodes() const { return stage == SCAN ? FIRST_LOOK : longLook && (stage == CLOSER || stage == PASSED) ? LONG_LOOK : SHORT_LOOK; }

double GameStudy::progress() const {
    // About so much of the work is done when a stage begins.
    if (stage == DONE) return 1;
    if (stage == SCAN) return 0.25 * (1 - double(at + 1) / double(boards.size()));
    if (stage == CLOSER) return 0.25 + 0.4 * (1 - double(closer.size()) / double(2 * doubtful.size()));
    return 0.65 + 0.35 * double(mistake) / double(std::max<std::size_t>(1, game.mistakes.size()));
}

void GameStudy::answer(const std::vector<PlanLine>& lines) {
    if (stage == DONE) return;
    forget = false;
    const bool any = !lines.empty() && !lines[0].moves.empty();
    if (stage == SCAN || stage == CLOSER || stage == GIFT) {
        const int i = stage == CLOSER ? closer.back() : at;
        if (any) {
            const double mover = points_of(lines[0].score);
            const bool playersTurn = (boards[i].side_to_move() == WHITE) == game.playerWhite;
            game.points[i] = playersTurn ? mover : 1 - mover;
            bestMoves[i] = lines[0].moves[0];
            if (stage == CLOSER) looks[i].line[longLook] = lines[0].moves;
        }
        if (stage == SCAN) next_position();
        else if (stage == GIFT) start_line(ALLOWED);
        else {
            if (longLook) closer.pop_back();
            longLook = !longLook;
            if (closer.empty()) find_mistakes();
        }
    } else if (stage == PASSED) {
        if (any) {
            passLooks.line[longLook] = lines[0].moves;
            passPoints = 1 - points_of(lines[0].score);  // it's the opponent's turn there
        }
        if (longLook || !any) passed();
        else longLook = true;
    } else {
        // The winning lines, as gui/explainer.cpp has them built.
        if (!any) { end_line(); return; }
        line->answer(lines[0].moves, lines[0].score, lines.size() > 1 ? std::optional(lines[1].score) : std::nullopt);
        if (line->done()) end_line();
    }
}

void GameStudy::next_position() {
    if (--at >= 0) return;
    // What do the player's moves lose? If it's the engine's choice, nothing,
    // even if it looks worse one move later.
    looks.resize(boards.size());
    for (int i = 0; i < int(game.moves.size()); ++i)
        if (game.by_player(i) && game.moves[i] != bestMoves[i] && game.points[i] - game.points[i + 1] >= DOUBTFUL) doubtful.push_back(i);
    // The position before each, and the one after it. Taken from the back of the list.
    for (int i : doubtful)
        for (int k : {i, i + 1}) if (!final_result(boards[k])) closer.push_back(k);
    stage = CLOSER;
    longLook = false;
    if (closer.empty()) find_mistakes();
}

void GameStudy::find_mistakes() {
    for (int i = 0; i < int(game.moves.size()); ++i)
        if (game.by_player(i) && game.moves[i] != bestMoves[i]) game.lost[i] = std::max(0.0, game.points[i] - game.points[i + 1]);
    for (int i : doubtful) {
        if (judge(game.lost[i]) < Judgment::MISTAKE) continue;
        StudiedMistake m;
        m.ply = i;
        m.lost = game.lost[i];
        m.best = line_to_san(boards[i], {bestMoves[i]});
        game.mistakes.push_back(m);
    }
    mistake = 0;
    next_mistake();
}

void GameStudy::next_mistake() {
    if (mistake >= game.mistakes.size()) { stage = DONE; return; }
    forget = true;  // each mistake anew
    at = game.mistakes[mistake].ply - 1;
    if (at >= 0) stage = GIFT;  // how was it before the opponent's move?
    else start_line(ALLOWED);
}

void GameStudy::start_line(Stage which) {
    StudiedMistake& m = game.mistakes[mistake];
    if (stage == GIFT) m.gift = std::max(0.0, game.points[m.ply] - game.points[at]);
    stage = which;
    if (which == ALLOWED) line.emplace(boards[m.ply], std::vector<Move>{game.moves[m.ply]});
    else line.emplace(boards[m.ply - 1], std::vector<Move>{game.moves[m.ply - 1]});
    if (line->done()) end_line();
}

void GameStudy::end_line() {
    StudiedMistake& m = game.mistakes[mistake];
    const Color mover = boards[m.ply].side_to_move();
    const std::vector<Move> moves = line->line();
    const bool allowed = stage == ALLOWED;
    const LineStory story = tell(boards[allowed ? m.ply : m.ply - 1], moves, 1);
    // (A better move that the player did play isn't missed.)
    if (!story.empty() && (allowed || moves[1] != game.moves[m.ply])) {
        (allowed ? m.allowed : m.missed) = true;
        (allowed ? m.allowedMate : m.missedMate) = story.mateIn;
        (allowed ? m.allowedBy : m.missedBy) = motifs_of(story);
        if (allowed) m.line.assign(moves.begin() + 1, moves.end());
        m.text += (m.text.empty() ? "" : " ") + (allowed ? story.sentence(name_of(opposite(mover))) : "Instead, " + story.sentence(name_of(mover)));
    }
    go_on();
}

void GameStudy::go_on() {
    const StudiedMistake& m = game.mistakes[mistake];
    if (stage == ALLOWED && m.ply > 0) { start_line(MISSED); return; }
    if (m.missed && !m.allowed) {
        ++mistake;
        next_mistake();
        return;
    }
    stage = PASSED;
    longLook = false;
    passLooks = {};
    pass = passed_position(boards[m.ply]);
    if (boards[m.ply].in_check() || final_result(pass)) passed();  // then nobody can pass
}

void GameStudy::passed() {
    StudiedMistake& m = game.mistakes[mistake];
    if (m.allowed) m.wasThreat = was_threat();
    else explain_loss();
    ++mistake;
    next_mistake();
}

bool GameStudy::was_threat() const {
    const StudiedMistake& m = game.mistakes[mistake];
    const Move played = game.moves[m.ply];
    std::vector<Move> whole = {played};
    whole.insert(whole.end(), m.line.begin(), m.line.end());
    const Square lost = m.allowedMate ? NO_SQUARE : lost_piece(boards[m.ply], whole, 1);
    const Square was = lost == played.to() ? played.from() : lost;
    for (const std::vector<Move>& moves : passLooks.line) {
        if (moves.empty()) return false;
        const std::vector<Move> end = to_quiet_end(pass, moves);
        const bool same = moves[0].from() == m.line[0].from() && moves[0].to() == m.line[0].to();
        if (m.allowedMate ? passPoints > 0.02 || !same : material_won(pass, end, 0) < 100 || !(same || (was != NO_SQUARE && lost_piece(pass, end, 0) == was))) return false;
    }
    return true;
}

void GameStudy::explain_loss() {
    StudiedMistake& m = game.mistakes[mistake];
    const Board& before = boards[m.ply];
    const Move played = game.moves[m.ply];
    // What it loses, if both looks agree on it.
    std::optional<PlainLoss> loss;
    for (const bool longer : {false, true}) {
        const std::vector<Move>&best = looks[m.ply].line[longer], &answer = looks[m.ply + 1].line[longer];
        std::vector<Move> bad = {played};
        bad.insert(bad.end(), answer.begin(), answer.end());
        const std::optional<PlainLoss> now = plain_loss(before, best, bad);
        if (!now || (longer && now->missed != loss->missed)) { loss.reset(); break; }
        const std::optional<PlainLoss> first = std::exchange(loss, now);
        if (!first) continue;
        loss->exact = first->won == loss->won;
        loss->amount = std::min(first->amount, loss->amount);
    }
    if (loss) {
        std::vector<std::vector<Move>> passes;
        if (!passLooks.line[0].empty()) passes = {passLooks.line[1], passLooks.line[0]};
        const std::optional<LossCause> cause = loss->missed ? std::nullopt : why_lost(before, played, loss->line, passes);
        (loss->missed ? m.leaves : m.loses) = true;
        if (cause) m.cause = cause->kind;
        m.text = loss_text(before, played, *loss, cause);
        if (!loss->missed) m.line = loss->line;
    } else if (!passLooks.line[1].empty() && passPoints - game.points[m.ply + 1] <= AS_BAD * m.lost) {
        m.urgent = true;
        m.text = name_of(before.side_to_move()) + " had to do something at once: this move is no better than doing nothing.";
    }
}

// ---------------------------------------------------------------------------
// The file: for each game
//
//   game WHITE \t BLACK \t DATE \t RESULT \t w or b \t RATING \t OPPONENT'S RATING
//   start FEN            (only if it isn't the usual one)
//   moves e2e4 e7e5 ...
//   points 500 512 ...   in thousandths
//   lost 0 0 12 ...      ... too
//   mistake PLY LOST GIFT allowed missed mates threat loses leaves cause urgent
//   by MOTIFS            of the opponent's tactic
//   instead MOTIFS       of the player's
//   best 12. Nf3
//   text This loses a knight.
//   line e7e5 ...
//   end
// ---------------------------------------------------------------------------

namespace {
int thousandths(double points) { return int(points * 1000 + 0.5); }
}  // namespace

std::string write_study(const StudiedGame& g) {
    std::ostringstream out;
    out << "game " << g.white << '\t' << g.black << '\t' << g.date << '\t' << g.result << '\t' << (g.playerWhite ? 'w' : 'b') << '\t' << g.rating << '\t' << g.opponentRating << '\n';
    if (g.start.fen() != Board().fen()) out << "start " << g.start.fen() << '\n';
    out << "moves";
    for (Move m : g.moves) out << ' ' << m.to_uci();
    out << "\npoints";
    for (double p : g.points) out << ' ' << thousandths(p);
    out << "\nlost";
    for (double p : g.lost) out << ' ' << thousandths(p);
    out << '\n';
    for (const StudiedMistake& m : g.mistakes) {
        out << "mistake " << m.ply << ' ' << thousandths(m.lost) << ' ' << thousandths(m.gift) << ' ' << m.allowed << ' ' << m.missed << ' ' << m.allowedMate << ' ' << m.missedMate << ' ' << m.wasThreat
            << ' ' << m.loses << ' ' << m.leaves << ' ' << (m.cause ? int(*m.cause) : -1) << ' ' << m.urgent << '\n';
        for (const bool allowed : {true, false}) {
            const std::vector<Motif>& motifs = allowed ? m.allowedBy : m.missedBy;
            if (motifs.empty()) continue;
            out << (allowed ? "by" : "instead");
            for (Motif t : motifs) out << ' ' << motif_lichess_name(t);
            out << '\n';
        }
        out << "best " << m.best << "\ntext " << one_line(m.text) << '\n';
        if (m.line.empty()) continue;
        out << "line";
        for (Move move : m.line) out << ' ' << move.to_uci();
        out << '\n';
    }
    out << "end\n";
    return out.str();
}

std::vector<StudiedGame> read_studies(const std::string& text) {
    std::vector<StudiedGame> games;
    std::istringstream in(text);
    std::optional<StudiedGame> g;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t space = line.find(' ');
        const std::string word = line.substr(0, space), rest = space == std::string::npos ? "" : line.substr(space + 1);
        if (word == "game") {
            g.emplace();
            std::vector<std::string> parts;
            std::istringstream fields(rest);
            for (std::string part; std::getline(fields, part, '\t');) parts.push_back(part);
            if (parts.size() < 7) { g.reset(); continue; }
            g->white = parts[0]; g->black = parts[1]; g->date = parts[2]; g->result = parts[3];
            g->playerWhite = parts[4] == "w";
            g->rating = std::atoi(parts[5].c_str());
            g->opponentRating = std::atoi(parts[6].c_str());
            continue;
        }
        if (!g) continue;  // the rest of a game that couldn't be read
        std::istringstream words(rest);
        if (word == "start") {
            if (!g->start.set_fen(rest)) g.reset();
        } else if (word == "moves") {
            Board b = g->start;
            for (std::string uci; words >> uci;) {
                const Move m = parse_uci(b, uci);
                if (m.is_null()) { g.reset(); break; }
                g->moves.push_back(m);
                b.make_move(m);
            }
        } else if (word == "points" || word == "lost") {
            for (int n; words >> n;) (word == "points" ? g->points : g->lost).push_back(n / 1000.0);
        } else if (word == "mistake") {
            StudiedMistake m;
            int lost = 0, gift = 0, cause = -1;
            words >> m.ply >> lost >> gift >> m.allowed >> m.missed >> m.allowedMate >> m.missedMate >> m.wasThreat >> m.loses >> m.leaves >> cause >> m.urgent;
            if (!words || m.ply < 0 || m.ply >= int(g->moves.size()) || cause >= LossCause::COUNT) { g.reset(); continue; }
            m.lost = lost / 1000.0;
            m.gift = gift / 1000.0;
            if (cause >= 0) m.cause = LossCause::Kind(cause);
            g->mistakes.push_back(m);
        } else if ((word == "by" || word == "instead") && !g->mistakes.empty()) {
            for (std::string name; words >> name;)
                for (int t = 0; t < MOTIF_NB; ++t)
                    if (name == motif_lichess_name(Motif(t))) (word == "by" ? g->mistakes.back().allowedBy : g->mistakes.back().missedBy).push_back(Motif(t));
        } else if (word == "best" && !g->mistakes.empty()) {
            g->mistakes.back().best = rest;
        } else if (word == "text" && !g->mistakes.empty()) {
            g->mistakes.back().text = rest;
        } else if (word == "line" && !g->mistakes.empty()) {
            StudiedMistake& m = g->mistakes.back();
            Board b = g->board_at(m.ply + 1);
            for (std::string uci; words >> uci;) {
                const Move move = parse_uci(b, uci);
                if (move.is_null()) break;
                m.line.push_back(move);
                b.make_move(move);
            }
        } else if (word == "end") {
            if (g->points.size() == g->moves.size() + 1 && g->lost.size() == g->moves.size()) games.push_back(std::move(*g));
            g.reset();
        }
    }
    return games;
}
