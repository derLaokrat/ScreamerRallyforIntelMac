// A league: race after race against the same five, with points for those in front.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "garage.hpp"

namespace rally {

enum class Light { Day, Night, Fog, Count };
/// In the words of the game, for say().
constexpr const char* name_of(Light light) { return light == Light::Night ? "Night" : light == Light::Fog ? "Fog" : "Day"; }

/// The courses come in the order of the menus, one more in each league.
struct LeagueRules {
    int races;
    Level level;
    int bright;                        // so many of the last races can do without night and fog
};
inline constexpr std::array<LeagueRules, 4> kLeagues{{{4, Level::Rookie, 1}, {5, Level::Normal, 1}, {6, Level::Pro, 1}, {7, Level::Pro, 0}}};

class League {
 public:
    static constexpr int kDrivers = 6;
    struct Line {
        int driver, points;            // driver 0 is the player
    };

    League(int number, uint32_t seed) : number_(number), dark_(number), seed_(seed) { draw(); }

    int number() const { return number_; }
    const LeagueRules& rules() const { return kLeagues[size_t(number_)]; }
    /// The next race, counted from 0.
    int race() const { return race_; }
    bool over() const { return race_ >= rules().races; }
    /// Of the next race. A new start does not change it.
    Light light() const { return light_; }
    /// A race is over. Who came first comes first.
    void enter(const std::vector<int>& order);
    /// From the leader to the last one.
    std::vector<Line> table() const;
    static int points(int place);
    bool won() const { return over() && table().front().driver == 0; }

 private:
    void draw();
    int roll();

    int number_, race_ = 0;
    int dark_;                         // races of this league that are still to be driven at night or in fog
    std::array<int, kDrivers> points_{};
    Light light_ = Light::Day;
    uint32_t seed_;
};

}  // namespace rally
