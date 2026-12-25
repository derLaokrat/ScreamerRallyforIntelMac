// The computer at the wheel, and the way round the course.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "car.hpp"

namespace rally {

int measure_progress(Car& car, const Step& step) {
    const Line& line = step.course.line();
    Progress& p = car.progress;
    int rounds = 0;
    p.line = line.nearest(p.line, car.now.place, rounds);
    const LinePoint on_line = line.at(p.line);
    const double dx = car.now.place.x - on_line.x, dz = car.now.place.z - on_line.z;
    p.aside = std::hypot(dx, dz) * sign(wrap(heading(dx, dz) - car.road_direction));
    p.distance = line.distance(p.line) + line.length() * (p.lap + rounds);
    return rounds;
}

namespace {

struct Spot {
    double x, z;
    friend Spot operator+(Spot a, Spot b) { return {a.x + b.x, a.z + b.z}; }
    friend Spot operator-(Spot a, Spot b) { return {a.x - b.x, a.z - b.z}; }
    friend Spot operator*(Spot a, double k) { return {a.x * k, a.z * k}; }
    double size() const { return std::hypot(x, z); }
    double angle() const { return heading(x, z); }
};

/// Another car in the way, and where on our way it is.
struct Obstacle {
    Car* car = nullptr;
    double at = 2;       // 0 here, 1 at the point we steer for
    double room = 0;     // needed between the two middles
    Spot away{};         // from its middle to our way
};

Obstacle find_obstacle(const Car& car, std::span<Car*> all, Spot from, Spot to) {
    Obstacle found;
    const Spot way = to - from;
    const double size = way.x * way.x + way.z * way.z;
    for (Car* other : all) {
        if (other == &car || other->now.speed >= car.now.speed) continue;
        const Spot there{other->now.place.x, other->now.place.z}, seen = there - from;
        const double at = size == 0 ? 0 : (seen.x * way.x + seen.z * way.z) / size;
        if (at < -0.2 || at > 1 || at >= found.at) continue;
        const Spot away = from + way * at - there;
        const double room = (other->data->width + car.data->width) * 1.2;
        if (away.size() < room) found = {other, at, room, away};
    }
    return found;
}

}  // namespace

void drive_by_computer(Car& car, int number, std::span<Car*> all, const Step& step, double race_clock, bool careful) {
    const CarData& data = *car.data;
    const Motion& now = car.now;
    const Line& line = step.course.line();
    car.behind = car.passing = false;
    if (now.speed < 30 && car.slide_side != 0) {
        car.steer = 0;
        car.throttle = 1;
    }

    // Before the start they play with the throttle.
    double brake = 0;
    if (!step.started) {
        car.throttle = (int((number * 0.4 + 3) * race_clock + number * 0.4) & 3) == 0 ? 1 : 0;
        step.smooth.follow(car.brake, 0, 40);
        return;
    }

    // Look ahead along the line: the faster, the farther.
    double view = race_clock < 6 ? 22100 : std::clamp(now.speed, 10.0f, 130.0f) * 170.0;
    double caution = line.caution(car.progress.line) * 0.01;
    if (careful) view *= 0.95, caution *= 0.7;
    const bool too_fast = now.speed / data.top_speed >= 1 - caution;
    const LinePoint aim = line.ahead(car.progress.line, view);
    const double bend = std::abs(wrap(car.road_direction - aim.angle));

    const double soon = step.time * 1.5 * now.speed * 111;
    const Spot from{now.place.x + std::sin(now.course) * soon, now.place.z - std::cos(now.course) * soon}, to{unit(aim.x), unit(aim.z)};
    const Spot way = to - from;
    const bool front_drive = data.drive[kFrontRight] + data.drive[kFrontLeft] > 1.6;
    const bool rear_drive = data.drive[kRearRight] + data.drive[kRearLeft] > 1.6;
    const double nose = now.heading + car.turn_rate * step.time * (front_drive ? 1 : 2);

    bool lift = false;
    Obstacle other;
    if (bend < 0.9 && race_clock > 6) other = find_obstacle(car, all, from, to);
    if (other.car) {
        // Round the slower car, on the side that costs less.
        if (other.car->computer) other.car->behind = true;
        car.passing = true;
        const double near = 2 * data.length;
        Spot there{other.car->now.place.x, other.car->now.place.z};
        if (other.at < 0 || way.size() * other.at < near) {
            other.at = near / way.size();
            there = from + way * other.at - other.away;
        }
        const double gap = other.away.size();
        const Spot side = gap == 0 ? Spot{0, 0} : other.away * (other.room / gap);
        const double one = (there + side - from).angle(), other_side = (there - side - from).angle();
        const bool take_one = std::abs(wrap(one - way.angle())) <= std::abs(wrap(other_side - way.angle()));
        car.steer = float(wrap((take_one ? one : other_side) - nose));
        if (std::abs(car.steer) > kPi / 4) {
            car.steer = float(wrap(way.angle() - nose));
            lift = other.at > 0.1;
        }
    } else {
        car.steer = float(wrap(way.angle() - nose));
        if (bend >= 0.9 || race_clock <= 6) {
            // In a tight bend nobody drives into the one before him.
            double slippery = 3;
            for (const Wheel& wheel : now.wheel) slippery -= step.course.kind(wheel.road).grip[data.tyres] * 0.25;
            for (const Car* ahead : all) {
                const double gap = ahead->progress.distance - car.progress.distance;
                lift |= ahead != &car && gap > 0 && gap < data.length * slippery &&
                        std::abs(ahead->progress.aside - car.progress.aside) < slippery * 3 * data.width &&
                        now.speed > data.top_speed * 0.4;
            }
        }
        const bool sliding = rear_drive && car.steer * car.drift > 0;
        car.steer *= sliding ? 5 : front_drive && !rear_drive ? 2 : 3;
    }

    double throttle = lift ? 0 : 1 - (std::min(bend, 1.0) + 0.1) * car.handicap * 0.3 * now.speed / data.top_speed;
    if (std::abs(car.steer) > data.max_steer) {
        car.steer = sign(car.steer) * data.max_steer;
        throttle *= 1 - std::min(car.handicap * 1.5 * now.speed / data.top_speed, 1.0);
    }
    if (throttle > 0.7) throttle = 1;
    if (too_fast) throttle = 0;
    car.throttle = float(throttle);
    if (now.grounded == 0) car.turn_brake = 0;
    else if (throttle <= 0.5) brake = 1 - throttle;
    step.smooth.follow(car.brake, brake, 40);
}

}  // namespace rally
