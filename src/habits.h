#pragma once

#include <string>
#include <utility>
#include <vector>

#include "game_study.h"

// ---------------------------------------------------------------------------
// What keeps going wrong? The review explains one mistake at a time. This file
// looks at all mistakes of a player, over many games (game_study.h), and
// counts which kinds keep coming back, and when.
//
// What was found with study_games and habit_check, on 100 players with 40 games
// each (rules made on 60, these numbers are from the other 40):
//   - How many mistakes a player makes is their own: 0.69 correlation between
//     two halves of their games.
//   - Which kinds cost the most is nearly the same for everybody. So the order
//     here is a blend of the player's games and what is usual (see COST_SHARE).
//     After 20 games, the first one is among the first three in the player's
//     other games for 92%.
//   - Only three things are compared with other players. If one of them is
//     called more than usual after 20 games, it's more than usual in the
//     player's other games, too, in 76%, and 1.29 times the usual on average.
//     About one player in three has such a thing after 40 games.
// ---------------------------------------------------------------------------

// Every mistake is of exactly one kind.
enum class MistakeKind {
    HANGING,         // the move put a piece where it can be taken, or left it there
    THREAT,          // the opponent was already threatening it
    UNDOES,          // the moved piece had a job: protecting, shielding, keeping a square
    ALLOWS_TACTIC,   // the move makes a tactic possible: a fork, a pin
    ALLOWS_MATE,
    LOSES,           // it loses something, but not for a simple reason
    MISSES_MATE,
    MISSES_WIN,      // the player could have won something
    SLOW,            // something had to be done at once
    OTHER,           // nobody can say
    COUNT
};
constexpr int MISTAKE_KINDS = int(MistakeKind::COUNT);
MistakeKind kind_of(const StudiedMistake& m);
const char* kind_name(MistakeKind kind);  // for the tools: "hanging"

// One thing that happened more than once: a kind of mistake, or something that
// can be compared with other players.
struct Habit {
    enum What { KIND, OVERLOOKS, OPENING, ENDGAME };  // OVERLOOKS: HANGING or THREAT
    What what = KIND;
    MistakeKind kind = MistakeKind::OTHER;  // if it's a KIND
    int times = 0, games = 0;               // so many mistakes, in so many games
    double lost = 0;                        // points, by all of them
    // How many there would be if this player's mistakes were spread like those
    // of other players. 0: a KIND, that isn't compared (see habits.cpp).
    double usual = 0;
    bool more = false;                      // surely more than that
    std::vector<std::pair<int, int>> where; // which game, and which of its mistakes; the worst first
};
// Of one player's games: first the kinds, the most expensive first, then
// everything else that is surely more than usual.
std::vector<Habit> find_habits(const std::vector<StudiedGame>& games);
// For the tools: the same thing in other games, and what would be usual there.
std::pair<int, double> count_again(const Habit& habit, const std::vector<StudiedGame>& games);
const char* habit_name(const Habit& habit);  // "opening", or as kind_name

// What the Habits tab shows.
struct HabitReport {
    struct Example {
        int game = 0;      // of those given to habit_report
        int ply = 0;       // after so many moves, the mistake is the last of them
        std::string text;
    };
    struct Card {
        std::string heading;  // above it, if it's the first of a group
        std::string title;    // "You put pieces where they can be taken"
        std::vector<std::pair<std::string, std::string>> rows;  // "How often", "12 times in 9 of 40 games"
        std::vector<Example> examples;
    };
    std::string headline;
    std::vector<Card> cards;
    std::string note;
};
// Of one player's games.
HabitReport habit_report(const std::vector<StudiedGame>& games);
