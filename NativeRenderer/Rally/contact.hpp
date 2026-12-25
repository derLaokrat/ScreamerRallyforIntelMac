// Cars that meet: a blow somewhere in a step, and two that stand in one another.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <span>
#include <vector>

#include "car.hpp"

namespace rally {

/// Two cars have hit each other.
struct Blow {
    double when = 0;           // 0 ... 1: the share of the step that was over
    int one = 0, other = 0;    // a corner of the first against a side of the second
    float force = 0;           // how fast they met, in units a second
    Vec3 place, speed;         // for the sparks
};

/// Looks for the first blow of this step. The two cars go back to its moment and get their new
/// speeds; the rest of the step is still to be driven.
std::optional<Blow> collide(std::span<Car* const> cars, const Step& step);

/// Pushes cars apart that stand in one another.
void keep_apart(std::span<Car* const> cars);

}  // namespace rally
