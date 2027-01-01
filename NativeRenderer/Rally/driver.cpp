// The computer at the wheel, and the way round the course.
// SPDX-License-Identifier: GPL-3.0-only
#include "car.hpp"

namespace rally {

int measure_progress(Car& car, const Step& step) {
    const Line& line = step.course.line();
    Progress& p = car.progress;
    const Motion& now = car.now;
    int rounds = 0;
    const float last = float(int((Real(p.line) - p.lap * line.size()) * 2) * 0.5);
    const Real bends = line.nearest(last, now.place, rounds);
    const int bend = int(bends);
    const float share = float(bends) - float(bend);
    p.point = line.at(float(bends));
    const int all = p.lap + rounds;
    p.line = float(Real(bend) + share + line.size() * all);
    p.distance = float(Real(line.distance(bend, share)) + line.length() * all);

    const float dx = now.place.x - unit(p.point.x), dz = now.place.z - unit(p.point.z);
    const Real beside = double(std::sqrt(Real(double(Real(dz) * dz + Real(dx) * dx))));
    p.aside = float(beside * sign(wrap(Real(heading(dx, dz)) - car.road_direction)));
    return rounds;
}

namespace {

/// Another car in the way, and where on our way it is.
struct Obstacle {
    Car* car = nullptr;
    float at = 2;        // 0 here, 1 at the point we steer for
    float room = 0;      // needed between the two middles
    Vec3 away;           // from its middle to our way
};

Vec3 on_map(const Car& car) { return {car.now.place.x, 0, car.now.place.z}; }

Obstacle find_obstacle(const Car& car, std::span<Car*> all, Vec3 from, Vec3 to) {
    Obstacle found;
    for (Car* other : all) {
        if (other == &car || other->now.speed >= car.now.speed) continue;
        const Vec3 there = on_map(*other);
        const float at = along(there, from, to);
        if (at < -0.2 || at > 1 || at >= found.at) continue;
        // The sum for x is not rounded in between, the one for z is: so it was arranged at the time.
        const Vec3 back = from * (1 - Real(at)), forth = to * at;
        const Vec3 away{float(Real(back.x) + forth.x - there.x), 0, back.z + forth.z - there.z};
        const float room = float((other->data->width + car.data->width) * Real(1.2));
        if (length(away) < room) found = {other, at, room, away};
    }
    return found;
}

/// Round a slower car, on the side that costs less. Returns whether to lift the foot.
bool pass(Car& car, Obstacle other, Vec3 from, Vec3 to, float nose) {
    if (other.car->computer) other.car->behind = true;
    car.passing = true;
    const Vec3 way = to - from;
    const float direction = heading(way.x, way.z), near = 2 * car.data->length;
    Vec3 there = on_map(*other.car);
    if (other.at < 0 || length(way) * other.at < near) {
        other.at = float(near / length(way));
        there = from * (1 - Real(other.at)) + to * other.at - other.away;
    }
    const Vec3 beside = unit_length(other.away) * other.room;
    const auto towards = [&](Vec3 place) { return heading((place - from).x, (place - from).z); };
    const float one = towards(there + beside), two = towards(there - beside);
    const bool first = std::abs(wrap(Real(one) - direction)) <= std::abs(wrap(Real(two) - direction));
    car.steer = wrap(Real(first ? one : two) - nose);
    if (std::abs(car.steer) <= kHalfTurn / 4.0) return false;
    car.steer = wrap(Real(direction) - nose);
    return other.at > 0.1;
}

/// What a foot can wish for: 1 is flat out, 0 lets the car roll, -1 brakes as hard as it can.
constexpr float kFlatOut = 1, kBrakes = -1;
/// So much too fast, as a share of the top speed, and a driver brakes hard. So much too slow, and he has his foot down.
constexpr Real kFeeling = 0.04;
/// From one pedal to the other in a quarter of a second.
constexpr float kFoot = 0.25f;
/// What the brake does when he presses it as hard as he can.
constexpr float kPress = 0.4f;

/// In a tight bend nobody drives into the one before him: the nearer, the more he takes the speed of that one.
float keep_behind(const Car& car, std::span<Car*> all, const Step& step) {
    const CarData& data = *car.data;
    float wish = kFlatOut;
    if (car.now.speed <= data.top_speed * Real(0.4)) return wish;
    Real grip = 0;
    for (int i : {kFrontRight, kFrontLeft, kRearRight, kRearLeft}) grip += step.grip(car.now.wheel[i].road, data.tyres);
    const float near = data.length * float(3 - grip * 0.25);
    for (const Car* other : all) {
        const float gap = other->progress.distance - car.progress.distance;
        if (other == &car || gap <= 0 || gap >= 3 * near || std::abs(Real(other->progress.aside) - car.progress.aside) >= data.width * 2) continue;
        const Real closing = Real(gap - near) / (2 * near) * 20;      // km/h, and less than nothing when it is too close
        wish = std::min(wish, float((other->now.speed + closing - car.now.speed) / (kFeeling * data.top_speed)));
    }
    return wish;
}

/// One foot for two pedals. It takes its time from one to the other, so that a car does not nod at every thought of its driver.
void move_foot(Car& car, float wish) {
    car.foot += std::clamp(std::clamp(wish, kBrakes, kFlatOut) - car.foot, -kFoot, kFoot);
    car.throttle = std::max(car.foot, 0.0f);
    car.brake = std::max(-car.foot, 0.0f) * kPress;
}

}  // namespace

void drive_by_computer(Car& car, int number, std::span<Car*> all, const Step& step, float race_clock, bool bold) {
    const CarData& data = *car.data;
    const Motion& now = car.now;
    car.behind = car.passing = false;
    if (now.speed < 30 && car.slide_side != 0) {
        car.steer = 0;
        car.throttle = 1;
    }

    // Before the start they play with the throttle.
    if (!step.started) {
        const Real beat = number * Real(0.4);
        car.throttle = (int(beat + (beat + 3) * race_clock) & 3) == 0 ? 1 : 0;
        step.smooth.follow(car.brake, 0, 40);
        return;
    }

    // Look ahead along the line: the faster, the farther.
    float view = race_clock < 6 ? 22100 : std::clamp(now.speed, 10.0f, 130.0f) * 170;
    if (bold) view = float(view * Real(0.95));
    const Real caution = step.course.line().caution(car.progress.point.bend);
    const float pace = float((100 - caution * (bold ? 0.7 : 1.0)) * 0.01);
    float wish = float((pace - Real(now.speed) / data.top_speed) / kFeeling);
    const OnLine aim = step.course.line().ahead(car.progress.point, view);
    const float bend = std::abs(wrap(Real(car.road_direction) - aim.angle));

    const Real soon = now.speed * (step.time * Real(1.5)) * 111, course = now.course;
    const Vec3 from{float(std::sin(course) * soon + now.place.x), 0, float(now.place.z - soon * std::cos(course))};
    const Vec3 to{unit(aim.x), 0, unit(aim.z)}, way = to - from;
    const bool front_drive = data.drive[kFrontRight] > 0.8, rear_drive = data.drive[kRearRight] > 0.8;
    const float nose = wrap(now.heading + Real(car.turn_rate) * (front_drive ? 1 : 2) * step.time);

    const bool free = bend < 0.9 && race_clock > 6;
    const Obstacle other = free ? find_obstacle(car, all, from, to) : Obstacle{};
    if (other.car) {
        if (pass(car, other, from, to, nose)) wish = kBrakes;
    } else {
        car.steer = wrap(Real(heading(way.x, way.z)) - nose);
        if (!free) wish = std::min(wish, keep_behind(car, all, step));
        const bool sliding = rear_drive && car.steer * car.drift > 0;
        car.steer *= sliding ? 5 : front_drive && !rear_drive ? 2 : 3;
    }

    // Who holds back, and who turns the wheel as far as it goes, lets the car roll. That is no reason to brake.
    const double held = double(Real(now.speed) / data.top_speed * (car.handicap * Real(0.3)));
    float throttle = float(1 - (std::min(bend, 1.0f) + Real(0.1)) * held);
    if (std::abs(car.steer) > data.max_steer) {
        car.steer = float(sign(car.steer)) * data.max_steer;
        const double more = double(car.handicap * Real(1.5) * now.speed * (1 / double(data.top_speed)));
        throttle = float((1 - Real(std::min(more, 1.0))) * throttle);
    }
    wish = std::min(wish, std::max(float((throttle - Real(0.5)) * 5), 0.0f));
    if (now.grounded == 0) car.turn_brake = 0, wish = std::max(wish, 0.0f);
    move_foot(car, wish);
}

}  // namespace rally
