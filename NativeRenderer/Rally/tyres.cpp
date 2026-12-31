// Tyres: they turn speed and engine into movement.
// SPDX-License-Identifier: GPL-3.0-only
#include "car.hpp"

namespace rally {

namespace {

constexpr float kDriveSpeed = 111;          // km/h to units per second
constexpr float kStandstill = 300, kCreeping = 1000;

float worn(float damage) { return std::max(damage - 1, 0.0f); }

/// What rain leaves of the grip. So much it is in Colin McRae Rally 2.0 (the table of its surfaces in OpenCMR2).
constexpr float in_rain(Ground ground) {
    switch (ground) {
        case Ground::Asphalt:
        case Ground::Wood: return 0.77f;
        case Ground::Grass: return 0.78f;
        case Ground::Dirt:
        case Ground::Stone: return 0.82f;
        case Ground::Gravel:
        case Ground::Sand: return 0.90f;
        case Ground::Snow: break;
    }
    return 1;
}

/// How far a wheel's push on the road differs from what it would do rolling freely, and the
/// new place of its corner.
float drive_wheel(Car& car, int corner, float direction, const Step& step) {
    const CarData& data = *car.data;
    Wheel& wheel = car.now.wheel[corner];
    const Real time = step.time, grip = step.grip(wheel.road, data.tyres);
    const float dx = float(std::sin(Real(direction))), dz = float(-std::cos(Real(direction)));

    // The old speed, plus the pull of a slope.
    const Vec3 uphill = unit_length(wheel.normal);
    Vec3 old = car.now.velocity[corner];
    old.x = float(Real(std::abs(dx)) * uphill.x * 0.8 * 9.81 * kMetre * time + old.x);
    old.z = float(Real(std::abs(dz)) * uphill.z * 0.8 * 9.81 * kMetre * time + old.z);

    // Split into rolling and sliding sideways.
    const Real along = Real(old.x) * dx + Real(old.z) * dz;
    const Vec3 roll{float(dx * along), 0, float(dz * along)}, side{old.x - roll.x, 0, old.z - roll.z};
    float rolling = float(length(roll)), wanted = car.gear > 0 ? car.now.drive_speed * kDriveSpeed : rolling;
    if (std::abs(wrap(Real(heading(roll.x, roll.z)) - car.now.heading)) > kQuarterTurn) rolling = -rolling;

    // Sideways: the better the tyre holds, the less of the slide is left.
    const Real foot = car.gear == 0 ? 1 : car.throttle;
    const float shift = float(foot * car.turn_brake * 0.3 - car.straighten);
    const Real hold = (1 - worn(car.damage.wheel[corner]) * Real(0.2)) * data.cornering[corner];
    const float slide = std::max(
        float(1 - (is_front(corner) ? hold + shift : hold - shift) * grip * data.grip * time), 0.0f);

    // Along: the engine pulls the wheel, the wheel pulls the car, up to what the road takes.
    if (rolling < 0) step.smooth.follow(rolling, 0, 10);
    wanted = float((1 - Real(slide)) * rolling + Real(slide) * wanted);
    const Real pull = (1 - Real(car.brake)) * wanted, apart = pull - rolling;
    const double limit = double((1 + Real(car.brake)) * (grip * 1500 * data.grip));
    if (std::abs(apart) <= limit) {
        wanted = float(pull);
        wheel.jolt = 0;
    } else {
        wanted = float(Real(sign(apart)) * float(limit * Real(0.5)) + rolling);
        const Vec3 at = car.now.corner[corner];
        wheel.jolt = float(int(Real(at.x) + at.y) & 15);
    }
    const float gain = float(time * 5 * data.drive[corner] * (car.rpm * Real(0.6) / data.max_rpm + 0.7));
    rolling = gain < 1 ? float((Real(wanted) - rolling) * gain + rolling) : wanted;
    Vec3 push{dx * rolling, 0, dz * rolling};

    // What the slide loses pushes the car forwards.
    const Vec3 left = side * slide;
    const Real force = length(push);
    if (car.gear != 0 && force > 0 && std::abs(wrap(Real(heading(left.x, left.z)) - heading(side.x, side.z))) < 1) {
        const Real lost = length(left - side);
        push = push * (1 + lost * (data.automatic ? Real(0.3) : Real(car.rpm) / data.max_rpm * 0.3 + 0.15) / force);
    }

    // Only wheels on the ground can do all this.
    const Real on = car.now.grounded;
    Vec3 speed = (push + left) * on + old * (1 - on);
    if (car.throttle < 0.1 || car.gear == 0) {
        const Real size = length(speed);
        if (size < kStandstill) speed = {};
        else if (float(size) < kCreeping) speed = speed * (1 - Real(std::min(step.time * 2, 1.0f)));
    }
    car.now.corner[corner] = car.before.corner[corner] + speed * time;
    return float(std::abs(apart));
}

/// Grip of the road for the whole car: springs that suit the road hold better.
float road_grip(const Car& car, const Step& step) {
    Real grip = 0, roughness = 0;
    for (int i : {kFrontRight, kFrontLeft, kRearRight, kRearLeft}) {
        const int road = car.now.wheel[i].road;
        grip += step.grip(road, car.data->tyres);
        roughness += step.course.kind(road).roughness;
    }
    const float all = float(grip * 0.25), misfit = float(roughness * 0.25 - (4 - Real(car.data->suspension)));
    const Real cost = car.computer ? 0.05 : 0.1;
    return float(all + (misfit <= 0 ? misfit * cost : -2 * misfit * cost));
}

}  // namespace

float Step::grip(int road, int tyres) const {
    const RoadKind& kind = course.kind(road);
    return wet > 0 ? kind.grip[tyres] * (1 - wet * (1 - in_rain(kind.ground()))) : kind.grip[tyres];
}

void move_on_tyres(Car& car, const Step& step) {
    const CarData& data = *car.data;
    const float grip = road_grip(car, step);
    car.before = car.now;

    // A car that slides less than its driver steers pulls itself straight.
    const bool with_slide = car.drift * car.steer >= 0 && std::abs(car.drift) >= 0.01;
    const bool hands_still = std::abs(car.steer) <= data.max_steer * Real(0.1);
    car.straighten = 0;
    if ((with_slide || hands_still) && car.now.grounded >= 1) {
        const float ahead = float(std::abs(std::cos(Real(car.drift))) - 0.7f);
        const float pace = std::min(car.now.speed / data.top_speed, 1.0f);
        if (ahead > 0) car.straighten = float(Real(grip) * data.straighten * pace * ahead);
    }

    const float front = car.now.heading + car.steer_now, rear = car.now.heading;
    float slip = drive_wheel(car, kFrontRight, front, step);
    slip += drive_wheel(car, kFrontLeft, front, step);
    slip += drive_wheel(car, kRearRight, rear, step);
    const Real all_slip = Real(slip) + drive_wheel(car, kRearLeft, rear, step);
    car.traction = float(1 - all_slip * 0.25 / (Real(data.top_speed) * kDriveSpeed));

    body_from_corners(car, step);
    corners_from_body(car);
}

}  // namespace rally
