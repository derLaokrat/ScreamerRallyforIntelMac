// What there is to see of a race at one moment, for whoever draws it.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "race.hpp"

namespace rally {

/// A rotation from a thing to the world, row by row.
using Turned = std::array<float, 9>;
/// Heading first, then pitch, then roll.
Turned turned(double pitch, double heading, double roll);

struct Part {
    int slot = 0;            // in the model of the car
    Vec3 place;              // from the car
    Turned turn{};
    bool wheel = false;
    float spin = 0;          // of a wheel: how far it has turned since the step before
};

struct Thing {
    std::string id;          // the same as long as it is there
    int car = -1;            // the number of its model, or
    std::string effect;      // the name of one that belongs to the course
    Vec3 place;
    Turned turn{};
    std::vector<Part> parts;
    float scroll_x = 0, scroll_z = 0;   // 0 ... 1: what the paint reflects
    bool in_tunnel = false;
    int animation = -1;      // for a car the bits of State, for dust its age: 0 ... 65535
    bool billboard = false;  // looks at the eye
};

struct Eye {
    Vec3 place;
    Turned turn{};
};

struct Scene {
    std::vector<Thing> things;
    Eye eye;
    std::optional<Eye> mirror;
    bool inside = false;     // the eye is in the car, which cannot be seen from there
};

Thing car_thing(const std::string& id, int number, const Model& model, const Pose& pose);
Thing shadow_thing(const std::string& id, const Pose& pose, Vec3 eye);
Eye eye_of(const CameraPose& camera);
Scene scene_of(const Race& race, bool mirror);

/// The names of the things that belong to the car of the player.
inline constexpr const char* kOwnCar = "car";
inline constexpr const char* kOwnShadow = "shadow";

}  // namespace rally
