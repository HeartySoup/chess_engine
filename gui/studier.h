#pragma once

#include <QElapsedTimer>
#include <QObject>

#include <deque>
#include <optional>
#include <utility>
#include <vector>

#include "game.h"
#include "game_study.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Studies many games in the background (game_study.h), for the Habits tab.
//
// Each engine takes a whole game and works through it alone, so with several
// engines several games are studied at the same time. They run with low
// priority: whatever else you do on the computer goes first.
// ---------------------------------------------------------------------------
class Studier : public QObject {
    Q_OBJECT

public:
    explicit Studier(const QString& engineProgram, QObject* parent = nullptr);

    // Studies these games, each for one player (true: White), instead of any earlier ones.
    void start(std::vector<std::pair<Game, bool>> games);
    void stop();
    bool running() const { return active; }
    int done() const { return finishedGames; }
    int of() const { return allGames; }
    // Roughly how many minutes are left; 0 if it's too early to tell.
    int minutes_left() const;

    // For the tests: only this part of the usual thinking (1/part).
    void set_part(int newPart) { part = newPart; }

Q_SIGNALS:
    void game_done(const StudiedGame& game);
    void finished();  // all of them
    void failed(const QString& reason);

private:
    struct Worker {
        Engine* engine;
        std::optional<GameStudy> study;  // what it's doing
    };
    void next_game(int worker);
    void look(int worker);

    static constexpr int MAX_ENGINES = 8;
    std::vector<Worker> workers;
    std::deque<std::pair<Game, bool>> waiting;
    int finishedGames = 0, allGames = 0;
    bool active = false;
    int part = 1;
    QElapsedTimer since;
};
