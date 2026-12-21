// Measures the tactic detector (src/tactics.h) against the Lichess puzzle
// database: for each theme, how often we name it where Lichess does, and
// where it doesn't.
//
// The database is free to use (CC0): https://database.lichess.org/#puzzles
// Download lichess_db_puzzle.csv.zst and unpack it to data/lichess_db_puzzle.csv.
//
//   tactics_check [file] [--set dev|test|all] [--limit N] [--threads N]
//                 [--show THEME fp|fn|tp [COUNT]]
//
// The puzzles are split in two by their id: a tenth are the test set, kept
// for the final measurement, and the rest are for development: looking at
// mistakes and changing the rules. Rules tuned while looking at the test set
// would look better there than they are.
//
// --show prints puzzles for one theme: fp = we named it and Lichess didn't,
// fn = Lichess named it and we didn't, tp = both did.
//
// Each puzzle line: PuzzleId,FEN,Moves,Rating,RatingDeviation,Popularity,NbPlays,Themes,GameUrl,OpeningTags,...
// Moves are in UCI. The first is the opponent's move that sets the puzzle
// up; the solution starts with the second. That's exactly find_tactics'
// default: the attacker's first move is line[1].

#include <algorithm>
#include <bit>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "notation.h"
#include "tactics.h"

namespace {

// ---------------------------------------------------------------------------
// For working out mating patterns from the data (--mate-features FILE): facts
// about the final position of every mate, a 0 or 1 each, written next to
// Lichess's mate themes. tools/mate_rules.py then searches for the
// combination of facts that best matches each theme.
// ---------------------------------------------------------------------------
const char* const MATE_FEATURE_NAMES[] = {
    "oneChecker", "checkerPawn", "checkerKnight", "checkerBishop", "checkerRook", "checkerQueen",
    "checkerAdjacent", "checkerOrthogonal", "checkerDiagonal", "checkerDist2",
    "guardBishop", "guardKnight", "guardRook", "guardQueen", "guardPawn", "guardKing", "checkerUnguarded",
    "kingEdge", "kingCorner", "kingBackRank",
    "bishopCovers", "rookCovers", "queenCovers", "knightCovers", "pawnCovers", "kingCovers",
    "bishopCoversExtra", "rookCoversExtra", "queenCoversExtra", "knightCoversExtra",
    "teamBishops", "teamRooks", "teamQueens", "teamKnights", "checkerAlone",
    "directCheck", "movedRook", "movedBishop", "movedQueen", "movedKnight",
    "knightNextToChecker", "bishopNextToChecker", "rookNextToChecker", "queenNextToChecker",
    "ownBlocks2", "ownBlocks3", "attackerOnEscape", "noEmptyEscape",
    "guardNotKnight", "guardIsOnlyKnight", "twoRooksNearKing", "queenAndRookNearKing",
    "needBishop", "needRook", "needQueen", "needKnight", "needPawn", "needKing",
    "onlyCheckerAndBishop", "onlyCheckerAndRook", "onlyCheckerAndQueen", "onlyCheckerAndKnight",
    "checkerGuardedTwice", "kingSecondRank", "queenCoversAllEscapes", "behindDiagonalsOwn",
    "oursPillsbury", "oursOpera", "oursEpaulette", "oursCorner", "oursSwallowstail", "oursTriangle",
    "oursMorphy", "oursBlindSwine", "oursKillBox", "oursVukovic", "oursBalestra",
};
constexpr int MATE_FEATURE_NB = int(sizeof(MATE_FEATURE_NAMES) / sizeof(MATE_FEATURE_NAMES[0]));

std::string mate_features(const Board& b, Move last, const std::vector<Tactic>& found) {
    const Color def = b.side_to_move(), att = opposite(def);
    const Square king = b.king_square(def);
    const Bitboard kingBB = square_bb(king);
    const Bitboard checkers = b.checkers();
    const Square c = lsb(checkers);
    const PieceType ct = type_of(b.piece_on(c));
    const Bitboard near = king_attacks(king);
    const Bitboard escapes = near & ~b.pieces(def);
    const Bitboard occ = b.occupied() ^ kingBB;
    auto cover = [&](Bitboard pieces) {
        Bitboard r = 0;
        while (pieces) { const Square s = lsb(pieces); pieces &= pieces - 1; r |= piece_attacks(b.piece_on(s), s, occ); }
        return r;
    };
    const Bitboard guards = b.attackers_to(c) & b.pieces(att);
    auto dist = [](Square a, Square bb) { return std::max(std::abs(file_of(a) - file_of(bb)), std::abs(rank_of(a) - rank_of(bb))); };
    const Bitboard ck = cover(square_bb(c));
    auto team = [&](Bitboard pieces) { return (escapes & ~cover(pieces | square_bb(c))) == 0; };
    const int backRank = def == WHITE ? 0 : 7;
    const Bitboard ownNear = near & b.pieces(def);
    const Piece moved = b.piece_on(last.to());
    bool f[MATE_FEATURE_NB] = {};
    int k = 0;
    f[k++] = std::popcount(checkers) == 1;
    f[k++] = ct == PAWN; f[k++] = ct == KNIGHT; f[k++] = ct == BISHOP; f[k++] = ct == ROOK; f[k++] = ct == QUEEN;
    f[k++] = dist(c, king) == 1;
    f[k++] = file_of(c) == file_of(king) || rank_of(c) == rank_of(king);
    f[k++] = file_of(c) != file_of(king) && rank_of(c) != rank_of(king) && std::abs(file_of(c) - file_of(king)) == std::abs(rank_of(c) - rank_of(king));
    f[k++] = dist(c, king) == 2;
    f[k++] = (guards & b.pieces(att, BISHOP)) != 0; f[k++] = (guards & b.pieces(att, KNIGHT)) != 0;
    f[k++] = (guards & b.pieces(att, ROOK)) != 0; f[k++] = (guards & b.pieces(att, QUEEN)) != 0;
    f[k++] = (guards & b.pieces(att, PAWN)) != 0; f[k++] = (guards & b.pieces(att, KING)) != 0;
    f[k++] = guards == 0;
    f[k++] = file_of(king) == 0 || file_of(king) == 7 || rank_of(king) == 0 || rank_of(king) == 7;
    f[k++] = king == A1 || king == H1 || king == A8 || king == H8;
    f[k++] = rank_of(king) == backRank;
    const PieceType types[] = {BISHOP, ROOK, QUEEN, KNIGHT, PAWN, KING};
    for (PieceType t : types) f[k++] = (cover(b.pieces(att, t) & ~square_bb(c)) & escapes) != 0;
    for (PieceType t : {BISHOP, ROOK, QUEEN, KNIGHT}) f[k++] = (cover(b.pieces(att, t) & ~square_bb(c)) & escapes & ~ck) != 0;
    for (PieceType t : {BISHOP, ROOK, QUEEN, KNIGHT}) f[k++] = team(b.pieces(att, t));
    f[k++] = (escapes & ~ck) == 0;
    f[k++] = last.to() == c;
    f[k++] = type_of(moved) == ROOK; f[k++] = type_of(moved) == BISHOP; f[k++] = type_of(moved) == QUEEN; f[k++] = type_of(moved) == KNIGHT;
    for (PieceType t : {KNIGHT, BISHOP, ROOK, QUEEN}) f[k++] = (king_attacks(c) & b.pieces(att, t)) != 0;
    f[k++] = std::popcount(ownNear) >= 2; f[k++] = std::popcount(ownNear) >= 3;
    f[k++] = (escapes & b.pieces(att)) != 0;
    f[k++] = (escapes & ~b.occupied()) == 0;
    f[k++] = (guards & ~b.pieces(att, KNIGHT)) != 0;
    f[k++] = guards != 0 && (guards & ~b.pieces(att, KNIGHT)) == 0;
    f[k++] = std::popcount(near & b.pieces(att, ROOK)) >= 2;
    f[k++] = (near & b.pieces(att, ROOK)) && (near & b.pieces(att, QUEEN));
    // A piece type is needed if, without its pieces (the checker kept), some escape square would be free.
    const Bitboard all = b.pieces(att);
    for (PieceType t : {BISHOP, ROOK, QUEEN, KNIGHT, PAWN, KING})
        f[k++] = (escapes & ~cover((all & ~b.pieces(att, t)) | square_bb(c))) != 0;
    // Only the checker and pieces of one type are needed: without everything else, still covered.
    for (PieceType t : {BISHOP, ROOK, QUEEN, KNIGHT})
        f[k++] = (escapes & ~cover(b.pieces(att, t) | square_bb(c))) == 0 && (escapes & ~ck) != 0;
    f[k++] = std::popcount(guards) >= 2;
    f[k++] = (def == WHITE ? rank_of(king) == 1 : rank_of(king) == 6);
    f[k++] = (escapes & ~cover(b.pieces(att, QUEEN))) == 0;
    {
        // The two squares diagonally behind the king, seen from the checker, hold its own pieces.
        const int df = file_of(king) - file_of(c), dr = rank_of(king) - rank_of(c);
        int own = 0;
        if ((df == 0) != (dr == 0) && dist(c, king) == 1) {
            for (int side : {-1, 1}) {
                const int ff = df == 0 ? file_of(king) + side : file_of(king) + df;
                const int rr = dr == 0 ? rank_of(king) + side : rank_of(king) + dr;
                if (ff < 0 || ff > 7 || rr < 0 || rr > 7) continue;
                const Piece pc = b.piece_on(make_square(ff, rr));
                if (pc != NO_PIECE && color_of(pc) == def) ++own;
            }
        }
        f[k++] = own == 2;
    }
    for (Motif m : {Motif::PILLSBURYS_MATE, Motif::OPERA_MATE, Motif::EPAULETTE_MATE, Motif::CORNER_MATE,
                    Motif::SWALLOWSTAIL_MATE, Motif::TRIANGLE_MATE, Motif::MORPHYS_MATE, Motif::BLIND_SWINE_MATE,
                    Motif::KILL_BOX_MATE, Motif::VUKOVIC_MATE, Motif::BALESTRA_MATE})
        f[k++] = has_motif(found, m);
    std::string bits(MATE_FEATURE_NB, '0');
    for (int i = 0; i < MATE_FEATURE_NB; ++i) if (f[i]) bits[i] = '1';
    return bits;
}

struct Puzzle {
    std::string id, fen, moves, themes;
};

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> parts;
    std::string part;
    std::istringstream in(s);
    while (std::getline(in, part, sep)) parts.push_back(part);
    return parts;
}

bool parse_puzzle(const std::string& line, Puzzle& p) {
    const auto f = split(line, ',');
    if (f.size() < 8 || f[0] == "PuzzleId") return false;
    p = {f[0], f[1], f[2], f[7]};
    return true;
}

// Which set a puzzle is in: a tenth of them (by a hash of the id) are the test set.
bool in_test_set(const std::string& id) {
    std::uint32_t h = 2166136261u;
    for (char c : id) h = (h ^ std::uint8_t(c)) * 16777619u;
    return h % 10 == 0;
}

struct Counts {
    long long tp = 0, fp = 0, fn = 0;
};

struct Example {
    long long index;
    std::string text;
};

struct Results {
    long long puzzles = 0, skipped = 0, untagged = 0;
    std::string featureLines;
    Counts counts[MOTIF_NB];
    std::vector<Example> examples;
};

struct Settings {
    std::string file = "data/lichess_db_puzzle.csv";
    std::string set = "dev";
    long long limit = -1;
    int threads = 0;
    int showMotif = -1;
    std::string showKind;
    int showCount = 10;
    std::string featureFile;
};

std::string describe(const Puzzle& p, const Board& start, const std::vector<Move>& line,
                     const std::vector<Tactic>& found) {
    std::string mine;
    for (const Tactic& t : found) {
        mine += std::string(motif_lichess_name(t.motif));
        mine += "@" + std::to_string(t.ply);
        if (t.piece != NO_SQUARE) mine += ":" + square_to_string(t.piece);
        mine += " ";
    }
    std::string s;
    s += "https://lichess.org/training/" + p.id + "\n";
    s += "  FEN     " + p.fen + "\n";
    s += "  line    " + line_to_san(start, line) + "\n";
    s += "  lichess " + p.themes + "\n";
    s += "  ours    " + mine + "\n";
    Board end = start;
    for (Move m : line) end.make_move(m);
    s += "  final   " + end.fen() + "\n";
    return s;
}

void check_puzzle(const Puzzle& p, long long index, const Settings& st, Results& r) {
    Board board;
    if (!board.set_fen(p.fen)) { ++r.skipped; return; }
    std::vector<Move> line;
    Board b = board;
    for (const std::string& u : split(p.moves, ' ')) {
        const Move m = parse_uci(b, u);
        if (m.is_null()) { ++r.skipped; return; }
        line.push_back(m);
        b.make_move(m);
    }
    if (line.size() < 2) { ++r.skipped; return; }

    std::set<std::string> theirs;
    for (const std::string& t : split(p.themes, ' ')) theirs.insert(t);
    // Every puzzle Lichess's tagger has seen gets one of these. Some puzzles
    // have lost their themes (only "middlegame" or "endgame" is left), and
    // comparing with those would count every theme we find as a mistake.
    if (!theirs.count("mate") && !theirs.count("crushing") && !theirs.count("advantage") && !theirs.count("equality")) {
        ++r.untagged;
        return;
    }
    const std::vector<Tactic> found = find_tactics(board, line, 1);
    bool ours[MOTIF_NB] = {};
    for (const Tactic& t : found) ours[int(t.motif)] = true;

    ++r.puzzles;
    if (!st.featureFile.empty() && has_motif(found, Motif::MATE)) {
        bool classic = false;
        for (Motif m : {Motif::SMOTHERED_MATE, Motif::BACK_RANK_MATE, Motif::ANASTASIA_MATE, Motif::BODEN_MATE,
                        Motif::DOUBLE_BISHOP_MATE, Motif::DOVETAIL_MATE})
            classic |= has_motif(found, m);
        if (!classic) {
            Board end = board;
            for (Move m : line) end.make_move(m);
            r.featureLines += p.id + "\t" + mate_features(end, line.back(), found) + "\t";
            for (const std::string& t : theirs)
                if (t.size() > 4 && t.compare(t.size() - 4, 4, "Mate") == 0) r.featureLines += t + " ";
            r.featureLines += "\n";
        }
    }
    for (int m = 0; m < MOTIF_NB; ++m) {
        const bool lichess = theirs.count(motif_lichess_name(Motif(m))) > 0;
        Counts& c = r.counts[m];
        const char* kind = nullptr;
        if (ours[m] && lichess) { ++c.tp; kind = "tp"; }
        else if (ours[m]) { ++c.fp; kind = "fp"; }
        else if (lichess) { ++c.fn; kind = "fn"; }
        if (kind && m == st.showMotif && st.showKind == kind && int(r.examples.size()) < st.showCount)
            r.examples.push_back({index, describe(p, board, line, found)});
    }
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    Settings st;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--set" && i + 1 < argc) st.set = argv[++i];
        else if (a == "--limit" && i + 1 < argc) st.limit = std::atoll(argv[++i]);
        else if (a == "--mate-features" && i + 1 < argc) st.featureFile = argv[++i];
        else if (a == "--threads" && i + 1 < argc) st.threads = std::atoi(argv[++i]);
        else if (a == "--show" && i + 2 < argc) {
            const std::string name = argv[++i];
            st.showKind = argv[++i];
            for (int m = 0; m < MOTIF_NB; ++m)
                if (name == motif_lichess_name(Motif(m))) st.showMotif = m;
            if (st.showMotif < 0) { std::printf("unknown theme %s\n", name.c_str()); return 1; }
            if (i + 1 < argc && std::isdigit(static_cast<unsigned char>(argv[i + 1][0]))) st.showCount = std::atoi(argv[++i]);
        }
        else st.file = a;
    }
    if (st.threads <= 0) st.threads = std::max(1, int(std::thread::hardware_concurrency()));

    std::ifstream in(st.file);
    if (!in) { std::printf("can't open %s\n", st.file.c_str()); return 1; }

    std::vector<Results> results(st.threads);
    std::vector<std::pair<long long, Puzzle>> batch;
    std::string text;
    long long index = 0, taken = 0;
    bool done = false;
    while (!done) {
        batch.clear();
        while (batch.size() < 200000 && std::getline(in, text)) {
            Puzzle p;
            if (!parse_puzzle(text, p)) continue;
            const bool test = in_test_set(p.id);
            if ((st.set == "dev" && test) || (st.set == "test" && !test)) continue;
            if (st.limit >= 0 && taken >= st.limit) { done = true; break; }
            batch.push_back({index++, std::move(p)});
            ++taken;
        }
        if (batch.empty()) break;
        std::vector<std::thread> pool;
        for (int t = 0; t < st.threads; ++t)
            pool.emplace_back([&, t] {
                for (std::size_t k = t; k < batch.size(); k += st.threads)
                    check_puzzle(batch[k].second, batch[k].first, st, results[t]);
            });
        for (auto& th : pool) th.join();
        if (!in) break;
    }

    Results total;
    for (const Results& r : results) {
        total.puzzles += r.puzzles;
        total.skipped += r.skipped;
        total.untagged += r.untagged;
        for (int m = 0; m < MOTIF_NB; ++m) {
            total.counts[m].tp += r.counts[m].tp;
            total.counts[m].fp += r.counts[m].fp;
            total.counts[m].fn += r.counts[m].fn;
        }
        total.examples.insert(total.examples.end(), r.examples.begin(), r.examples.end());
    }
    if (!st.featureFile.empty()) {
        std::ofstream f(st.featureFile);
        f << "names";
        for (int i = 0; i < MATE_FEATURE_NB; ++i) f << ' ' << MATE_FEATURE_NAMES[i];
        f << '\n';
        for (const Results& r : results) f << r.featureLines;
    }

    if (st.showMotif >= 0) {
        std::sort(total.examples.begin(), total.examples.end(),
                  [](const Example& a, const Example& b) { return a.index < b.index; });
        for (int k = 0; k < std::min<int>(st.showCount, int(total.examples.size())); ++k)
            std::printf("%s\n", total.examples[k].text.c_str());
    }

    std::printf("%lld puzzles (%s set), %lld without themes, %lld unreadable\n\n", total.puzzles, st.set.c_str(),
                total.untagged, total.skipped);
    std::printf("%-18s %9s %9s %9s %7s %7s %7s\n", "theme", "lichess", "ours", "both", "prec", "recall", "F1");
    for (int m = 0; m < MOTIF_NB; ++m) {
        const Counts& c = total.counts[m];
        const double prec = c.tp + c.fp ? double(c.tp) / double(c.tp + c.fp) : 0;
        const double rec = c.tp + c.fn ? double(c.tp) / double(c.tp + c.fn) : 0;
        const double f1 = prec + rec > 0 ? 2 * prec * rec / (prec + rec) : 0;
        std::printf("%-18s %9lld %9lld %9lld %6.1f%% %6.1f%% %6.1f%%\n", motif_lichess_name(Motif(m)),
                    c.tp + c.fn, c.tp + c.fp, c.tp, 100 * prec, 100 * rec, 100 * f1);
    }
    return 0;
}
