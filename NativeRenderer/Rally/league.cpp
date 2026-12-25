// SPDX-License-Identifier: GPL-3.0-only
#include "league.hpp"

#include <algorithm>

namespace rally {

namespace {
constexpr std::array<int, League::kDrivers> kPoints{10, 6, 3, 1, 0, 0};
/// Arizona and the stadium are always bright.
constexpr std::array<bool, 7> kAlwaysBright{false, false, false, true, false, false, true};
}  // namespace

int League::points(int place) { return place >= 1 && place <= kDrivers ? kPoints[size_t(place - 1)] : 0; }

int League::roll() {
    seed_ = seed_ * 0x41c64e6d + 0x3039;
    return int(seed_ >> 16 & 0x7fff);
}

/// Every league has as many races at night or in fog as its number says, spread by chance.
void League::draw() {
    light_ = Light::Day;
    if (over() || dark_ == 0) return;
    const bool wanted = roll() % 2 == 0 || rules().races - race_ - rules().bright <= dark_;
    if (!wanted || kAlwaysBright[size_t(race_)]) return;
    light_ = roll() % 2 == 0 ? Light::Night : Light::Fog;
    --dark_;
}

void League::enter(const std::vector<int>& order) {
    for (size_t place = 0; place < std::min(order.size(), kPoints.size()); ++place) points_[size_t(order[place])] += kPoints[place];
    ++race_;
    draw();
}

std::vector<League::Line> League::table() const {
    std::vector<Line> lines;
    for (int n = 0; n < kDrivers; ++n) lines.push_back({n, points_[size_t(n)]});
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.points > b.points; });
    return lines;
}

}  // namespace rally
