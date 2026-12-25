// From the car as it was built to the car as it starts: setup, tyres, gears.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <vector>

#include "car.hpp"
#include "field.hpp"

namespace rally {

/// A car as it was built. The numbers come from the player's own copy of the game.
struct Model {
    std::string name;
    float top_speed = 0, max_rpm = 0;
    int gears = 4;
    float steer = 1, grip = 1, straighten = 0;
    float cornering[kCorners] = {}, drive[kCorners] = {};
    float spring = 30;
    int calm = 40;
    float eye_back = 0, eye_up = 550;   // where the bonnet camera sits
    // The parts of its picture: the four hubs, and the numbers of what turns or leans.
    Vec3 hub[kCorners];
    int wheel_part[kCorners] = {}, axle_part[kCorners] = {};
    struct Panel {
        int part = 0;
        Vec3 place;
    };
    std::vector<Panel> body;

    bool all_wheels() const { return std::abs(drive[kRearRight] - drive[kFrontRight]) <= 0.4f; }
};

/// What can be changed in the garage. 2 is the maker's choice, 0 ... 4 are possible.
struct Setup {
    int handling = 2, pressure = 2, front_springs = 2, rear_springs = 2, brakes = 2;
    int tyres = -1;   // 0 ... 2, or -1 for those that suit the course
};

/// The computer's choice for its own cars. Only in an arcade race it takes them as they were built.
Setup computers_choice(const Model& model, const Course& course);

/// Who drives what.
struct Driver {
    int model = 0;             // of the garage
    std::string name;
    bool automatic = true;
    Setup setup;
};

/// How hard the game is. The numbers are those of its own lists.
enum class Level { Pro, Normal, Rookie, Count };

/// What all cars have in common.
struct Rules {
    float gear_ratio[5] = {2.5f, 2.5f, 1.6f, 1.2f, 1.0f};
    int slower[3] = {0, 3, 6};   // km/h each kind of tyre costs
    Pace pace[size_t(Level::Count)];                 // of the opponents
    float damage[size_t(Level::Count)] = {5, 2.5f, 1};   // how much a blow breaks
};

struct Garage {
    Rules rules;
    std::vector<Model> models;
    /// Made from the player's own copy of the game. Empty without the file.
    static Garage load(const std::string& path);
};

CarData prepare(const Model& model, const Setup& setup, const Rules& rules, const Course& course, bool computer, bool automatic);

/// Puts a car on its place of the grid: 0 is the first, behind the line. `row` is 0 for all
/// when they start side by side.
void place_on_grid(Car& car, const Step& step, int slot, int row);

}  // namespace rally
