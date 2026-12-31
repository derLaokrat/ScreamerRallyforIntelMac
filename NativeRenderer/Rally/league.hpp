// A championship: race after race against the same five, with points for those in front.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "garage.hpp"
#include "saved.hpp"

namespace rally {

enum class Light { Day, Night, Fog, Count };
/// In the words of the game, for say().
constexpr const char* name_of(Light light) { return light == Light::Night ? "Night" : light == Light::Fog ? "Fog" : "Day"; }

/// There are three. Each one is harder than the one before, and all end in the stadium.
struct LeagueRules {
    const char *name, *title;          // in the words of the game: "Easy", "Easy championship"
    Level level;                       // of the opponents
    int cars;                          // so many of the five models they drive
    int dark;                          // so many races are at night or in fog
    std::vector<int> courses;          // by the numbers of the game. A library may lack some of the guests
};
const std::array<LeagueRules, 3>& leagues();

class League {
 public:
    static constexpr int kDrivers = 6;
    struct Line {
        int driver, points;            // driver 0 is the player
    };

    /// `laps`: of each race. `courses`: so many the library has.
    League(int number, int laps, uint32_t seed, int courses);
    /// The same one on another day. None if the notes belong to another list of courses.
    static std::optional<League> from(const LeagueNotes& notes, int number, int courses);
    LeagueNotes notes() const;

    int number() const { return number_; }
    int laps() const { return laps_; }
    const LeagueRules& rules() const { return leagues()[size_t(number_)]; }
    int races() const { return int(courses_.size()); }
    /// The next race, counted from 0.
    int race() const { return race_; }
    bool over() const { return race_ >= races(); }
    int course(int race) const { return courses_[size_t(race)]; }
    /// Of the next race. A new start does not change it.
    Light light() const { return over() ? Light::Day : lights_[size_t(race_)]; }
    /// A race is over. Who came first comes first.
    void enter(const std::vector<int>& order);
    /// From the leader to the last one.
    std::vector<Line> table() const;
    static int points(int place);
    bool won() const { return over() && table().front().driver == 0; }

    /// The courses of a championship that the library has.
    static std::vector<int> courses_of(int number, int courses);

 private:
    void draw();

    int number_, laps_, race_ = 0;
    std::array<int, kDrivers> points_{};
    std::vector<int> courses_;
    std::vector<Light> lights_;        // of all races
    uint32_t seed_;
};

}  // namespace rally
