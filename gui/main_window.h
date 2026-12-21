#pragma once

#include <QMainWindow>

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "game.h"
#include "move.h"
#include "review.h"

class BoardWidget;
class MovesWidget;
class OnlineGames;
class Engine;
class Opponent;
class EvalBar;
class PlayerBar;
class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPushButton;
class QSpinBox;
class QTabWidget;
class ReviewGraph;
class Reviewer;
struct BoardTheme;
struct GameChoice;
struct Analysis;

// ---------------------------------------------------------------------------
// The program's window, laid out like the chess websites: on the left the
// board, with the evaluation bar next to it and a bar for each player above
// and below it. On the right a panel: at the top what the engine thinks, and
// once the game is reviewed, the review's graph and what it says about the
// move on the board. Those are always in sight. Under them three tabs:
//   Moves:  the opening, the moves of the game, and a box with the position
//           as FEN, which you can edit
//   Review: how accurately each side played, and how many of each kind of move
//   Games:  the games of the file or account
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
    // Writes all games that are open to this file.
    bool save_file(const QString& path);
    // Starts a game against the engine.
    void start_playing(const GameChoice& choice);

protected:
    // The user wants to close the window. This can still refuse.
    void closeEvent(QCloseEvent* event) override;

private:
    void make_actions();

    // --- The game on the board ---
    // Switches to the position typed in the FEN box, if it is a valid one.
    void load_fen();
    void load_start_position();
    // Starts an empty game from this position.
    void new_game(const Board& start);
    // Plays a move the user made on the board: goes to it if the game has it
    // already, or else adds it, as a variation if there are other moves.
    void play(Move move);
    // Steps along the line you are looking at.
    void back();
    void forward();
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
    void paste_game();
    // Asks for a Chess.com or Lichess account, and fetches its games.
    void load_account();
    void account_loaded(const std::vector<std::string>& found);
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

    // --- Playing against the engine ---
    // The button: asks what kind of game to play, or whether to resign.
    void play_or_resign();
    // After every move and every step: is the game over, or is it the
    // engine's turn?
    void next_turn();
    // The game is over, for this reason. White's points, or nothing if nobody won or drew.
    void finish_playing(std::optional<double> whitePoints, const QString& reason);
    // Back to normal: the engine is there to help again.
    void stop_playing();

    // --- Looks ---
    void flip_board();
    void use_theme(const BoardTheme& theme);
    // Dark or light colors, as chosen in the menu (or as Windows has them).
    void use_window_colors(const QString& choice);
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

    // --- The engine ---
    // Tells the engine what to do now: think about `board`, or rest because
    // it's switched off or the game is over.
    void update_engine();
    // The engine found out more: show what it thinks now.
    void show_analysis(const Analysis& analysis);
    // Arrows on the board for the engine's best moves, or none.
    void show_arrows(bool shown);
    // Shows as many rows as there are lines to look for, and tells the engine.
    void change_line_count();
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
    QString windowColors;  // the choice in the menu
    // The games came from this account, not a file. "" if they didn't.
    QString accountName, accountSite;
    std::vector<std::string> games = { "" };
    int gameIndex = 0;
    bool gameEdited = false;   // the game on the board isn't in `games` yet
    bool gameDamaged = false;  // a part of it couldn't be read, so writing it would lose that part
    bool losesText = false;    // ... and that has happened: don't write over the file without asking

    std::optional<Color> playing;  // during a game against the engine: the side you play
    int playLevel = 0;             // ... and the engine's level
    bool engineWasOn = true;       // ... and whether it was thinking along before

    Review review;                                // of the game on the board, empty if there is none
    std::vector<std::pair<int, int>> reviewMarks;  // the symbols that reviews have put into it

    // Qt deletes these together with the window: they are its children.
    Engine* engine;
    Reviewer* reviewer;
    Opponent* opponent;
    EvalBar* evalBar;
    BoardWidget* boardWidget;
    PlayerBar* topBar;          // the player whose pieces are at the top
    PlayerBar* bottomBar;
    QTabWidget* tabs;
    QPushButton* flipButton;
    QPushButton* engineButton;  // stays down while the engine is on
    QPushButton* arrowsButton;  // ... while the arrows are on
    bool arrowsShown = true;
    std::vector<Move> engineArrows;  // what the engine would draw, shown or not
    QSpinBox* lineCountBox;     // how many lines to look for
    QLabel* depthLabel;         // how deep and how fast it searches
    // One row for each line: its score, and the moves the engine expects.
    static constexpr int MAX_LINES = 5;
    QLabel* scoreLabels[MAX_LINES];
    QLabel* moveLabels[MAX_LINES];
    QLineEdit* fenBox;
    QLabel* titleLabel;         // who played, and the result
    QLabel* openingLabel;       // the name of the opening
    QListWidget* gameList;      // only there if the file has several games
    QLabel* gamesHint;          // ... and if not, this says what the tab is for
    QPushButton* accountButton;
    OnlineGames* online;
    MovesWidget* movesWidget;
    // The review. Until there is one, only the hint in its tab shows.
    QLabel* reviewHint;
    QWidget* reviewBody;        // in the tab: accuracy and the counts
    QWidget* reviewTop;         // under the engine: the graph and the card
    ReviewGraph* reviewGraph;
    QLabel* gradeIcon;          // the review's icon for the move on the board,
    QLabel* gradeLabel;         // ... its name,
    QLabel* verdictLabel;       // ... and what the review says about it
    QLabel* sideNames[2];       // White's and Black's name, over their accuracy
    QLabel* accuracyLabels[2];
    static constexpr int GRADES = 9;  // Brilliant to Blunder
    QLabel* countLabels[GRADES][2];   // how often each side got each grade
    QLabel* gradeIcons[GRADES];
    QPushButton* reviewButton;
    QPushButton* playButton;

    // Things you can do. An action has a name, its keys, and whether it's
    // possible now; menus and buttons both show the same ones.
    QAction* arrowsAction;
    QAction *backAction, *forwardAction, *startAction, *endAction, *mainLineAction, *deleteAction;
    QMenu* movesMenu;
};
