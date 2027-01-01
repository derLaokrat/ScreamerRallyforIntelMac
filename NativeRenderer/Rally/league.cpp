// SPDX-License-Identifier: GPL-3.0-only
#include "league.hpp"

#include <algorithm>
#include <utility>

namespace rally {

namespace {
constexpr std::array<int, League::kDrivers> kPoints{10, 6, 3, 1, 0, 0};
constexpr int kMostLaps = 10;
}  // namespace

const std::array<LeagueRules, 3>& leagues() {
    // Tarmac and dirt, wide and narrow take turns, and so do our courses and the guests.
    static const std::array<LeagueRules, 3> all{{{"Easy", "Easy championship", Level::Rookie, 4, 0, 1, {2, 3, 4, 6}},
                                                 {"Medium", "Medium championship", Level::Normal, 4, 2, 2, {5, 7, 1, 9, 10, 0, 8, 6}},
                                                 {"Hard", "Hard championship", Level::Pro, 5, 4, 3, {2, 7, 3, 8, 4, 9, 0, 10, 5, 11, 1, 13, 12, 6}}}};
    return all;
}

int League::points(int place) { return place >= 1 && place <= kDrivers ? kPoints[size_t(place - 1)] : 0; }

std::vector<int> League::courses_of(int number, int courses) {
    std::vector<int> known = leagues()[size_t(number)].courses;
    std::erase_if(known, [&](int course) { return course >= courses; });
    return known;
}

League::League(int number, int laps, uint32_t seed, int courses) : number_(number), laps_(laps), courses_(courses_of(number, courses)), seed_(seed) { draw(); }

/// Which races are in the rain, at night or in fog follows from the seed alone. Night and fog take turns.
void League::draw() {
    uint32_t dice = seed_;
    const auto roll = [&](size_t count) {
        dice = dice * 0x41c64e6d + 0x3039;
        return (dice >> 16 & 0x7fff) % count;
    };
    lights_.assign(courses_.size(), Light::Day);
    // One of the races that are still by day, and that could have this light.
    const auto give = [&](Light light) {
        std::vector<size_t> left;
        for (size_t race = 0; race < courses_.size(); ++race)
            if (lights_[race] == Light::Day && has(courses_[race], light)) left.push_back(race);
        if (!left.empty()) lights_[left[roll(left.size())]] = light;
    };
    // It does not rain everywhere, so rain has the first choice.
    for (int n = 0; n < rules().wet; ++n) give(Light::Rain);
    Light next = roll(2) ? Light::Fog : Light::Night;
    for (int n = 0; n < rules().dark; ++n) give(std::exchange(next, next == Light::Fog ? Light::Night : Light::Fog));
}

LeagueNotes League::notes() const {
    LeagueNotes notes{int32_t(races()), int32_t(race_), int32_t(laps_), int32_t(seed_)};
    std::copy(points_.begin(), points_.end(), notes.begin() + 4);
    return notes;
}

std::optional<League> League::from(const LeagueNotes& notes, int number, int courses) {
    const auto [races, race, laps, seed] = std::array{notes[0], notes[1], notes[2], notes[3]};
    League league(number, laps, uint32_t(seed), courses);
    if (races != league.races() || race < 0 || race >= races || laps < 1 || laps > kMostLaps) return std::nullopt;
    league.race_ = race;
    for (size_t driver = 0; driver < size_t(kDrivers); ++driver) league.points_[driver] = std::clamp(int(notes[4 + driver]), 0, kPoints[0] * race);
    return league;
}

void League::enter(const std::vector<int>& order) {
    for (size_t place = 0; place < std::min(order.size(), kPoints.size()); ++place) points_[size_t(order[place])] += kPoints[place];
    ++race_;
}

std::vector<League::Line> League::table() const {
    std::vector<Line> lines;
    for (int n = 0; n < kDrivers; ++n) lines.push_back({n, points_[size_t(n)]});
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.points > b.points; });
    return lines;
}

}  // namespace rally
