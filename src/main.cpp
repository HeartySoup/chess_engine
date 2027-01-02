#include <atomic>
#include <cctype>
#include <chrono>
#include <format>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "evaluate.h"
#include "movegen.h"
#include "network.h"
#include "notation.h"
#include "perft.h"
#include "search.h"
#include "tt.h"
#include "zobrist.h"

// The moves played so far, written like a scoresheet: "1. e4 e5 2. Nf3".
// Writing a move in SAN needs the position it was played in, so this takes
// a copy of the board, steps back to before the first move, then hands the
// moves to line_to_san, which replays them one at a time.
static std::string game_so_far(const Board& board) {
    Board b = board;  // a copy: the real board isn't touched
    std::vector<Move> moves;
    while (b.moves_made() > 0) {
        moves.insert(moves.begin(), b.last_move());  // newest is taken back first, so add at the front
        b.undo_move();
    }
    return moves.empty() ? "-" : line_to_san(b, moves);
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
static void handle_eval(const Board& board, std::istringstream& args, const EvalOptions& options) {
    std::string what;
    args >> what;
    if (what == "board")
        std::cout << eval_board(board) << std::flush;
    else
        std::cout << eval_breakdown(board, options) << std::flush;
}

// ---------------------------------------------------------------------------
// Searching
//
// "go" runs the search on a second thread, so this loop can keep reading
// commands while the engine thinks: a GUI sends "stop" to get the answer
// now, and "isready" to check the engine is still listening.
// ---------------------------------------------------------------------------

// The search thread and this one both write to the screen. Taking turns
// through this lock means their lines can never get mixed together.
static std::mutex outputMutex;

static void say(const std::string& text) {
    std::lock_guard<std::mutex> lock(outputMutex);
    std::cout << text << std::flush;
}

// A score the way UCI wants it: "cp 35" (centipawns), or "mate 3" (in moves;
// negative when it's the engine getting mated).
static std::string uci_score(int score) {
    return is_mate_score(score) ? std::format("mate {}", mate_in_moves(score))
                                : std::format("cp {}", score);
}

// A score for people, from White's view like an analysis board: "+0.35",
// or "#3" / "#-3" for White / Black giving mate in 3.
static std::string human_score(int score, Color sideToMove) {
    const int sign = (sideToMove == WHITE) ? 1 : -1;
    if (is_mate_score(score))
        return std::format("#{}", mate_in_moves(score) * sign);
    return std::format("{:+.2f}", score * sign / 100.0);
}

// Everything a report has found, the best line first.
static std::vector<SearchLine> all_lines(const SearchReport& r) {
    std::vector<SearchLine> lines{ { r.score, r.pv } };
    lines.insert(lines.end(), r.others.begin(), r.others.end());
    return lines;
}

// Reads what comes after "go":
//   go depth 8                        search 8 plies deep
//   go movetime 2000                  think for 2 seconds
//   go wtime 60000 btime 60000 winc 1000 binc 1000 [movestogo 20]
//                                     play with a clock: the engine picks its own time
//   go nodes 1000000                  visit this many positions
//   go infinite  (or just "go")       think until "stop"
static SearchLimits parse_go(std::istringstream& args) {
    SearchLimits limits;
    bool anyLimit = false;
    std::string token;
    while (args >> token) {
        if (token == "infinite")       { limits.infinite = true; }
        else if (token == "depth")     { args >> limits.depth; }
        else if (token == "movetime")  { args >> limits.moveTime; }
        else if (token == "wtime")     { args >> limits.time[WHITE]; }
        else if (token == "btime")     { args >> limits.time[BLACK]; }
        else if (token == "winc")      { args >> limits.inc[WHITE]; continue; }  // an increment alone isn't a limit
        else if (token == "binc")      { args >> limits.inc[BLACK]; continue; }
        else if (token == "movestogo") { args >> limits.movesToGo; continue; }
        else if (token == "nodes")     { args >> limits.nodes; }
        else continue;                 // ignore anything we don't support yet (e.g. ponder)
        anyLimit = true;
    }
    if (!anyLimit)
        limits.infinite = true;
    return limits;
}

// The search running in the background, if there is one.
struct BackgroundSearch {
    std::thread thread;
    std::atomic<bool> stop{false};
    bool infinite = false;

    // Start searching a copy of the board. Reports each depth as a UCI
    // "info" line, and the answer as "bestmove".
    // The table is shared, not copied: nothing else touches it while the
    // search runs, because every command except isready halts the search first.
    void start(const Board& board, const SearchLimits& limits, const SearchOptions& options, TranspositionTable& tt) {
        halt();
        infinite = limits.infinite;
        thread = std::thread([this, board, limits, options, &tt] {
            const Move best = search(board, limits, options, tt, stop, [](const SearchReport& r) {
                const auto ms = static_cast<std::uint64_t>(std::max<std::int64_t>(1, r.timeMs));
                std::string text;
                int number = 0;
                for (const SearchLine& line : all_lines(r)) {  // one "info" for each, numbered by "multipv"
                    std::string pv;
                    for (Move m : line.pv)
                        pv += ' ' + m.to_uci();
                    text += std::format("info depth {} seldepth {} multipv {} score {} nodes {} nps {} hashfull {} time {} pv{}\n",
                                        r.depth, r.selDepth, ++number, uci_score(line.score), r.nodes,
                                        r.nodes * 1000 / ms, r.hashfull, r.timeMs, pv);
                }
                say(text);
            });
            say("bestmove " + best.to_uci() + '\n');
        });
    }

    // Ask the search to finish now, and wait until it has sent its bestmove.
    void halt() {
        if (thread.joinable()) {
            stop = true;
            thread.join();
        }
        stop = false;
    }

    // Wait for the search to finish by itself. (An infinite one never
    // would, so it's told to stop.)
    void wait() {
        if (infinite)
            stop = true;
        if (thread.joinable())
            thread.join();
        stop = false;
    }
};

// What the search skipped, from its counters (shown after `analyze`).
static std::string search_stats_text(const SearchStats& s, const SearchOptions& o) {
    std::string t = "What saved work:\n";
    t += std::format("  transposition table  : {} positions answered from memory\n", s.ttCutoffs);
    if (s.cutoffs > 0)
        t += std::format("  move ordering        : {:.0f}% of cutoffs came from the first move tried\n",
                         100.0 * double(s.firstMoveCutoffs) / double(s.cutoffs));
    if (o.nullMove)
        t += std::format("  null-move pruning    : {} positions cut off after passing\n", s.nullMoveCutoffs);
    if (o.lmr)
        t += std::format("  late move reductions : {} moves searched less deeply ({} of them looked good, so searched again)\n",
                         s.reducedMoves, s.reSearches);
    if (o.reverseFutility)
        t += std::format("  reverse futility     : {} positions given up on, being far above beta\n", s.reverseFutilityCutoffs);
    if (o.futility)
        t += std::format("  futility pruning     : {} quiet moves skipped, being far below alpha\n", s.futilityPruned);
    if (o.lateMovePruning)
        t += std::format("  late move pruning    : {} quiet moves skipped, late in the order\n", s.lateMovesPruned);
    if (o.see)
        t += std::format("  exchange (SEE)       : {} captures skipped that lose material\n", s.seePruned);
    if (o.iir)
        t += std::format("  iterative reduction  : {} positions searched a ply less, the table knowing no move\n", s.iirReductions);
    if (o.aspiration)
        t += std::format("  aspiration windows   : {} times a depth was redone with a wider window\n", s.aspirationFails);
    return t;
}

// Debug command (not UCI):  analyze [depth]
// Thinks about the current position and shows each depth's result as a
// readable table, with the expected line in standard notation. Without a
// depth it thinks for 5 seconds. Runs right here (not on the search
// thread), so it answers before the next command is read.
static void handle_analyze(const Board& board, std::istringstream& args, const SearchOptions& options,
                           TranspositionTable& tt) {
    SearchLimits limits;
    int depth = 0;
    if (args >> depth && depth > 0)
        limits.depth = depth;
    else
        limits.moveTime = 5000;

    MoveList legal;
    generate_legal_moves(board, legal);
    if (legal.size() == 0) {
        std::cout << (board.in_check() ? "Checkmate: no moves to analyze.\n" : "Stalemate: no moves to analyze.\n") << std::flush;
        return;
    }

    std::cout << "Scores are from White's view (+ good for White, #3 = White mates in 3).\n\n"
              << std::format("{:>7}  {:>7}  {:>11}  {:>8}  {}\n", "depth", "score", "positions", "time", "best line");
    SearchReport last{};
    std::atomic<bool> neverStop{false};
    const Move best = search(board, limits, options, tt, neverStop, [&](const SearchReport& r) {
        std::cout << std::format("{:>7}  {:>7}  {:>11}  {:>5} ms  {}\n",
                                 std::format("{}/{}", r.depth, r.selDepth), human_score(r.score, board.side_to_move()),
                                 r.nodes, r.timeMs, line_to_san(board, r.pv));
        for (const SearchLine& line : r.others)  // (with the MultiPV option)
            std::cout << std::format("{:>7}  {:>7}  {:>11}  {:>8}  {}\n", "", human_score(line.score, board.side_to_move()),
                                     "", "", line_to_san(board, line.pv));
        std::cout << std::flush;
        last = r;
    });

    Board copy = board;  // to_san plays the move to look for check, so it needs a board it may change
    const auto ms = static_cast<std::uint64_t>(std::max<std::int64_t>(1, last.timeMs));
    std::cout << std::format("\nBest move: {}   ({} positions in {} ms, {} per second)\n\n",
                             to_san(copy, best), last.nodes, last.timeMs, last.nodes * 1000 / ms)
              << search_stats_text(last.stats, options)
              << std::format("  table is {:.1f}% full\n", last.hashfull / 10.0) << std::flush;
}

// Which techniques are on, as one line: "history pvs aspiration null-move lmr".
static std::string options_text(const SearchOptions& o) {
    std::string s;
    for (auto [on, name] : { std::pair{o.history, "history"}, {o.continuationHistory && o.history, "continuation"}, {o.pvs, "pvs"}, {o.aspiration, "aspiration"},
                             {o.nullMove, "null-move"}, {o.lmr, "lmr"}, {o.reverseFutility, "reverse-futility"},
                             {o.futility, "futility"}, {o.lateMovePruning, "lmp"}, {o.see, "see"}, {o.iir, "iir"},
                             {o.keepMemory, "memory"}, {o.captureHistory, "capture-history"}, {o.quiescenceTable, "quiescence-table"},
                             {o.correction, "correction"}, {o.singular, "singular"}, {o.betterReductions, "better-reductions"},
                             {o.quietPruning, "quiet-pruning"} })
        if (on) s += std::string(s.empty() ? "" : " ") + name;
    if (s.empty()) s = "none (plain alpha-beta)";
    if (o.threads > 1) s += std::format(", {} threads", o.threads);
    return o.multiPv > 1 ? s + std::format(", {} lines", o.multiPv) : s;
}

// Which evaluation terms are off, as one line ("all on" if none).
static std::string eval_options_text(const EvalOptions& o) {
    std::string s;
    for (auto [on, name] : { std::pair{o.bishopPair, "bishop-pair"}, {o.passedPawns, "passed-pawns"},
                             {o.pawnStructure, "pawn-structure"}, {o.mobility, "mobility"}, {o.rookFiles, "rook-files"},
                             {o.kingSafety, "king-safety"}, {o.endgameScaling, "endgame-scaling"} })
        if (!on) s += std::string(s.empty() ? "" : " ") + name;
    return s.empty() ? "all terms on" : "off: " + s;
}

// Debug command (not UCI):  bench [depth]
// Searches a fixed set of positions to a fixed depth, each starting with an
// empty table, and adds up the positions visited and the time taken.
//   - The total is a fingerprint of the search: it only changes when the
//     search itself changes.
//   - It shows how much work each technique saves: switch one off with
//     setoption (e.g. setoption name NullMovePruning value false) and run
//     bench again.
static void handle_bench(std::istringstream& args, const SearchOptions& options) {
    int depth = 10;
    if (!(args >> depth) || depth < 1)
        depth = 10;

    struct BenchPosition { const char* name; const char* fen; };
    std::vector<BenchPosition> positions;
    for (const PerftCase& c : PERFT_SUITE)
        positions.push_back({ c.name, c.fen });
    positions.push_back({ "ruy lopez",  "r1bqk2r/1pppbppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQ1RK1 w kq - 4 6" });
    positions.push_back({ "qgd",        "rnbq1rk1/ppp1bppp/4pn2/3p2B1/2PP4/2N1PN2/PP3PPP/R2QKB1R b KQ - 2 6" });
    positions.push_back({ "fine 70",    "8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1" });
    positions.push_back({ "rook ending", "1K1k4/1P6/8/8/8/8/r7/2R5 w - - 0 1" });

    std::cout << std::format("bench: depth {}, techniques: {}\n       evaluation: {}\n\n", depth,
                             options_text(options), options.network && network::ready() ? "neural network" : eval_options_text(options.eval))
              << std::format("{:<13} {:>8}  {:>7}  {:>11}  {:>8}\n", "position", "best", "score", "positions", "time");
    TranspositionTable tt;
    std::atomic<bool> neverStop{false};
    std::uint64_t totalNodes = 0;
    std::int64_t totalMs = 0;
    for (const BenchPosition& p : positions) {
        Board board;
        board.set_fen(p.fen);
        tt.clear();
        SearchLimits limits;
        limits.depth = depth;
        SearchReport last{};
        const auto start = std::chrono::steady_clock::now();
        const Move best = search(board, limits, options, tt, neverStop, [&](const SearchReport& r) { last = r; });
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        Board copy = board;
        std::cout << std::format("{:<13} {:>8}  {:>7}  {:>11}  {:>5} ms\n", p.name, to_san(copy, best),
                                 human_score(last.score, board.side_to_move()), last.nodes, ms) << std::flush;
        totalNodes += last.nodes;
        totalMs += ms;
    }
    std::cout << std::format("\nTotal: {} positions in {} ms ({} per second)\n", totalNodes, totalMs,
                             totalNodes * 1000 / std::uint64_t(std::max<std::int64_t>(1, totalMs))) << std::flush;
}

// The castling rights as FEN writes them: "KQkq", or "-" for none.
static std::string castling_string(int rights) {
    std::string s;
    if (rights & WHITE_OO)  s += 'K';
    if (rights & WHITE_OOO) s += 'Q';
    if (rights & BLACK_OO)  s += 'k';
    if (rights & BLACK_OOO) s += 'q';
    return s.empty() ? "-" : s;
}

// Debug command (not UCI): how this position's key is put together from the
// random numbers in zobrist.h, and a check that it equals the key the board
// has been keeping up to date move by move.
static void handle_key(const Board& board) {
    std::cout << "This position's key is all of these numbers XORed together:\n\n";
    int shown = 0;
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece p = board.piece_on(Square(s));
        if (p == NO_PIECE)
            continue;
        std::cout << std::format("  {} {}  {:016X}", piece_to_char(p), square_to_string(Square(s)), ZOBRIST.piece[p][s])
                  << (++shown % 3 == 0 ? "\n" : "");
    }
    if (shown % 3 != 0)
        std::cout << '\n';

    const int rights = board.castling_rights();
    std::cout << std::format("\n  castling {:<6}  {:016X}{}\n", castling_string(rights), ZOBRIST.castling[rights],
                             rights == 0 ? "  (no rights: adds nothing)" : "");
    const Square ep = board.ep_square();
    if (board.en_passant_possible())
        std::cout << std::format("  en passant {}     {:016X}  (the {}-file)\n", square_to_string(ep),
                                 ZOBRIST.enPassantFile[file_of(ep)], char('a' + file_of(ep)));
    else if (ep != NO_SQUARE)
        std::cout << "  en passant -      (" << square_to_string(ep)
                  << " is the en passant square, but no pawn can take there, so it doesn't count)\n";
    if (board.side_to_move() == BLACK)
        std::cout << std::format("  black to move    {:016X}\n", ZOBRIST.blackToMove);
    else
        std::cout << "  white to move    (adds nothing: only black to move has a number)\n";

    const Key scratch = board.key_from_scratch();
    std::cout << std::format("  ---------------------------\n  key              {:016X}\n\n", scratch)
              << std::format("The board's running key: {:016X}  ({})\n", board.key(),
                             scratch == board.key() ? "the same" : "DIFFERENT: that's a bug") << std::flush;
}

// Debug command (not UCI): what the transposition table remembers about
// this position, and the line it leads to.
static void handle_tt(const Board& board, const TranspositionTable& tt) {
    if (tt.slots() == 0) {
        std::cout << "The transposition table is off (Hash 0). Turn it on with: setoption name Hash value 16\n" << std::flush;
        return;
    }
    std::cout << std::format("Transposition table: {} MB, {} slots, {:.1f}% of them in use\n\n",
                             tt.megabytes(), tt.slots(), tt.hashfull() / 10.0);
    TTEntry found;
    const TTEntry* entry = tt.probe(board.key(), found) ? &found : nullptr;
    if (!entry) {
        std::cout << std::format("Nothing stored for this position (key {:016X}). Try analyze first.\n", board.key()) << std::flush;
        return;
    }
    // Stored scores are from the side to move's view; people read White's.
    // Flipping the view also flips "at least" and "at most".
    const Color us = board.side_to_move();
    const char* bound = entry->bound == Bound::EXACT ? "exactly"
                      : ((entry->bound == Bound::LOWER) == (us == WHITE)) ? "at least" : "at most";
    Board copy = board;  // to_san plays the move to look for check
    std::cout << std::format("This position (key {:016X}):\n", board.key())
              << "  best move : " << (entry->move.is_null() ? std::string("none stored") : to_san(copy, entry->move)) << '\n'
              << std::format("  score     : {} {} (White's view)\n", bound, human_score(entry->score, us))
              << std::format("  depth     : {} plies\n", int(entry->depth));
    const std::vector<Move> line = line_from_tt(board, tt, 40);
    std::cout << "\nThe line the table remembers: " << (line.empty() ? std::string("-") : line_to_san(board, line))
              << '\n' << std::flush;
}

// The switches for the search techniques (see SearchOptions in search.h) and
// the evaluation terms (EvalOptions in evaluate.h), by their UCI option
// names. Names arrive in lowercase. nullptr = not one of them.
static const char* SWITCH_NAMES[] = {
    "HistoryHeuristic", "ContinuationHistory", "PVS", "AspirationWindows", "NullMovePruning", "LateMoveReductions",
    "ReverseFutility", "FutilityPruning", "LateMovePruning", "SEEPruning", "IIR",
    "KeepMemory", "CaptureHistory", "QuiescenceTable", "CorrectionHistory", "SingularExtensions", "BetterReductions", "QuietPruning", "NeuralNetwork",
    "BishopPair", "PassedPawns", "PawnStructure", "Mobility", "RookFiles", "KingSafety", "EndgameScaling",
};

// The most lines the MultiPV option accepts. (A position never has more than
// 218 legal moves, and the search reports at most one line per move.)
static constexpr int MAX_MULTI_PV = 218;

static bool* search_switch(SearchOptions& o, const std::string& name) {
    if (name == "historyheuristic")   return &o.history;
    if (name == "continuationhistory") return &o.continuationHistory;
    if (name == "pvs")                return &o.pvs;
    if (name == "aspirationwindows")  return &o.aspiration;
    if (name == "nullmovepruning")    return &o.nullMove;
    if (name == "latemovereductions") return &o.lmr;
    if (name == "reversefutility")    return &o.reverseFutility;
    if (name == "futilitypruning")    return &o.futility;
    if (name == "latemovepruning")    return &o.lateMovePruning;
    if (name == "seepruning")         return &o.see;
    if (name == "iir")                return &o.iir;
    if (name == "keepmemory")         return &o.keepMemory;
    if (name == "capturehistory")     return &o.captureHistory;
    if (name == "quiescencetable")    return &o.quiescenceTable;
    if (name == "correctionhistory")  return &o.correction;
    if (name == "singularextensions") return &o.singular;
    if (name == "betterreductions")   return &o.betterReductions;
    if (name == "quietpruning")       return &o.quietPruning;
    if (name == "neuralnetwork")      return &o.network;
    if (name == "bishoppair")         return &o.eval.bishopPair;
    if (name == "passedpawns")        return &o.eval.passedPawns;
    if (name == "pawnstructure")      return &o.eval.pawnStructure;
    if (name == "mobility")           return &o.eval.mobility;
    if (name == "rookfiles")          return &o.eval.rookFiles;
    if (name == "kingsafety")         return &o.eval.kingSafety;
    if (name == "endgamescaling")     return &o.eval.endgameScaling;
    return nullptr;
}

// UCI:  setoption name Hash value 64    the table's size in MB (0 turns it off)
//       setoption name Clear Hash       empty the table
//       setoption name MultiPV value 3  report the 3 best moves, not only the best
//       setoption name NullMovePruning value false   (and the other switches above)
static void handle_setoption(std::istringstream& args, TranspositionTable& tt, SearchOptions& options) {
    std::string token, name, value;
    args >> token;  // "name"
    while (args >> token && token != "value")
        name += (name.empty() ? "" : " ") + token;
    args >> value;
    for (char& c : name)
        c = char(std::tolower(static_cast<unsigned char>(c)));  // option names ignore case

    if (name == "hash") {
        int mb = -1;
        try { mb = std::stoi(value); } catch (...) {}
        if (mb < 0 || mb > 4096) {
            std::cout << "info string Hash must be a number of MB from 0 to 4096\n" << std::flush;
            return;
        }
        tt.resize(std::size_t(mb));
    } else if (name == "evalfile") {
        if (!network::load(value)) std::cout << "info string " << value << " isn't a network that fits this engine\n" << std::flush;
        else tt.clear();
    } else if (name == "clear hash") {
        tt.clear();
    } else if (name == "networkscale") {
        int percent = 0;
        try { percent = std::stoi(value); } catch (...) {}
        if (percent < 10 || percent > 400) {
            std::cout << "info string NetworkScale must be a number from 10 to 400\n" << std::flush;
            return;
        }
        options.networkScale = percent;
        tt.clear();  // the scores in it are on the old scale
    } else if (name == "threads") {
        int count = 0;
        try { count = std::stoi(value); } catch (...) {}
        if (count < 1 || count > MAX_THREADS) {
            std::cout << std::format("info string Threads must be a number from 1 to {}\n", MAX_THREADS) << std::flush;
            return;
        }
        options.threads = count;
    } else if (name == "multipv") {
        int lines = 0;
        try { lines = std::stoi(value); } catch (...) {}
        if (lines < 1 || lines > MAX_MULTI_PV) {
            std::cout << std::format("info string MultiPV must be a number from 1 to {}\n", MAX_MULTI_PV) << std::flush;
            return;
        }
        options.multiPv = lines;
    } else if (bool* on = search_switch(options, name)) {
        if (value != "true" && value != "false") {
            std::cout << "info string " << name << " must be true or false\n" << std::flush;
            return;
        }
        *on = (value == "true");
    } else {
        std::cout << "info string unknown option '" << name << "'\n" << std::flush;
    }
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
        "  analyze [depth]       think, and show each depth's score and best line in standard\n"
        "                          notation (without a depth: think for 5 seconds)\n"
        "  key                   how this position's Zobrist key is made\n"
        "  tt                    what the transposition table remembers about this position\n"
        "  bench [depth]         search a fixed set of positions (default depth 10): total positions and time\n"
        "  help                  this list\n"
        "Position commands (UCI):\n"
        "  position startpos [moves ...]    load the starting position, then play the moves\n"
        "  position fen <fen> [moves ...]   load any position, then play the moves\n"
        "  ucinewgame            reset to the starting position and empty the table\n"
        "  setoption name Hash value <MB>   transposition table size (default 16; 0 = off)\n"
        "  setoption name Clear Hash        empty the transposition table\n"
        "  setoption name MultiPV value <n>  show the n best moves with their lines (default 1)\n"
        "  setoption name Threads value <n>  search with n threads together (default 1)\n"
        "  setoption name <switch> value <true|false>   turn a search technique or an evaluation\n"
        "                          term on or off (all on by default):\n"
        "                          search: HistoryHeuristic, ContinuationHistory, PVS, AspirationWindows,\n"
        "                                  NullMovePruning, LateMoveReductions, ReverseFutility,\n"
        "                                  FutilityPruning, LateMovePruning, SEEPruning, IIR\n"
        "                          evaluation: BishopPair, PassedPawns, PawnStructure, Mobility,\n"
        "                                  RookFiles, KingSafety, EndgameScaling\n"
        "  go depth <n>          search n plies deep, then answer with bestmove\n"
        "  go movetime <ms>      think for that many milliseconds\n"
        "  go wtime <ms> btime <ms> [winc <ms> binc <ms>]   play with a clock\n"
        "  go infinite           think until stop (so does a plain go)\n"
        "  stop                  answer now with the best move found so far\n"
        "  quit                  exit\n" << std::flush;
}

int main() {
    init_attack_tables();  // must run before anything uses the attack tables

    Board board;  // starts in the standard starting position
    TranspositionTable tt;  // the search's memory, kept from one search to the next
    SearchOptions options;  // which search techniques are on (setoption changes them)
    BackgroundSearch searching;

    std::string line;
    while (std::getline(std::cin, line)) {
        // Split the line into the command word and the rest (its arguments).
        std::istringstream args(line);
        std::string cmd;
        args >> cmd;

        // Any command except "isready" ends a search that's still running
        // (it answers with its bestmove first). "stop" does nothing else.
        if (cmd != "isready")
            searching.halt();

        if (cmd == "uci") {
            std::cout << "id name MyEngine\n"
                << "id author Lucas Ma\n"
                << std::format("option name Hash type spin default {} min 1 max 4096\n", TranspositionTable::DEFAULT_MB)
                << "option name Clear Hash type button\n"
                << "option name EvalFile type string default <built in>\n"
                << "option name NetworkScale type spin default 150 min 10 max 400\n"
                << std::format("option name MultiPV type spin default 1 min 1 max {}\n", MAX_MULTI_PV)
                << std::format("option name Threads type spin default 1 min 1 max {}\n", MAX_THREADS);
            SearchOptions defaults;
            for (const char* name : SWITCH_NAMES) {
                std::string lower = name;
                for (char& c : lower)
                    c = char(std::tolower(static_cast<unsigned char>(c)));
                std::cout << "option name " << name << " type check default "
                          << (*search_switch(defaults, lower) ? "true" : "false") << '\n';
            }
            std::cout << "uciok\n" << std::flush;
        }
        else if (cmd == "setoption") {
            handle_setoption(args, tt, options);
        }
        else if (cmd == "isready") {
            say("readyok\n");  // may arrive mid-search: answer at once, through the output lock
        }
        else if (cmd == "ucinewgame") {
            board.set_fen(START_FEN);
            tt.clear();  // a new game: nothing remembered from the last one is any use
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
            handle_eval(board, args, options.eval);
        }
        else if (cmd == "go") {
            searching.start(board, parse_go(args), options, tt);
        }
        else if (cmd == "analyze") {
            handle_analyze(board, args, options, tt);
        }
        else if (cmd == "bench") {
            handle_bench(args, options);
        }
        else if (cmd == "key") {
            handle_key(board);
        }
        else if (cmd == "tt") {
            handle_tt(board, tt);
        }
        else if (cmd == "help") {
            print_help();
        }
        else if (cmd == "quit") {
            break;
        }
    }

    // The input has ended (or "quit"). If commands were piped in from a file
    // and the last was e.g. "go depth 8", let that search finish and answer.
    searching.wait();
}
