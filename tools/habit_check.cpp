// Do habits (src/habits.h) come back? Takes some games of each player, looks
// for habits in them, and then looks at the player's other games.
//
//   habit_check FILE [--from P] [--to P] [--rounds N]
//
// FILE is from study_games, with players called P1, P2, ... A kind of mistake
// can also come back because everybody makes it. So the same is counted for an
// answer that is the same for all players: the kinds that cost everybody most.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "habits.h"

namespace {
using Games = std::vector<StudiedGame>;

std::vector<double> costs(const Games& games) {
    std::vector<double> sum(MISTAKE_KINDS);
    for (const StudiedGame& g : games) for (const StudiedMistake& m : g.mistakes) sum[int(kind_of(m))] += m.lost / double(games.size());
    sum[int(MistakeKind::OTHER)] = 0;
    return sum;
}
std::vector<int> order(const std::vector<double>& cost) {
    std::vector<int> all;
    for (int k = 0; k < MISTAKE_KINDS; ++k) all.push_back(k);
    std::stable_sort(all.begin(), all.end(), [&](int a, int b) { return cost[a] > cost[b]; });
    return all;
}
int common(const std::vector<int>& a, const std::vector<int>& b, int n) {
    int same = 0;
    for (int i = 0; i < n; ++i) same += std::find(b.begin(), b.begin() + n, a[i]) != b.begin() + n;
    return same;
}
// The kinds in the order that the app shows, then the others.
std::vector<int> shown(const Games& games) {
    std::vector<int> all;
    for (const Habit& h : find_habits(games)) if (h.what == Habit::KIND) all.push_back(int(h.kind));
    for (int k : order(costs(games))) if (std::find(all.begin(), all.end(), k) == all.end()) all.push_back(k);
    return all;
}
// Times, and what is usual, of the same thing in other games.
struct Again { int flagged = 0, more = 0; double times = 0, usual = 0; };
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    int from = 1, to = 1000000, rounds = 20;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--from" && i + 1 < argc) from = std::atoi(argv[++i]);
        else if (a == "--to" && i + 1 < argc) to = std::atoi(argv[++i]);
        else if (a == "--rounds" && i + 1 < argc) rounds = std::atoi(argv[++i]);
        else file = a;
    }
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    std::map<std::string, Games> players;
    for (StudiedGame& g : read_studies(text.str())) {
        const int p = std::atoi(g.player().c_str() + 1);
        if (p >= from && p <= to) players[g.player()].push_back(std::move(g));
    }
    std::erase_if(players, [](const auto& p) { return p.second.size() < 36; });
    std::printf("%zu players\n", players.size());
    std::mt19937 random(1);
    for (int size : {5, 10, 20}) {
        int n = 0, firstIn3 = 0, first = 0, three = 0, allFirstIn3 = 0, allFirst = 0, allThree = 0;
        std::map<std::string, Again> again;
        for (int round = 0; round < rounds; ++round)
            for (auto& [name, games] : players) {
                Games mixed = games;
                std::shuffle(mixed.begin(), mixed.end(), random);
                const Games some(mixed.begin(), mixed.begin() + size), rest(mixed.begin() + size, mixed.end());
                std::vector<double> others(MISTAKE_KINDS);  // what costs the other players
                for (const auto& [other, theirs] : players) if (other != name) {
                    const std::vector<double> c = costs(theirs);
                    for (int k = 0; k < MISTAKE_KINDS; ++k) others[k] += c[k];
                }
                const std::vector<int> mine = shown(some), truth = order(costs(rest)), same = order(others);
                ++n;
                first += mine[0] == truth[0]; firstIn3 += std::find(truth.begin(), truth.begin() + 3, mine[0]) != truth.begin() + 3; three += common(mine, truth, 3);
                allFirst += same[0] == truth[0]; allFirstIn3 += std::find(truth.begin(), truth.begin() + 3, same[0]) != truth.begin() + 3; allThree += common(same, truth, 3);
                for (const Habit& h : find_habits(some)) if (h.more) {
                    const auto [times, usual] = count_again(h, rest);
                    for (const std::string& key : {std::string(habit_name(h)), std::string("all")}) {
                        Again& a = again[key];
                        ++a.flagged; a.more += times > usual; a.times += times; a.usual += usual;
                    }
                }
            }
        std::printf("\nafter %d games, in the others:\n", size);
        std::printf("  the most expensive kind is the same  %2.0f%%   (same answer for all: %2.0f%%)\n", 100.0 * first / n, 100.0 * allFirst / n);
        std::printf("  ... is one of the first three        %2.0f%%   (%2.0f%%)\n", 100.0 * firstIn3 / n, 100.0 * allFirstIn3 / n);
        std::printf("  of the first three, still there      %2.0f%%   (%2.0f%%)\n", 100.0 * three / n / 3, 100.0 * allThree / n / 3);
        for (const auto& [name, a] : again)
            std::printf("  more than usual: %-10s %.2f per player, again more %3.0f%%, %.2f x the usual\n", name.c_str(), double(a.flagged) / n, 100.0 * a.more / a.flagged, a.times / std::max(0.01, a.usual));
    }
}
