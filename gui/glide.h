#pragma once

#include <QAbstractAnimation>

#include <algorithm>
#include <cmath>
#include <functional>

// A number that glides to where it should be, as if a soft spring pulled it
// there. It starts gently, arrives gently and never overshoots. And if it gets
// a new goal on the way, it keeps the speed it has: an animation from here to
// there would start again each time, which shows as jerks when the engine
// changes its mind ten times a second.
class Glide : public QAbstractAnimation {
public:
    // `quick` is how strong the spring is: it's (nearly) there after 6 / quick seconds.
    Glide(double start, double quick) : at(start), goal(start), quick(quick) {}

    double value() const { return at; }
    bool is_moving() const { return state() == Running; }
    std::function<void()> moved;  // called for every step

    void go_to(double newGoal) {
        goal = newGoal;
        if (at != goal && !is_moving()) last = 0, start();
    }
    void jump_to(double newGoal) {
        stop();
        at = goal = newGoal, speed = 0;
    }

    int duration() const override { return -1; }  // until it's there

protected:
    // Qt calls this about 60 times a second while it runs.
    void updateCurrentTime(int now) override {
        // If the app was busy for a moment, go on from here instead of leaping.
        const double seconds = std::min(now - last, 40) / 1000.0;
        last = now;
        if (seconds <= 0) return;
        // A spring with just enough friction not to swing ("critically damped").
        // This is its exact formula, so it's the same however long the steps are.
        const double away = at - goal, pull = speed + quick * away, left = std::exp(-quick * seconds);
        at = goal + (away + pull * seconds) * left;
        speed = (speed - quick * pull * seconds) * left;
        if (std::abs(at - goal) < NEAR && std::abs(speed) < NEAR * quick) jump_to(goal);
        if (moved) moved();
    }

private:
    static constexpr double NEAR = 0.0002;  // less than anyone can see: a fifth of a pixel on a big board
    double at, goal, quick, speed = 0;
    int last = 0;  // when the last step was, in ms since it started
};
