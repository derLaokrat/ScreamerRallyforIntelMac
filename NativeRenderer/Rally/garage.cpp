// SPDX-License-Identifier: GPL-3.0-only
#include "garage.hpp"

#include <cstring>
#include <fstream>

namespace rally {

namespace {
struct Record {
    char name[16];
    float top_speed, max_rpm, steer, grip, straighten, spring, eye_back, eye_up;
    float cornering[4], drive[4], hub[4][3];
    int32_t gears, calm, wheel_part[4], axle_part[4], body_part[6];   // -1: no more
    float body_place[6][3];
};
}  // namespace

Garage Garage::load(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    uint32_t head[2] = {};
    Garage garage;
    file.read(reinterpret_cast<char*>(head), 8);
    if (!file || head[0] != 0x33475352 || head[1] > 16) return {};   // "RSG3"
    for (uint32_t n = 0; n < head[1]; ++n) {
        Record r;
        if (!file.read(reinterpret_cast<char*>(&r), sizeof r)) return {};
        Model m;
        m.name.assign(r.name, strnlen(r.name, sizeof r.name));
        m.top_speed = r.top_speed, m.max_rpm = r.max_rpm, m.gears = r.gears;
        m.steer = r.steer, m.grip = r.grip, m.straighten = r.straighten;
        m.spring = r.spring, m.calm = r.calm;
        m.eye_back = r.eye_back, m.eye_up = r.eye_up;
        for (int i = 0; i < kCorners; ++i) {
            m.cornering[i] = r.cornering[i], m.drive[i] = r.drive[i];
            m.hub[i] = {r.hub[i][0], r.hub[i][1], r.hub[i][2]};
            m.wheel_part[i] = r.wheel_part[i], m.axle_part[i] = r.axle_part[i];
        }
        for (int i = 0; i < 6 && r.body_part[i] >= 0; ++i)
            m.body.push_back({r.body_part[i], {r.body_place[i][0], r.body_place[i][1], r.body_place[i][2]}});
        garage.models.push_back(std::move(m));
    }
    // How hard the game is: seven steps for each level, the space between two opponents, and the damage.
    constexpr size_t kLevels = size_t(Level::Count);
    float steps[kLevels][7], space[3];
    if (!file.read(reinterpret_cast<char*>(steps), sizeof steps) || !file.read(reinterpret_cast<char*>(space), sizeof space) ||
        !file.read(reinterpret_cast<char*>(garage.rules.damage), sizeof garage.rules.damage)) return {};
    for (size_t level = 0; level < kLevels; ++level) {
        Pace& pace = garage.rules.pace[level];
        std::copy_n(steps[level], pace.back.size(), pace.back.begin());
        pace.gap = space[0], pace.weight = space[1], pace.turn = space[2];
    }
    return garage;
}

/// Sweden, China and Arizona want the tyre for soft ground.
static int suitable_tyres(const Course& course) {
    const int track = course.track();
    return track == 1 || track == 2 || track == 5 ? 2 : 1;
}

Setup computers_choice(const Model& model, const Course& course) {
    Setup setup;
    setup.handling = setup.front_springs = 4;
    setup.rear_springs = model.all_wheels() ? 4 : 3;
    setup.pressure = course.best_pressure(suitable_tyres(course));
    return setup;
}

CarData prepare(const Model& m, const Setup& setup, const Rules& rules, const Course& course, bool computer, bool automatic) {
    CarData d;
    d.tyres = setup.tyres >= 0 ? setup.tyres : suitable_tyres(course);
    d.max_rpm = m.max_rpm;
    d.gears = m.gears;
    for (int i = 0; i < 5; ++i) d.gear_ratio[i] = rules.gear_ratio[i];
    d.automatic = automatic;
    d.power = 1;
    d.straighten = m.straighten;
    d.grip = float((1.1 - Real(std::abs(course.best_pressure(d.tyres) - setup.pressure)) * 0.05) * m.grip);
    d.top_speed = float(m.top_speed * Real(1.12)) + float(setup.pressure - 2 - rules.slower[d.tyres]);
    d.max_steer = float((Real(setup.handling - 2) * 0.15 + 0.7) * m.steer);
    // The computer may turn the wheels a little further.
    if (computer) d.max_steer = float(d.max_steer * Real(1.3));
    d.front_brake = setup.brakes * 0.25f;
    d.suspension = (setup.front_springs + setup.rear_springs) * 0.5f;
    const float gain = m.all_wheels() ? 0.01f : 0.005f;
    for (int i = 0; i < kCorners; ++i) {
        const int softer = 2 - (is_front(i) ? setup.front_springs : setup.rear_springs);
        d.cornering[i] = float(softer * Real(gain) + m.cornering[i]);
        d.drive[i] = m.drive[i];
        d.spring_rest[i] = d.spring_range[i] = m.spring + softer * 5;
        d.spring_calm[i] = m.calm + softer * 5;
    }
    d.eye_up = m.eye_up;
    d.eye_back = m.eye_back;
    d.length = std::abs(m.hub[kFrontLeft].z - m.hub[kRearLeft].z);
    d.width = std::abs(m.hub[kFrontLeft].x - m.hub[kFrontRight].x);
    return d;
}

void place_on_grid(Car& car, const Step& step, int slot, int row) {
    const CarData& data = *car.data;
    const Line& line = step.course.line();
    const Vec3 start = line.start();
    const double angle = step.course.direction({int(start.x), int(start.z)}).value_or(0);
    const double side = (slot % 2 * 2 - 1) * 1000.0, back = row * 2000.0;
    const double x = start.x + std::sin(angle + kPi / 2) * side + std::sin(angle + kPi) * back;
    const double z = start.z - std::cos(angle + kPi / 2) * side - std::cos(angle + kPi) * back;

    Motion m;
    m.place = {unit(x), -100000, unit(z)};
    m.heading = m.course = car.road_direction = float(wrap(angle));
    m.grounded = 1;
    for (int i = 0; i < kCorners; ++i) {
        m.wheel[i].over_ground = true;
        m.wheel[i].spring = data.spring_rest[i];
    }
    car.now = car.before = m;
    car.progress = {};
    corners_from_body(car);
    stand_on_ground(car, step);
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = car.now.wheel[i];
        wheel.height = car.now.corner[i].y = unit(wheel.ground + data.spring_rest[i]);
    }
    rest_on_springs(car, step);
    car.before = car.now;
    stand_on_ground(car, step);
    car.progress.lap += measure_progress(car, step);   // -1 for those who wait behind the line
}

}  // namespace rally
