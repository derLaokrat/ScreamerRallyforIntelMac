// The field: who is where in a race, and how the computer's cars stay close to the player.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <span>

#include "car.hpp"

namespace rally {

/// How much the cars of the computer hold back, in km/h. The figures come with the game.
struct Pace {
    std::array<float, 7> back{};     // from far behind the players to far in front of them
    float gap = 0.2f;                // kilometers between two of them that are neither far nor close
    float weight = 1;                // of the gaps
    float turn = 20;                 // seconds until another one may close up
};

/// First, second, third ... Whoever has finished keeps the place.
void take_places(std::span<Car* const> cars);

/// Every eight seconds the computer's cars learn anew how fast they may be.
void hold_back(std::span<Car* const> cars, const Pace& pace, double race_clock);

}  // namespace rally
