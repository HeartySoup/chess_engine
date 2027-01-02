#pragma once

#include <QElapsedTimer>
#include <QMainWindow>

#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "board.h"
#include "engine.h"  // Analysis, kept in the window
#include "game.h"
#include "habit_book.h"
#include "looks.h"
#include "move.h"
#include "review.h"

class BoardWidget;
class MovesWidget;
class OnlineGames;
class Engine;
class Explainer;
class QuietExplainer;
class MoveExplainer;
class EvalBar;
class LineLabel;
class QScrollArea;
class QFrame;
class HabitPanel;
class PlanPanel;
class Planner;
class PlayerBar;
class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QMenu;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTimer;
struct AccountChoice;
class ReviewGraph;
class Reviewer;
class Studier;

// ---------------------------------------------------------------------------
// The program's window, laid out like the chess websites: on the left the
// board, with the evaluation bar next to it and a bar for each player above
// and below it. On the right a panel: at the top what the engine thinks, and
// once the game is reviewed, the review's graph and what it says about the
// move on the board. Those are always in sight. Under them five tabs:
//   Moves:  the opening, the moves of the game, and a box with the position
//           as FEN, which you can edit
//   Review: how accurately each side played, and how many of each kind of move
//   Games:  the games of the file or account
//   Plan:   what either side should try to do in the position
//   Habits: what keeps going wrong in the games of a player
// and under the tabs, buttons to step through the moves and to start things.
//
// The window owns the game (`game`) and knows which move you are looking at
// (`current`). The widgets only show them. Every change goes through go_to,
// so they can't get out of step.
// ---------------------------------------------------------------------------
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // engineProgram: the engine to run, any program that speaks UCI.
    explicit MainWindow(const QString& engineProgram);

    // Opens a PGN file, or the games in this text. If there aren't any, they
    // return false and everything stays as it was.
    bool open_file(const QString& path);
    bool open_text(const QString& text, const QString& path = QString());
    // Shows these games (as PGN texts), the first one on the board.
    void open_games(std::vector<std::string> found, const QString& path);
    // ... games of this account, newest first. Its player comes at the bottom
    // of the board, and the list says which games they won.
    void open_account_games(std::vector<std::string> found, const QString& name, const QString& site);
    // For the start of the program: fetches the newest games of the account that
    // was asked for last. They open when they come, unless you have started
    // something else by then. Does nothing if no account was ever asked for.
    void load_last_account();
    // Writes all games that are open to this file.
    bool save_file(const QString& path);

protected:
    // The user wants to close the window. This can still refuse.
    void closeEvent(QCloseEvent* event) override;

private:
    void make_actions();

    // --- The game on the board ---
    // Switches to the position typed in the FEN box, if it is a valid one.
    void load_fen();
    void load_start_position();
    // Opens the position editor on the position on the board. If you set up
    // another one there, a new game starts from it.
    void set_up_position();
    // Starts an empty game from this position.
    void new_game(const Board& start);
    // Plays a move the user made on the board: goes to it if the game has it
    // already, or else adds it, as a variation if there are other moves.
    void play(Move move);
    // Steps along the line you are looking at. At the end of a variation,
    // forward goes on with the engine's best line, and adds its moves.
    void back();
    void forward();
    // The move forward would add here, from the engine's best line. Nothing if
    // this isn't the end of a variation, or the engine hasn't said anything yet.
    std::optional<Move> next_engine_move() const;
    void delete_move();
    void make_main_line();
    // Shows the position after this move. Everything in the window matches it
    // from then on.
    void go_to(int node);
    // Which of the things you can do are possible now.
    void update_actions();
    // Some moves were added, deleted, or put in another order.
    void game_changed();
    // Shows `game` from its beginning, after it was replaced by another.
    void show_game();

    // --- Files ---
    void open();
    bool save();
    bool save_as();
    // Analyzes the game or position that was copied. If there's none, shows
    // the box to paste one into.
    void paste_game();
    // Shows the game (PGN) or position (FEN) in this text. NOTHING if there
    // is none in it; STAYED if the user would rather keep the game they have.
    enum class Loaded { GAME, NOTHING, STAYED };
    Loaded load_text(const QString& text);
    // The game pasted into the box, and maybe its review right away.
    void load_pasted(bool andReview);
    // Asks for a Chess.com or Lichess account, and fetches its games.
    void load_account();
    // Fetches the newest games of the account in the list, or else of the one
    // asked for last. New ones are added to the list.
    void refresh_games();
    // Why games are fetched: the program has just started, you asked for an
    // account, or you want what is new.
    enum class Fetch { START, ASKED, REFRESH };
    void fetch_games(const AccountChoice& choice, Fetch why);
    void fetch_ended();
    // Is the board as it was when the program started, with nothing to lose?
    bool nothing_started() const;
    void account_loaded(const std::vector<std::string>& found);
    // Puts those that aren't in the list yet where they belong in it, and shows
    // the newest. The others stay as they are, with the moves you added to them.
    void add_new_games(const std::vector<std::string>& found);
    // Asks whether to save, if a file has changes that would be lost. False if
    // the user would rather stay.
    bool may_leave();
    void choose_game(int index);
    // Reads this game of the file and shows it.
    void load_game(int index);
    // Writes the changes to the game on the board into `games`.
    void store_game();
    void show_games();  // fills the list of games
    void show_file_name();

    // --- Looks ---
    void flip_board();
    // Puts on the colors, and the pictures on the buttons that are drawn in them.
    void use_colors_and_pictures();
    // The names and the pieces taken, above and below the board.
    void show_players();

    // --- The review ---
    // Starts a review of the main line, or stops the one that is running.
    void review_game();
    // The engine has looked at the position after this many moves.
    void position_reviewed(int index, const Analysis& analysis);
    void finish_review();
    // Forgets the review: there's another game now.
    void clear_review();
    // Shows what is known so far: the graph, the numbers of mistakes, the button.
    void show_review();
    // ... and what it says about the move on the board.
    void show_verdict();
    // ... and why, in words (see explainer.h): what the opponent can do after
    // a mistake, and what the best move does. Asks for the lines if they
    // aren't known yet (first in line if `urgent`); empty until they are.
    // `grade` is what the card shows for the move; `answer` is the engine's
    // line after it, from the review (shown if no line stands out).
    // `better`: the review's best line from before the move, if it has one.
    void show_explanation(int node, Grade grade, const std::vector<Move>& answer, double lost, const std::vector<Move>& better);
    // The graph and the card, on the tabs where they belong.
    void show_review_part();
    void ask_explanations(int node, Grade grade, bool urgent);
    // Has why the quiet mistakes of the review were mistakes worked out: those
    // where it's known by now that no tactic explains them.
    void ask_quiet();
    // Is it such a mistake? Not before the winning lines around it are known.
    bool is_quiet_mistake(int node, Grade grade);
    // The icons in the list of moves: the review's, and quick ones.
    void update_grades();
    // A quick verdict on a move the review doesn't have, from what the live
    // engine thought of the positions before and after it: those two, ready
    // for grade_move. Nothing until it has looked at both long enough.
    std::optional<std::pair<ReviewedPosition, ReviewedPosition>> quick_look(int node);

    // --- The game plan ---
    // Makes the plan for the side to move in the position on the board, or
    // shows it if it's known already.
    void make_plan();
    // Shows the plan for the position on the board, if there is one. Or else the
    // one of a position before it, from which these moves are being tried out.
    void show_plan();
    // The move after which the shown plan starts, or is being made: `current`, or
    // one before it. `current` too if there is none.
    int plan_home() const;
    static constexpr int PLAN_LASTS = 24;  // moves of both sides: what a plan says doesn't reach further
    // Puts the labels on the board (board_labels.h) while the Plan tab is open:
    // those of the plan, or before there is one what can be seen at once.
    void show_labels();
    void set_labels_shown(bool shown);

    // --- Habits ---
    // The games in the list have changed: whose habits could it be about?
    void find_players();
    // Shows what is known about the player chosen in the Habits tab, and how
    // many of the games in the list are still to be studied.
    void show_habits();
    // Those games, and whether the player has White. At most MOST_GAMES.
    std::vector<std::pair<Game, bool>> games_to_study() const;
    static constexpr int MOST_GAMES = 200;
    // Studies them, or stops.
    void study_games();
    // Opens the game of an example, at the move.
    void open_example(int index, int ply);

    // --- The engine ---
    // Tells the engine what to do now: think about `board`, or rest because
    // it's switched off or the game is over.
    void update_engine();
    // The engine found out more: remember it for the grades, and show it
    // (a moment later, if it was shown only just now).
    void show_analysis(const Analysis& analysis);
    // Shows `waitingLines`: the bar and the rows.
    void show_lines();
    // Shows as many rows as there are lines to look for, and tells the engine.
    void change_line_count();
    // A move in one of the engine's rows was clicked: plays that row's moves
    // up to it (as a variation, if the game went another way), and goes there.
    void play_line(int row, int count);
    // Plays the first `count` of these moves from the position after `from`
    // (as a variation where the game went another way), and goes there.
    void play_moves(int from, const std::vector<Move>& moves, int count);
    // Empties the rows from this one on.
    void clear_lines(int first = 0);
    // The engine isn't there. Everything else keeps working.
    void engine_failed(const QString& reason);

    Game game;
    int current = Game::ROOT;                // the move you are looking at: a node of the game
    std::vector<int> line = { Game::ROOT };  // the line it is in, from the first move to the last
    Board board;                             // the position after it, which remembers the moves played

    // The file that's open: all its games as text. Only the one on the board
    // is ever read in full. Without a file there is just one, the board's.
    QString filePath;
    // The games came from this account, not a file. "" if they didn't.
    QString accountName, accountSite;
    Fetch fetchedFor = Fetch::ASKED;  // ... the games on their way, or that came last
    std::vector<std::string> games = { "" };
    int gameIndex = 0;
    bool gameEdited = false;   // the game on the board isn't in `games` yet
    bool gameDamaged = false;  // a part of it couldn't be read, so writing it would lose that part
    bool losesText = false;    // ... and that has happened: don't write over the file without asking

    Review review;                                // of the game on the board, empty if there is none
    // What the live engine said about each position it looked at, by node,
    // and how deep it looked: for quick grades of moves outside the review.
    struct LiveScore {
        int depth = 0;
        PositionScore score;
    };
    std::unordered_map<int, LiveScore> liveScores;
    std::unordered_map<int, ReviewedPosition> describedMoves;  // what quick_look worked out about each move
    std::vector<std::pair<int, int>> reviewMarks;  // the symbols that reviews have put into it

    // Qt deletes these together with the window: they are its children.
    Engine* engine;
    Reviewer* reviewer;
    Explainer* explainer;
    QuietExplainer* quietExplainer;
    MoveExplainer* moveExplainer;
    Planner* planner;
    PlanPanel* planPanel;
    bool labelsShown = true;    // signs on the pieces while the Plan tab is open
    HabitPanel* habitPanel;
    Studier* studier;
    HabitBook habitBook;                   // all games studied so far
    std::vector<StudiedGame> habitGames;   // ... and those that the Habits tab is about now
    EvalBar* evalBar;
    BoardWidget* boardWidget;
    PlayerBar* topBar;          // the player whose pieces are at the top
    PlayerBar* bottomBar;
    QTabWidget* tabs;
    QPushButton* flipButton;
    QPushButton* engineButton;  // stays down while the engine is on
    QPushButton *startButton, *setupButton;
    QSpinBox* lineCountBox;     // how many lines to look for
    QLabel* depthLabel;         // how deep and how fast it searches
    // One row for each line: its score, and the moves the engine expects.
    static constexpr int MAX_LINES = 5;
    QLabel* scoreLabels[MAX_LINES];
    LineLabel* moveLabels[MAX_LINES];
    std::vector<std::vector<Move>> engineLines;  // the moves of each row ...
    int engineLinesAt = Game::ROOT;              // ... in the position after this move
    // The engine answers many times a second, and each time the rows and
    // the bar are drawn again. Faster than the eye can follow, it
    // only slows the window down (while stepping through a game most of all),
    // so they are shown at most every LINES_EVERY ms. An answer that comes
    // sooner waits here for the timer.
    static constexpr int LINES_EVERY = 100;
    Analysis waitingLines;
    int waitingLinesAt = Game::ROOT;  // ... about the position after this move
    QTimer* linesTimer;
    QElapsedTimer linesShown;         // since the last time they were shown
    QLineEdit* fenBox;
    QLabel* titleLabel;         // who played, and the result
    QLabel* openingLabel;       // the name of the opening
    QListWidget* gameList;      // only there if the file has several games
    QLabel* gamesHint;          // ... and if not, this says what the tab is for
    QPushButton* accountButton;
    QPushButton* refreshButton;  // only there once an account was asked for
    QPlainTextEdit* pasteBox;   // in the Games tab: a game to paste in
    QLabel* pasteHint;          // ... and what went wrong with it
    QWidget* emptyMoves;        // instead of an empty move list: how to get moves
    OnlineGames* online;
    MovesWidget* movesWidget;
    // The review. Until there is one, only the hint in its tab shows.
    QLabel* reviewHint;
    QWidget* reviewBody;        // in the tab: accuracy and the counts
    QWidget* reviewPart;         // under the tabs: the card and the graph
    QFrame* reviewCard;
    QScrollArea* cardScroll;    // around the card: a long explanation scrolls when the window is low
    ReviewGraph* reviewGraph;
    QLabel* gradeIcon;          // the review's icon for the move on the board,
    QLabel* gradeLabel;         // ... its name,
    QLabel* verdictLabel;       // ... and what the review says about it
    // Why: after a mistake, what the opponent can do now, and its line (each
    // move can be clicked, like the engine's rows) ...
    QLabel* punishLabel;
    LineLabel* punishLine;
    // ... and what the best move does: the one played, or the one missed.
    QLabel* bestLabel;
    QLabel* whyLabel;           // what the best move is for (commentary.h)
    LineLabel* bestLine;
    struct ShownLine {
        int from = Game::ROOT;    // the moves are played from the position after this move
        std::vector<Move> moves;
    };
    ShownLine punishMoves, bestMoves;
    QLabel* sideNames[2];       // White's and Black's name, over their accuracy
    QLabel* accuracyLabels[2];
    static constexpr int GRADES = 9;  // Brilliant to Blunder
    QLabel* countLabels[GRADES][2];   // how often each side got each grade
    QLabel* gradeIcons[GRADES];
    QPushButton* reviewButton;

    // Things you can do. An action has a name, its keys, and whether it's
    // possible now; the menu and buttons both show the same ones.
    QAction *backAction, *forwardAction, *startAction, *endAction, *mainLineAction, *deleteAction;
    QMenu* movesMenu;  // for the right mouse button, in the list of moves
};
