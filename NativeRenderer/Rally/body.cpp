// The body: four corners make one car, springs carry it, walls and jumps shake it.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "car.hpp"

namespace rally {

namespace {

constexpr double kFall = 1.5 * 9.81 * kMetre;
constexpr double kSteepest = 0.45 * kPi, kSteep = 0.3 * kPi;

/// Bumps come from the place itself, so every car feels the same road.
int bump_at(Vec3 corner, int roughness) {
    // The dirt of the stadium asks for a sixth number. The original has none and takes the one that follows.
    static constexpr int kMask[] = {0, 15, 31, 63, 127, 3};
    const int spot = int(corner.x) + int(corner.z);
    const int height = spot & kMask[std::clamp(roughness, 0, 5)];
    return (spot & 2) == 0 ? height : -height;
}

/// A car never lies on its roof.
float upright(double angle, const Step& step) {
    angle = wrap(angle);
    if (std::abs(angle) > kSteepest) angle = sign(angle) * kSteepest;
    float held = float(angle);
    if (std::abs(angle) > kSteep) step.smooth.follow_angle(held, sign(angle) * kSteep, 5);
    return held;
}

void carry(Car& car, const Step& step, Events& events) {
    const CarData& data = *car.data;
    Motion& now = car.now;
    double place = 0, springs = 0, grounded = 0, below = 0;
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = now.wheel[i];
        const float old_height = wheel.height;

        // A rough road lifts the wheel, soft springs hide a part of it.
        double lift = 0;
        double bump = 0;
        if (wheel.over_ground) {
            lift = unit(now.speed / data.top_speed *
                        bump_at({unit(now.corner[i].x), 0, unit(now.corner[i].z)},
                                step.course.kind(wheel.road).roughness));
            bump = unit(lift * (1 - double(data.suspension) * 0.1f));
            lift -= bump;
        }
        const double ground = wheel.ground + lift;

        const double rest = data.spring_rest[i], range = data.spring_range[i];
        const double lowest = rest - range, hanging = rest + range * 0.2;
        wheel.fall = float(wheel.fall - step.time * kFall);
        wheel.height = unit(wheel.height + wheel.fall * step.time);
        if (wheel.height < ground + lowest) wheel.height = unit(ground + lowest);
        wheel.carries = wheel.height < ground + hanging;
        const double above = wheel.height - ground;
        if (!wheel.carries) {
            step.smooth.follow(wheel.spring, hanging, 80);
        } else if (above >= rest) {
            step.smooth.follow(wheel.spring, hanging, 80);
            wheel.spring = std::min(wheel.spring, float(above));
        } else {
            wheel.spring = float(above);
            const double broken = car.damage.wheel[i];
            const int calm = broken > 0 ? int(55 + 44 * broken) : data.spring_calm[i];
            step.smooth.follow(wheel.spring, rest, calm);
            wheel.height = unit(ground + wheel.spring);
        }
        grounded += wheel.carries ? 0.25 : 0;

        wheel.bump = unit(std::clamp(now.corner[i].y - wheel.height + double(unit(bump / 2)), -range, range));
        now.corner[i].y = wheel.height;
        if (std::abs(car.drift) < 0.01f) now.corner[i].y += wheel.jolt;

        place = unit(place + wheel.height - wheel.spring);
        springs = unit(springs + wheel.spring);
        below += wheel.ground * 0.25;

        if (car.thrown || car.at_wall) wheel.fall = std::min(wheel.fall, 0.0f);
        else wheel.fall = step.time > 0 ? float((wheel.height - old_height) / step.time) : 0;
        if (wheel.over_ground && !car.before.wheel[i].over_ground) wheel.fall = 0;
    }
    now.grounded = float(grounded);
    now.place.y = unit(place * 0.25);
    now.spring = unit(springs * 0.25);
    now.ground = unit(below);
    if (car.before.grounded == 0 && now.grounded > 0) events.landed = 1;
}

/// Speeds are what the corners really did. After a blow a step must not make the car faster.
void measure(Car& car, const Step& step) {
    Motion& now = car.now;
    const Vec3 way = now.place - car.before.place;
    const double level = std::hypot(way.x, way.z);
    now.course = float(level == 0 ? now.heading : heading(way.x, way.z));
    now.speed = step.time > 0 ? float(length(way) / step.time * kUnitsPerSecondToKmh) : 0;
    Vec3 pulled_back;
    for (int i = 0; i < kCorners; ++i) {
        const Vec3 from = car.before.corner[i];
        Vec3& speed = now.velocity[i];
        if (step.time <= 0) {
            speed = {};
            continue;
        }
        speed = (now.corner[i] - from) * (1 / step.time);
        if (car.speed_limit <= 0) continue;
        const double fastest = std::max(length(car.before.velocity[i]), 3330.0), fast = length(speed);
        if (fast <= fastest) continue;
        speed = speed * (fastest / fast);
        const Vec3 corner = from + speed * step.time, back = corner - now.corner[i];
        now.corner[i] = corner;
        if (length(back) > length(pulled_back)) pulled_back = back;
    }
    car.speed_limit = 0;
    now.place.x = unit(now.place.x + pulled_back.x);
    now.place.z = unit(now.place.z + pulled_back.z);
    now.slope = float(level == 0 ? 0 : heading(way.y, -level));
    car.turn_rate = step.time > 0 ? float(wrap(now.heading - car.before.heading) / step.time) : 0;
    car.drift = float(wrap(now.course - now.heading));
}

/// Along a wall only the part of the speed that runs along it is left.
void rub_along_wall(Car& car) {
    const double fast = car.now.speed / car.data->top_speed - 0.5;
    if (fast <= 0) return;
    const double x = std::sin(car.wall_angle + kPi), z = -std::cos(car.wall_angle + kPi);
    for (Vec3& speed : car.now.velocity) {
        const double along = (speed.x * x + speed.z * z) * (fast * 0.8 + 0.6);
        speed = {float(x * along), 0, float(z * along)};
    }
}

/// The body leans out of bends and nods when it brakes. Only for the eye.
void lean(Car& car, const Step& step) {
    if (car.thrown || car.at_wall) {
        car.lean_pitch = car.lean_roll = 0;
        return;
    }
    const CarData& data = *car.data;
    const double strength = 0.12 / data.spring_range[kFrontRight];
    const double side = -strength * std::sin(car.drift) * car.now.speed;
    const double nod = (car.before.speed - car.now.speed) * std::cos(car.drift) * strength / step.time;
    double spring[kCorners];
    for (int i = 0; i < kCorners; ++i) {
        const double load = 1 + (is_front(i) ? -nod : nod) + (i == kFrontLeft || i == kRearLeft ? side : -side);
        const double rest = data.spring_rest[i], range = data.spring_range[i];
        car.now.wheel[i].lean = float(rest + (load - 1) / 0.6 * range);
        spring[i] = std::clamp(double(car.now.wheel[i].lean), rest - range, rest + range);
    }
    const double nose = (spring[kFrontLeft] - spring[kRearLeft] + spring[kFrontRight] - spring[kRearRight]) / 2;
    const double tilt = (spring[kFrontLeft] - spring[kFrontRight] + spring[kRearLeft] - spring[kRearRight]) / 2;
    const int calm = int(car.shaken * 68 + 30);
    step.smooth.follow(car.lean_pitch, 2 * std::atan(nose / data.length), calm);
    step.smooth.follow(car.lean_roll, 2 * std::atan(tilt / data.width), calm);
}

}  // namespace

void body_from_corners(Car& car, const Step& step) {
    Motion& now = car.now;
    const auto& corner = now.corner;
    const Vec3 ahead = ((corner[kFrontLeft] - corner[kRearLeft]) + (corner[kFrontRight] - corner[kRearRight])) * 0.5;
    const Vec3 right = ((corner[kFrontRight] - corner[kFrontLeft]) + (corner[kRearRight] - corner[kRearLeft])) * 0.5;

    const double old_roll = now.roll;
    now.heading = float(wrap(heading(ahead.x, ahead.z)));
    now.pitch = float(wrap(heading(ahead.y, -std::hypot(ahead.x, ahead.z))));

    // The right side, turned into the car's own directions.
    const double ch = std::cos(now.heading), sh = std::sin(now.heading), cp = std::cos(now.pitch),
                 sp = std::sin(now.pitch);
    const double across = right.x * ch + right.z * sh, back = right.z * ch - right.x * sh;
    const double up = right.y * cp - back * sp;
    now.roll = float(-heading(up, across));

    now.pitch = upright(now.pitch, step);
    now.roll = upright(now.roll, step);
    const double tipped = now.roll - old_roll;
    if (std::abs(tipped) > 0.4) now.roll = float(old_roll + sign(tipped) * 0.2);

    double x = 0, z = 0;
    for (const Vec3& c : corner) x += c.x, z += c.z;
    now.place.x = unit(x * 0.25);
    now.place.z = unit(z * 0.25);
}

void corners_from_body(Car& car) {
    Motion& now = car.now;
    const double ch = std::cos(now.heading), sh = std::sin(now.heading), cp = std::cos(now.pitch),
                 sp = std::sin(now.pitch), cr = std::cos(now.roll), sr = std::sin(now.roll);
    const double half_length = car.data->length * 0.5, half_width = car.data->width * 0.5;
    const Vec3 front{float(cp * sh * half_length), float(-sp * half_length), float(-cp * ch * half_length)};
    const Vec3 right{float((-cr * ch + sr * sp * sh) * half_width), float(sr * cp * half_width),
                    float((-sr * sp * ch - cr * sh) * half_width)};
    const Vec3 back = front * -1, left = right * -1;
    now.corner[kFrontRight] = sum(now.place, front, right);
    now.corner[kFrontLeft] = sum(now.place, front, left);
    now.corner[kRearRight] = sum(now.place, back, right);
    now.corner[kRearLeft] = sum(now.place, back, left);
}

void rest_on_springs(Car& car, const Step& step) {
    Events nobody_hears;
    carry(car, step, nobody_hears);
    for (Wheel& wheel : car.now.wheel) wheel.fall = 0;
}

void settle_body(Car& car, const Step& step, Events& events) {
    Motion& now = car.now;
    if (car.slide_side != 0) {
        const double left_over = wrap(car.slide_angle - now.heading);
        if (left_over * car.slide_side < 0 || car.slide_side * car.steer < 0) car.slide_side = 0;
        else step.smooth.follow_angle(now.heading, car.slide_angle + car.slide_side * 0.1, 87);
    }
    corners_from_body(car);
    carry(car, step, events);
    measure(car, step);
    if (car.at_wall) rub_along_wall(car);
    if (car.slide_side != 0) {
        const Vec3 mean = (now.velocity[0] + now.velocity[1] + now.velocity[2] + now.velocity[3]) * 0.25;
        now.velocity.fill(mean);
    }
    const bool with_course = std::abs(wrap(now.heading - car.road_direction)) < kPi / 2;
    car.forwards = float(std::clamp(car.forwards + (with_course ? step.clock : -step.clock), -1.0, 1.0));
    lean(car, step);
}

}  // namespace rally
