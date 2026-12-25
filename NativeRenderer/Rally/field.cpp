// SPDX-License-Identifier: GPL-3.0-only
#include "field.hpp"

namespace rally {

void take_places(std::span<Car* const> cars) {
    for (Car* car : cars) {
        if (car->progress.done) continue;
        car->progress.place = int(std::count_if(cars.begin(), cars.end(), [&](const Car* other) {
            return other->progress.done || car->progress.distance <= other->progress.distance;
        }));
    }
    // Side by side the first of the grid is behind.
    for (size_t n = 0; n < cars.size(); ++n)
        for (size_t before = 0; before < n; ++before)
            if (cars[n]->progress.place == cars[before]->progress.place) ++cars[n]->progress.place;
}

void hold_back(std::span<Car* const> cars, const Pace& pace, float race_clock) {
    if (int(race_clock) % 8 != 0) return;
    float middle = 0;
    int players = 0;
    for (const Car* car : cars)
        if (!car->computer) middle += car->progress.distance, ++players;
    if (players == 0) {
        for (Car* car : cars) car->handicap = pace.back[3];
        return;
    }
    middle /= float(players);
    const float scale = 1 / (pace.gap * float(1000 * kMetre));
    const auto closeness = [&](float first, float second) {
        const Real way = (Real(first) - second) * scale;
        return way > 0.5 ? std::min(float(way), 2.0f) : 0.5f;
    };
    for (size_t n = 0; n < cars.size(); ++n) {
        Car& car = *cars[n];
        if (!car.computer) continue;
        if (race_clock < 6) {
            car.handicap = 0;
            continue;
        }
        const float way = car.progress.distance;
        const double at = std::clamp(double((Real(way) - middle) * 3 * 5e-6 + 3), 0.01, 5.99);
        const size_t step = size_t(at);
        const float over = float(at) - float(step);
        const float back = std::max(float(Real(pace.back[step]) * (1 - over) + pace.back[step + 1] * over), 0.0f);
        // The next ones of the computer, before and behind.
        const Car *before = nullptr, *behind = nullptr;
        size_t behind_number = 0;
        for (size_t k = 0; k < cars.size(); ++k) {
            const Car& other = *cars[k];
            if (k == n || !other.computer) continue;
            const float there = other.progress.distance;
            if (way <= there) {
                if (!before || there < before->progress.distance) before = &other;
            } else if (!behind || behind->progress.distance < there) {
                behind = &other, behind_number = k;
            }
        }
        // Now and then one of them may close up to the car before it.
        const size_t turn = size_t(Real(race_clock) / pace.turn) % cars.size();
        float much = 1;
        if (behind) much = turn == behind_number ? 1.5f : closeness(way, behind->progress.distance);
        if (before) much = turn == n ? float(much * Real(2.0 / 3)) : much / closeness(before->progress.distance, way);
        car.handicap = std::clamp(float(((Real(much) - 1) * pace.weight + 1) * back), 0.0f, 5.0f);
    }
}

}  // namespace rally
