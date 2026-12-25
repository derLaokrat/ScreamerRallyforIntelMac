// The body: four corners make one car, springs carry it, walls and jumps shake it.
// SPDX-License-Identifier: GPL-3.0-only
#include "car.hpp"

namespace rally {

namespace {

constexpr double kFall = 1.5 * 9.81 * kMetre;
constexpr double kSteepest = 0.45 * kHalfTurn, kSteep = 0.3 * kHalfTurn;
constexpr double kGive = 1 / (1.6 - 1);     // a load of 1.6 presses a spring to its end

// MARK: - turning

Vec3 leaned(Vec3 v, float roll) {
    const Real c = std::cos(Real(roll)), s = std::sin(Real(roll));
    return {float(c * v.x - s * v.y), float(s * v.x + c * v.y), v.z};
}

Vec3 tilted(Vec3 v, float pitch) {
    const Real c = std::cos(Real(pitch)), s = std::sin(Real(pitch));
    return {v.x, float(c * v.y + s * v.z), float(c * v.z - s * v.y)};
}

Vec3 turned(Vec3 v, float heading) {
    const Real c = std::cos(Real(heading)), s = std::sin(Real(heading));
    return {float(c * v.x - s * v.z), v.y, float(s * v.x + c * v.z)};
}

/// A car never lies on its roof.
bool hold_upright(float& angle, const Step& step) {
    if (std::abs(angle) > kSteepest) angle = float(Real(sign(angle)) * kHalfTurn * 0.45);
    if (std::abs(angle) <= kSteep) return false;
    step.smooth.follow_angle(angle, float(Real(sign(angle)) * kHalfTurn * 0.3), 5);
    return true;
}

// MARK: - springs

/// Bumps come from the place itself, so every car feels the same road.
int bump_at(Vec3 corner, int roughness) {
    // The dirt of the stadium asks for a sixth number. The original has none and takes the one that follows.
    static constexpr int kMask[] = {0, 15, 31, 63, 127, 3};
    const int spot = int(corner.x) + int(corner.z);
    const int height = spot & kMask[std::clamp(roughness, 0, 5)];
    return (spot & 2) == 0 ? height : -height;
}

void carry(Car& car, const Step& step, Events& events) {
    const CarData& data = *car.data;
    Motion& now = car.now;
    const Real time = step.time;
    int place = 0, springs = 0, below = 0;
    now.grounded = 0;
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = now.wheel[i];
        const float old_height = wheel.height;

        // A rough road lifts the wheel, soft springs hide a part of it.
        int lift = 0, bump = 0;
        if (wheel.over_ground) {
            lift = int(Real(now.speed) / data.top_speed *
                       bump_at(now.corner[i], step.course.kind(wheel.road).roughness));
            bump = int((1 - Real(data.suspension) * 0.1f) * lift);
            lift -= bump;
        }
        const Real ground = Real(wheel.ground) + lift, rest = data.spring_rest[i], range = data.spring_range[i];
        const float reach = float(range * 0.2), hanging = float(range * 0.2 + rest);

        const Real fall = wheel.fall - time * kFall;
        wheel.fall = float(fall);
        wheel.height = unit(time * fall + wheel.height);
        if (wheel.height < ground + rest - range) wheel.height = unit(ground + rest - range);
        wheel.carries = wheel.height < rest + float(ground + reach);
        const float above = float(wheel.height - ground);
        if (!wheel.carries) {
            step.smooth.follow(wheel.spring, hanging, 80);
        } else if (above >= rest) {
            step.smooth.follow(wheel.spring, hanging, 80);
            wheel.spring = std::min(wheel.spring, above);
        } else {
            wheel.spring = above;
            const int calm = car.damage.spring_calm[i] > 0 ? car.damage.spring_calm[i] : data.spring_calm[i];
            step.smooth.follow(wheel.spring, data.spring_rest[i], calm);
            wheel.height = unit(ground + wheel.spring);
        }
        now.grounded += wheel.carries;

        wheel.bump = unit(std::clamp(now.corner[i].y - wheel.height + float(bump / 2), -data.spring_range[i],
                                     data.spring_range[i]));
        now.corner[i].y = wheel.height;
        if (std::abs(car.drift) < 0.01) now.corner[i].y += wheel.jolt;

        place = int(Real(wheel.height) - wheel.spring + place);
        springs = int(Real(springs) + wheel.spring);
        below += int(wheel.ground);

        if (car.thrown || car.at_wall) wheel.fall = std::min(wheel.fall, 0.0f);
        else wheel.fall = step.time > 0 ? (wheel.height - old_height) / step.time : 0;
        if (wheel.over_ground && !car.before.wheel[i].over_ground) wheel.fall = 0;
    }
    now.grounded *= 0.25f;
    now.place.y = unit(place * 0.25);
    now.spring = unit(springs * 0.25);
    now.ground = unit(below * 0.25);
    if (car.before.grounded == 0 && now.grounded > 0) events.landed = 1;
}

// MARK: - speeds

/// Speeds are what the corners really did. After a blow a step must not make the car faster.
void measure(Car& car, const Step& step) {
    Motion& now = car.now;
    const Vec3 way = now.place - car.before.place;
    now.course = way.x == 0 && way.z == 0 ? now.heading : heading(way.x, way.z);
    now.speed = step.time > 0 ? float(length(way) / step.time * 3600 * 2.5e-6f) : 0;
    Vec3 pulled_back;
    for (int i = 0; i < kCorners; ++i) {
        const Vec3 from = car.before.corner[i], to = now.corner[i];
        Vec3& speed = now.velocity[i];
        if (step.time <= 0) {
            speed = {};
            continue;
        }
        const Real rate = 1 / Real(step.time);
        speed = {float((Real(to.x) - from.x) * rate), float((Real(to.y) - from.y) * rate), float((to.z - from.z) * rate)};
        if (car.speed_limit <= 0) continue;
        const Vec3 old = car.before.velocity[i];
        const float fastest = std::max(float(std::sqrt(Real(old.x) * old.x + old.y * old.y + old.z * old.z)), 3330.0f);
        if (length(speed) <= fastest) continue;
        speed = unit_length(speed) * fastest;
        now.corner[i] = from + speed * step.time;
        const Vec3 back = now.corner[i] - to;
        if (float(length(back)) > length(pulled_back)) pulled_back = back;
    }
    car.speed_limit = 0;
    now.place.x = unit(Real(now.place.x) + pulled_back.x);
    now.place.z = unit(Real(now.place.z) + pulled_back.z);
    const float level = float(-length({way.x, 0, way.z}));
    now.slope = level == 0 ? 0 : heading(way.y, level);
    car.turn_rate = step.time > 0 ? wrap(Real(now.heading) - car.before.heading) / step.time : 0;
    car.drift = wrap(Real(now.course) - now.heading);
}

/// Along a wall only the part of the speed that runs along it is left.
void rub_along_wall(Car& car) {
    const float fast = float(Real(car.now.speed) / car.data->top_speed - 0.5);
    if (fast <= 0) return;
    const Real angle = Real(car.wall_angle) + kQuarterTurn + kQuarterTurn, share = fast * Real(0.8) + 0.6;
    const float x = float(std::sin(angle)), z = float(-std::cos(angle));
    for (Vec3& speed : car.now.velocity) {
        const float along = float(Real(speed.x) * x + Real(speed.z) * z);
        speed = {float(Real(x) * along * share), 0, float(share * (along * z))};
    }
}

// MARK: - leaning

/// The body leans out of bends and nods when it brakes. Only for the eye.
void lean(Car& car, const Step& step) {
    if (car.thrown || car.at_wall) {
        car.lean_pitch = car.lean_roll = 0;
        return;
    }
    const CarData& data = *car.data;
    const Real strength = 0.12 / Real(data.spring_range[kFrontRight]);
    const float side = float(std::sin(Real(car.drift)) * -strength * car.now.speed);
    const float nod = float(std::cos(Real(car.drift)) * strength * (Real(car.before.speed) - car.now.speed) / step.time);
    float spring[kCorners];
    for (int i = 0; i < kCorners; ++i) {
        const float ends = is_front(i) ? 1 - nod : 1 + nod;
        const float load = i == kFrontLeft || i == kRearLeft ? ends + side : ends - side;
        const float rest = data.spring_rest[i], range = data.spring_range[i];
        float& lean = car.now.wheel[i].lean;
        const float more = float(std::abs(1 - Real(load)) * kGive * range);
        if (load != 1) lean = load > 1 ? rest + more : rest - more;
        spring[i] = std::abs(Real(lean) - rest) <= range ? lean : lean < rest ? rest - range : rest + range;
    }
    const auto half = [&](int a, int b, int c, int d) {
        return float(((Real(spring[a]) - spring[b]) + (Real(spring[c]) - spring[d])) * 0.5);
    };
    const Real nose = half(kFrontRight, kRearRight, kFrontLeft, kRearLeft);
    const Real tilt = half(kRearLeft, kRearRight, kFrontLeft, kFrontRight);
    const int calm = int(Real(car.shaken) * 68 + 30);
    step.smooth.follow(car.lean_pitch, float(std::atan(nose / data.length) * 2), calm);
    step.smooth.follow(car.lean_roll, float(std::atan(tilt / data.width) * 2), calm);
}

}  // namespace

// MARK: - one car

void body_from_corners(Car& car, const Step& step) {
    Motion& now = car.now;
    const auto& corner = now.corner;
    const Vec3 ahead = between(corner[kRearRight], corner[kFrontRight], corner[kRearLeft], corner[kFrontLeft]);
    const Vec3 right = between(corner[kFrontLeft], corner[kFrontRight], corner[kRearLeft], corner[kRearRight]);

    const float old_roll = now.roll;
    now.heading = heading(ahead.x, ahead.z);
    now.pitch = heading(ahead.y, turned(ahead, -now.heading).z);
    const Vec3 side = tilted(turned(right, -now.heading), -now.pitch);
    now.roll = wrap(-heading(side.y, side.x));
    now.pitch = wrap(now.pitch);
    now.heading = wrap(now.heading);

    hold_upright(now.pitch, step);
    if (hold_upright(now.roll, step)) now.roll = wrap(now.roll);
    const Real tipped = Real(now.roll) - old_roll;
    if (std::abs(tipped) > 0.4) now.roll = float(old_roll + sign(tipped) * Real(0.2));

    const auto mean = [](float a, float b, float c, float d) { return unit(float((Real(a + b + c) + d) * 0.25)); };
    const Vec3 a = corner[kFrontRight], b = corner[kFrontLeft], c = corner[kRearRight], d = corner[kRearLeft];
    now.place.x = mean(a.x, b.x, c.x, d.x);
    now.place.z = mean(a.z, b.z, c.z, d.z);
}

void corners_from_body(Car& car) {
    Motion& now = car.now;
    const auto on_the_road = [&](Vec3 v) { return turned(tilted(leaned(v, -now.roll), now.pitch), now.heading); };
    const Vec3 front = on_the_road({0, 0, -1}) * (Real(car.data->length) * 0.5), back = front * -1;
    const Vec3 right = on_the_road({-1, 0, 0}) * (Real(car.data->width) * 0.5), left = right * -1;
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
        const float left_over = wrap(Real(car.slide_angle) - now.heading);
        if (left_over * car.slide_side < 0 || car.slide_side * car.steer < 0) car.slide_side = 0;
        else step.smooth.follow_angle(now.heading, float(car.slide_side * Real(0.1) + car.slide_angle), 87);
    }
    corners_from_body(car);
    carry(car, step, events);
    measure(car, step);
    if (car.at_wall) rub_along_wall(car);
    if (car.slide_side != 0) {
        const Vec3 mean = (now.velocity[0] + now.velocity[1] + now.velocity[2] + now.velocity[3]) * 0.25;
        now.velocity.fill(mean);
    }
    const bool with_course = std::abs(wrap(Real(now.heading) - car.road_direction)) < kQuarterTurn;
    car.forwards = std::clamp(car.forwards + (with_course ? step.clock : -step.clock), -1.0f, 1.0f);
    lean(car, step);
}

}  // namespace rally
