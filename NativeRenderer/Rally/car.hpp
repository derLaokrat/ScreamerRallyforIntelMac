// A car: its fixed data, its state, and what one step of time does to it.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "course.hpp"
#include "math.hpp"

namespace rally {

/// The wheels, seen from the driver's seat.
enum Corner { kFrontLeft, kRearLeft, kFrontRight, kRearRight, kCorners };
inline bool is_front(int corner) { return corner == kFrontLeft || corner == kFrontRight; }

/// The sides of the body that take dents.
enum Side { kSideRight, kSideFront, kSideLeft, kSideBack, kSides };

/// What stays the same during a race: the car and how it was set up.
struct CarData {
    float top_speed = 0;       // km/h
    float max_rpm = 0;
    float power = 1;
    float grip = 1;
    float max_steer = 0;       // front wheels, radians
    int gears = 4;
    float gear_ratio[8] = {};  // [0] is neutral
    bool automatic = true;
    int tyres = 0;             // 0 ... 2, see RoadKind::grip
    float suspension = 2;      // 1 hard ... 3 soft
    float cornering[kCorners] = {};  // how well each wheel holds the car sideways
    float drive[kCorners] = {};      // the share of the engine each wheel gets
    float straighten = 0;      // how strongly the car pulls out of a slide by itself
    float front_brake = 0;     // the share of braking that turns the car in
    float width = 0;           // between the wheels
    float length = 0;          // between the axles
    float spring_rest[kCorners] = {30, 30, 30, 30};
    float spring_range[kCorners] = {30, 30, 30, 30};
    int spring_calm[kCorners] = {40, 40, 40, 40};  // how slowly a pressed spring opens, see Smoothing
    float eye_up = 550, eye_back = -10;            // the camera above the bonnet
};

/// The driver's wishes.
struct Controls {
    float steer = 0;           // -1 left ... 1 right
    float throttle = 0;        // 0 ... 1
    float brake = 0;           // 0 ... 1
    int shift = 0;             // -1 down, 1 up; only without automatic gears
};

struct Wheel {
    float height = 0;          // of the hub's lower end
    float fall = 0;            // vertical speed
    float spring = 30;         // length now
    float lean = 30;           // length the leaning body asks for
    float ground = 0;          // height of the road below
    Vec3 normal;               // of the road below
    int road = 0;              // kind of road below
    float jolt = 0;            // shaking of a spinning or locked wheel
    bool over_ground = false;
    bool carries = false;      // touches the ground
};

/// Everything that moves. A step works from the state before it.
struct Motion {
    Vec3 place;                // the middle between the wheels
    float pitch = 0, heading = 0, roll = 0;
    float speed = 0;           // km/h
    float drive_speed = 0;     // what the engine asks of the wheels, km/h
    float course = 0;          // the direction the car really moves in
    float slope = 0;           // up or down of that movement
    float grounded = 0;        // share of the wheels that carry
    float spring = 0;          // mean spring length
    std::array<Vec3, kCorners> corner;
    std::array<Vec3, kCorners> velocity;
    std::array<Wheel, kCorners> wheel;
};

/// A corner that is off the road, and the push that brings it back.
struct Outside {
    bool out = false;
    float push_x = 0, push_z = 0;
    float angle = 0;           // of the border there
};

struct Damage {
    float engine = 0;                 // 0 ... 2
    std::array<float, kCorners> wheel{};  // 0 ... 2
    std::array<float, kSides> side{};     // 0 ... 1
    std::array<bool, kSides> torn{};      // parts that hang loose
    std::array<int, kCorners> spring_calm{};  // of a wheel that was hit; 0 = as it was set up
};

/// Where a car is on its way round the course.
struct Progress {
    int lap = 0;               // rounds since the start line, -1 before it
    int laps = 0;              // the most of them so far
    int sector = 0;            // fifths of a round since the start
    int sectors = 0;           // the most of them so far
    OnLine point;              // of the racing line that is nearest
    float line = 0;            // the same in bends since the start
    float distance = 0;        // all the way from the start
    float aside = 0;           // from the line, to the left
    int place = 1;             // in the race
    bool done = false;         // over the line for the last time
};

/// What a step did that can be heard or seen.
struct Events {
    float landed = 0;          // 1 when the car came down after a jump
    float hit = 0;             // force of a blow against the border
    Vec3 hit_place, hit_speed;
};

struct Car {
    const CarData* data = nullptr;
    bool computer = false;     // driven by the program
    bool parked = false;       // must not move
    bool thrown = false;       // this step was cut short by a collision

    Motion now, before;
    Damage damage;

    // engine
    int gear = 0;
    float rpm = 0;
    float shift_pause = 0;
    float traction = 1;        // 1 = no wheel slips
    float handicap = 0;        // km/h a computer car holds back

    // controls after the driver's feet and hands
    float throttle = 0;
    float brake = 0;           // locks the wheels
    float foot = 0;            // of a computer driver: 1 flat out, 0 lets the car roll, -1 brakes
    float turn_brake = 0;      // turns the car in
    float steer = 0;           // front wheels asked for, radians
    float steer_now = 0;       // what the car makes of it
    float straighten = 0;

    // movement
    float drift = 0;           // between nose and movement
    float turn_rate = 0;
    float road_direction = 0;
    float forwards = 1;        // 1 ... -1: driving with or against the course
    float lean_pitch = 0, lean_roll = 0;   // of the body on its springs

    // walls
    std::array<Outside, kCorners> outside;
    bool at_wall = false;
    float wall_push_x = 0, wall_push_z = 0;
    float wall_angle = 0;
    int slide_side = 0;        // -1, 1 while the nose is turned along a wall
    float slide_angle = 0;
    float shaken = 0;          // seconds of soft springs after a blow
    float speed_limit = 0;     // > 0: this step must not get faster

    Progress progress;
    bool behind = false;       // a computer driver is stuck behind this car
    bool passing = false;      // this one is on its way round another
};

/// The step all cars take together.
struct Step {
    const Course& course;
    float time;                // of the movement
    float clock;               // on the watch
    bool started = false;      // the lights are out
    bool damages = false;
    float damage_factor = 1;
    float wet = 0;             // the road: 0 dry ... 1 after a while of rain
    Smoothing smooth;
    Step(const Course& c, float movement, float watch) : course(c), time(movement), clock(watch), smooth(movement) {}
    /// What a tyre holds sideways on this road, dry or wet, and along the way: pulling and braking.
    float grip(int road, int tyres) const;
    float pull(int road, int tyres) const;
};

// One step, in this order.
void move_on_tyres(Car& car, const Step& step);
void keep_on_road(Car& car, const Step& step, Events& events);
void stand_on_ground(Car& car, const Step& step);
void settle_body(Car& car, const Step& step, Events& events);
void run_engine(Car& car, const Step& step, int shift);
void use_pedals(Car& car, const Controls& controls);
void turn_wheel(Car& car, const Controls& controls);
void steer(Car& car, const Step& step);

/// Follows the car along the line. Returns 1 or -1 when it passed the start, else 0.
int measure_progress(Car& car, const Step& step);
/// The computer at the wheel of one of the cars. `race_clock` counts from the start of the countdown.
void drive_by_computer(Car& car, int number, std::span<Car*> all, const Step& step, float race_clock, bool bold);

// Parts of a step.
/// A corner that hits hard breaks something. `sideways`: 0 the side takes it all ... 1 the corner does.
void hurt(Car& car, const Step& step, Side side, int corner, float sideways, float force);
void corners_from_body(Car& car);
void body_from_corners(Car& car, const Step& step);
void rest_on_springs(Car& car, const Step& step);

}  // namespace rally
