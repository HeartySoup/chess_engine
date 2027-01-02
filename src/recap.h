#pragma once

#include <map>
#include <string>
#include <vector>

#include "balance_story.h"
#include "board.h"
#include "board_study.h"
#include "plan.h"
#include "sacrifice.h"
#include "teamwork.h"

// ---------------------------------------------------------------------------
// A position, told the way a commentator would tell it in a recap of the game:
// to "you", in the order in which a player should think.
//
//   What's on the board  First look, before any move is thought of. Who has more
//                        pieces, and does the engine agree? What did their last
//                        move do, and is there something to take (NOTICE)? And
//                        what there is -> the plan that comes from it (LINK).
//   What they want       What would the other side play if you did nothing, why
//                        does it work, and what comes after it? If there is no
//                        threat: what would they like to do (WISH)?
//   The best move now    What does it do, and above all: how does it deal with
//                        that threat? It takes the piece, blocks, covers the
//                        square, or it hits back with a bigger threat. And what
//                        does it do besides defending? Then what it does about
//                        the things that were seen first (USE).
//   The longer plan      In quiet positions: where the pieces go (plan_story.h).
//   Looks good, but ...  A move that looks good, and what is wrong with it.
//   How it could go      The next few moves, and what is left after them.
//   Remember             What to take along to other games.
//
// Each of these is one question to the engine, asked by changing one thing and
// looking again, for much longer than the plan's many short looks. Nothing is
// told that didn't show there. The words are put together here; no part of it
// is written by a language model.
//
// Checked with Stockfish (tools/recap_check) on positions from games that
// weren't used for anything before. 340 positions: 94% of 820 claims are right,
// and in 85% of the positions nothing is wrong at all. The move is good in 96%,
// the score has the right name (or the one next to it) in 97%, the threat is
// real in 96 of 97, the move stops it in 30 of 31, "the only move" is right in
// 45 of 50, and what is warned about is bad in 91% of 130. "Wins ..." was
// right in only 19 of 26, so now it has to hold against their second-best
// answer, too: 16 of 16 on the last 140 positions. "The plan" (260 other
// positions): Stockfish's own play goes for the target in 42 of 45.
//
// How the threat is answered came later, checked on 170 other positions (from
// games that earlier work had used): 95% of 452 claims are right. What comes
// after the threat was right in 11 of 11, the move stops it in 27 of 27, and
// what the move threatens itself is real in 27 of 27. The plans in the rows are
// general advice, the way a trainer would give it; only what the line does for
// them is seen on the board.
//
// Then quiet positions got more to say: what they would like to do, the small
// things a move does (small_facts in move_facts.h), and what you would play
// next. On 179 positions (again from games used before): 94% of 530 claims are
// right; their wish is a good move in 36 of 38, your next one in 21 of 21.
// Warnings about other moves were right in 90% of 143; now not where the game
// was bad anyway and stays so (8 of 13): 93% of the other 130.
//
// Tried and dropped, because it was wrong too often: "it helps against X"
// (11 of 16), "it gets X ready" (6 of 8), and "these ideas keep coming up" for
// positions without a plan (about half).
//
// The best move has to be the one that the engine shows next to the board. That
// one may have looked for much longer, so its lines can be given to Recapper:
// then the recap is about its best move, and only the rest is asked for.
//
// Since it's told in this order (134 positions, from games used before): 95% of
// 423 claims are right. With the engine's lines the move is good in 42 of 44;
// without them in 81 of 90, where the version before had 80. "Nothing you have
// to stop" is right in 34 of 35, and what is warned about is bad in 48 of 50.
//
// Then it had to say why, not only what. A warning goes on until the loss can be
// seen (LEADS), or counts the pieces a few moves later (COSTS); "even, but it's
// your move" (TEMPO); what their last move left alone (LEFT); why a threat has
// no point any more; and which other moves are about as good (ALSO). On 144
// positions (from games used before, some of them also in this round): 95% of 551
// claims are right, and the move is good in 139. LEADS 4 of 5, COSTS 15 of 17,
// TEMPO 8 of 9, LEFT 3 of 4, ALSO 53 of 57. The first of these are few: that
// shows that they aren't nonsense, not how good they are.
//
// Many warnings still ended too early (19 of 50). Now, if nothing is won and no
// material is lost, they go on to the next move that attacks something. And a
// quiet move says so if it turns what they wanted into a mistake (SPOILS). On 120
// other positions: 93% of 483 claims are right, the move is good in 115, LEADS is
// right in 13 of 15, SPOILS in 2 of 2 (with an easier limit before: 3 of 4), and
// COSTS only in 9 of 12.
//
// Then sacrifices had to be told as what they are (sacrifice.h): what is given
// up, what it's for, whether it should be taken, and why the best move makes it
// fail. And whatever is only won some moves later comes with those moves. On
// 176 positions, 66 of them with a sacrifice: 94% of 733 claims are right, the
// move is good in 171, and what is said about taking the piece (ACCEPTS) in 32
// of 32.
//
// Then every sentence was read the way a player would: is it true on this board,
// does it follow from the one before, would a player say it like that? So a king
// row names what is missing and the square to break in on (king_view.h), a mate
// says why the king can't get away, a check what can be done about it, and rows
// that only counted squares are gone. On 115 positions from games never used
// before: 94% of 447 claims are right, and the move is good in 113.
//
// The weakest part were the warnings: "But then White has 9. e5" and no reason.
// Now they say what the answer threatens (LOOMS), or that the best move doesn't
// work after it any more (LATE), and COSTS comes with the moves. On 119
// positions from games never used before, next to the version before on the same
// ones: COSTS 5 of 5 (3 of 6), LOOMS 4 of 4, LATE 1 of 1, but LEADS only 9 of 12
// (13 of 15), and 93% of all claims, as before. 1 of 49 warnings has no real
// reason (4 of 49). So LEADS ("..., but then comes") is what is weakest now.
//
// Tried and dropped: what the line leads to in the end ("a few moves later your
// rooks are better", by comparing the imbalances). Less than half of that was
// also there after Stockfish's moves.
//
// Used like PlanBuilder: search position() with line_count() lines and
// nodes() nodes, and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Vision;

struct Recap {
    struct Part {
        enum Kind { STAND, THREAT, MOVE, NEXT, ALTERNATIVE, PLAN, LESSON, LINK, WISH, NOTICE, USE, IDEA, SIGHT } kind;
        std::string heading;       // "What White wants"
        std::string text;          // moves stand between two stars: "**19... Nxe3**"
        Bitboard squares = 0;      // to show on the board
        std::vector<Move> moves;
        // WISH: what they would like to do, if there is no threat (THREAT).
        // LINK: what is on the board ("Your two bishops"), and whether that's
        // good for "you". Only what is there: what to do about it comes later.
        // NOTICE: the same for what else there is to see; `text` says what
        // exactly is true about it.
        // USE: what the best move does about one of those two.
        // IDEA: a move that the board points to, and how good it is (finder.h).
        // SIGHT: a few words about something else that's on the board (sights.h).
        // PLAN: with a name it's one part of the plan ("Why here"), or, if it
        // `leads`, what to do later on about something that was seen.
        std::string name = {};
        bool good = true;
        bool leads = false;        // the text follows from the name: an arrow goes between them
        bool answers = false;      // ALTERNATIVE: a question that a NOTICE asks
        bool key = false;          // SIGHT, NOTICE, LINK: the best line does something about it
        // LINK: how it's called in the list of who has what (it stands under "You
        // have" or "White has"): "Two bishops", "White has only one".
        std::string has = {}, detail = {};
        bool strength = false;     // PLAN: how to use what you have, or to hold back what they have
        bool material = false;     // more pieces: of what a side has, the last to go
        bool tested = false;       // NOTICE: what matters most here, and that was tested (key_pieces.h): it stays longer
        bool whole = false;        // PLAN: what the game is about (whole_plan.h); LINK, NOTICE: what it builds on
        bool none = false;         // PLAN: there is no single plan, and why not
        bool concrete = false;     // PLAN, strength: which moves do it: that stays longer than general advice
        bool main = false;         // NOTICE, USE: the pawn that it's all about (key_target.h): the last one to go
        bool needsUse = false;     // NOTICE: only worth telling next to what the move does about it
    };
    static constexpr const char* GOES_ON = "How it could go";  // the heading of NEXT
    static constexpr const char* BOARD = "What's on the board";   // ... of STAND, NOTICE, LINK and SIGHT
    static constexpr const char* STRENGTHS = "Play to your strengths";  // ... of PLAN with `strength`
    static constexpr const char* IDEAS = "What you could think of";  // ... of IDEA
    static constexpr const char* BEST = "The best move now";      // ... of MOVE and USE
    Board start;
    std::string title;             // "Stop the threat first: 19... Nxe3"
    std::vector<Part> parts;
    std::optional<double> queens;  // what it is worth to White that the queens are on, if that was tried (king_danger.h)
    std::vector<Move> line;        // the best move, and how the game goes on
    std::vector<std::vector<Move>> lines;  // others that the text may name moves of (move_paths.h)
    LineScore score;               // for the side to move
    bool quiet = false;            // no threat and nothing to win: a plan matters more than the move
    bool over = false;             // nothing to tell: the game is over
    // How the game stands, for tell_recap: material first, then the score.
    std::string material, verdict;
    double materialValue = 0;      // in pawns, for the side to move
    Move trade;                    // for whoever is well ahead: a trade that is about as good as the best move
    Move threat;                   // what the other side would play, if doing nothing is bad (from the start, after a pass)
    bool left = false;             // the best move uses what their last move left alone
    Bitboard traps = 0;            // pieces that look free, but taking them is bad
    std::vector<std::vector<Move>> planWins;  // what the longer plan says will be won: see plan_why.h
    int wholeKind = 0;             // PlanText::Kind of the whole plan (whole_plan.h): for the tools
    std::vector<Aim> planAims;     // what the plan wins or drives away (teamwork.h): for recap_check
    std::vector<Idea> planIdeas;   // what the longer plan is about if it has no target: for recap_check
    std::vector<Theme> planTheme;  // ... or its target
};

// What the tools check with another engine: each claim, in numbers.
struct RecapClaim {
    enum Kind {
        STANDS,   // the score has this name: "winning"
        THREAT,   // doing nothing costs a lot, and this move is why
        STOPPED,  // the same move is no good any more after the best one
        ONLY,     // no other move keeps as much
        WORSE,    // this other move is clearly worse
        ENDS,     // ... and the score has this name after it
        WINS,     // the best move wins material
        FOLLOWS,  // the threat goes on like this, and it still costs as much
        MENACE,   // the best move threatens the last of these moves itself
        TRADE,    // this trade is about as good as the best move
        WISH,     // no threat, but the last of these is what they would play after a pass
        LIKES,    // ... and what you would play next, if they did nothing after the best move
        CALM,     // doing nothing costs little
        TAKES,    // taking this piece is as good as the best move
        MAY_TAKE, // ... or not as good, but no mistake
        LEADS,    // after a bad move it goes on like this: no mistakes in it, and it's still bad
        TEMPO,    // better only because it's your move
        COSTS,    // after a bad move this much material is lost, compared with now (state: in centipawns)
        LEFT,     // the best move was bad one move ago (a null move, and then it)
        ALSO,     // this other move is about as good
        SPOILS,   // after the best move, what they wanted to play (the last of these) is a mistake
        LOOMS,    // after a bad move and their answer, one more move of theirs would win something (moves: both, a pass, that move)
        LATE,     // after a bad move and their answer, the best move (the last of these) is a mistake
        ACCEPTS,  // a sacrifice is taken (the last of these), and that is no mistake of whoever gave it (state 1: but one to take it)
        GRABS,    // no threat, as little changes, but the last of these wins about this much (state: in centipawns)
        COUNT
    } kind;
    std::vector<Move> moves;  // from the start (a null move is a pass)
    int state = 0;            // STANDS, ENDS: see state_of
};

// Who has more pieces, in words that go on after nothing else: "You're up a
// rook for two pawns", "Material is even".
struct MaterialText { std::string text; double value = 0; };  // in pawns, for `us`
MaterialText material_text(const Board& b, Color us);

// A name for a score: 0 equal, 1 a bit better, 2 clearly better, 3 winning, 4
// completely winning, 5 mates; and the same below 0.
int state_of(LineScore s);
const char* state_text(int state);  // "clearly better", for whoever has the score

// Says "you" to that side: "Black's king" becomes "your king".
std::string to_you(std::string text, Color us);

class Recapper {
public:
    // The other side's move before it, if there was one, is taken from the board.
    // `seen`: the best lines of an engine that looked at it for longer, if there
    // is one. The first is the best move then.
    explicit Recapper(const Board& start, std::vector<PlanLine> seen = {});

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return wanted.lines; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;  // 0 to 1, roughly
    const Recap& result() const { return found; }
    const std::vector<RecapClaim>& claims() const { return claimed; }

    static constexpr int WIDE = 12000000, LOOK = 3000000, AGAIN = 6000000, GLANCE = 3000;  // nodes
    // The best move alone gets a longer look, after the one with four lines. That
    // changes it in 24 of 110 positions, and it loses 0.0045 points on average
    // then instead of 0.0064 (tools/best_move_check).
    static constexpr int DEEP = 36000000;
    static constexpr int TAKING = 40000000;  // whether something that looks free is a trap: that can take long to show
    // In points (0 to 1): 0.1 is about 0.9 pawns in an even game.
    // Ahead by this many pawns, trades help. (See tools/trade_check.cpp.)
    // "..., but then comes": so much worse (points) it has to be before and after
    // those moves. Of 160 that were told with 0.08, 131 were right. If a piece is
    // won in the end it was 41 of 44, so that keeps the 0.08; of the others 90 of
    // 116, and with 0.12 it's 58 of 65: where little is lost, it's often not true.
    static constexpr double CLEARLY = 0.12;
    static constexpr double LEAD = 2;
    static constexpr double THREAT = 0.1, WORSE = 0.08, ALONE = 0.1, SAME = 0.02, SPOILED = 0.07;

private:
    struct Question { Board at; int lines = 1, nodes = 0; };
    struct Missing {};  // as in Commentator
    const std::vector<PlanLine>& ask(const Board& at, int lines, int nodes);
    const std::vector<PlanLine>& best_lines();  // of the start, by the longest look at each
    void explain();
    void choose_line();
    void tell_stand();
    void tell_last();
    void tell_threat();
    void tell_move();
    std::string answer_text(const Board& after, const std::string& does, bool& counter, std::vector<Move>& show);
    std::string own_threat(const Board& after, const std::string& does, std::vector<Move>& show);
    std::string spoiled(const Board& after, std::vector<Move>& show);
    std::string next_idea(const Board& after, std::vector<Move>& show, bool alone);  // alone: there is nothing else to say about the move
    std::string point_of(const Board& at, const std::vector<Move>& line, Move first, bool big, bool small, std::vector<Move>& show);
    // A move that gives up material: what it costs, and what it's good for. None
    // if it isn't one, or if it isn't clear that it works.
    struct Offer { std::vector<Move> line; LineScore score; Sacrifice what; bool taken = false; std::string again; };  // (score: for whoever gives; taken: in the line itself)
    std::optional<Offer> offer_of(const Board& b, const std::vector<Move>& moves, LineScore score);
    std::string offer_text(const Board& b, const Offer& o, const std::vector<Move>& before);
    std::string again_text(const Board& b, Move take, LineScore score);
    std::string won_text(const Board& b, const std::vector<Move>& moves, double least);
    std::string cost_of(Move bad, const std::vector<Move>& line);
    std::string looming(const Board& at, const std::vector<Move>& line, Move bad, const std::string& does, std::vector<Move>& show);
    std::string too_late(const Board& at, Move bad, Move answer);
    std::string pinned_off(const Board& after) const;  // what seems to take back there, but is pinned
    std::string untouchable(const Board& after, std::vector<Move>& show);
    std::string refused(const Board& after, Move again, std::vector<Move>& show);
    std::string survives(const Board& there, const std::vector<Move>& line);
    std::string defused(const Board& after, Move again, Move reply);
    void tell_as_good();
    void tell_next();
    void tell_others();
    void tell_lesson();
    void add(Recap::Part::Kind kind, std::string heading, std::string text, Bitboard squares = 0, std::vector<Move> moves = {});

    Board start;
    std::vector<PlanLine> seen, merged;  // (merged: what best_lines() found)
    std::map<std::string, std::vector<PlanLine>> answers;
    Question wanted;
    bool finished = false;
    Recap found;
    std::vector<RecapClaim> claimed;

    // Worked out on the way, again each time.
    double bestPoints = 0;
    double secondPoints = 0;
    bool takesBack = false;
    Move threat;              // what they would play, if doing nothing is bad
    double threatCost = 0;
    Move followUp;            // what comes after it, if that is the point of it
    std::optional<Offer> given;  // ... and if it's a sacrifice
    Move wished;              // the same if it isn't bad: what they would like to play
    bool stopped = false;     // ... and it doesn't work any more
    bool wins = false;        // the best move wins something
    bool greedy = false;      // a move that takes something is what fails
    bool lessonTold = false;  // material for king safety: explained once
    bool lasts = true;        // or else the chance to win something is gone after a pass
};

// The recap as it's shown: with why the score is what it is, once that is known
// (balance_story.h), and with the longer plan. If something has to be done first,
// that's the plan for after it (vision.h).
Recap tell_recap(const Recap& recap, const BalanceStory* balance, const GamePlan* plan, const BoardStudy* study = nullptr, const Vision* vision = nullptr);

// Leaves out what matters least of all that is there: for when there's no room.
// False if everything left is needed.
bool shorten(Recap& recap);
// How much a row of the whole plan matters (0: the least, it goes first and comes back
// last). What to do about it and what it's built on matter most.
int plan_rank(const Recap::Part& p);
