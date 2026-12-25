// Tyres: they turn speed and engine into movement.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "car.hpp"

namespace rally {

namespace {

constexpr double kDriveSpeed = 111;         // km/h to units per second
constexpr double kHillPull = 0.8 * 9.81 * kMetre;
constexpr double kStandstill = 300, kCreeping = 1000;

double worn(double damage) { return std::max(damage - 1, 0.0); }

/// How far a wheel's push on the road differs from what it would do rolling freely, and the
/// new place of its corner.
double drive_wheel(Car& car, int corner, double direction, const Step& step) {
    const CarData& data = *car.data;
    Wheel& wheel = car.now.wheel[corner];
    const double dx = std::sin(direction), dz = -std::cos(direction);
    const double grip = step.course.kind(wheel.road).grip[data.tyres];

    // The old speed, plus the pull of a slope.
    const Vec3 old = car.now.velocity[corner];
    const double steep = length(wheel.normal), pull = steep > 0 ? kHillPull * step.time / steep : 0;
    const float vx = float(old.x + wheel.normal.x * std::abs(dx) * pull);
    const float vz = float(old.z + wheel.normal.z * std::abs(dz) * pull);

    // Split into rolling and sliding sideways.
    const double along = vx * dx + vz * dz;
    const double side_x = vx - along * dx, side_z = vz - along * dz;
    double rolling = std::abs(along);
    if (std::abs(wrap(heading(along * dx, along * dz) - car.now.heading)) > kPi / 2) rolling = -rolling;

    // Sideways: the better the tyre holds, the less of the slide is left.
    const double shift = (car.gear == 0 ? 1.0 : car.throttle) * car.turn_brake * 0.3 - car.straighten;
    const double hold = data.cornering[corner] * (1 - worn(car.damage.wheel[corner]) * 0.2);
    const double slide =
        std::max(1 - (is_front(corner) ? hold + shift : hold - shift) * grip * data.grip * step.time, 0.0);

    // Along: the engine pulls the wheel, the wheel pulls the car, up to what the road takes.
    double wanted = car.gear > 0 ? car.now.drive_speed * kDriveSpeed : std::abs(along);
    float back = float(rolling);
    if (back < 0) step.smooth.follow(back, 0, 10);
    rolling = back;
    wanted = (1 - car.brake) * (wanted * slide + (1 - slide) * rolling);
    const double slip = std::abs(wanted - rolling);
    const double limit = (1 + car.brake) * grip * 1500 * data.grip;
    if (slip <= limit) {
        wheel.jolt = 0;
    } else {
        wanted = sign(wanted - rolling) * limit * 0.5 + rolling;
        const Vec3 at = car.now.corner[corner];
        wheel.jolt = float(int(double(at.x) + at.y) & 15);
    }
    const double gain = (car.rpm * 0.6 / data.max_rpm + 0.7) * step.time * 5 * data.drive[corner];
    rolling = gain < 1 ? rolling + (wanted - rolling) * gain : wanted;
    double drive_x = dx * rolling, drive_z = dz * rolling;

    // What the slide loses pushes the car forwards.
    const double force = std::abs(rolling);
    if (car.gear != 0 && force > 0) {
        const double lost = std::hypot(side_x, side_z) * (1 - slide);
        const double share = data.automatic ? 0.3 : car.rpm / data.max_rpm * 0.3 + 0.15;
        drive_x *= 1 + lost * share / force;
        drive_z *= 1 + lost * share / force;
    }

    // Only wheels on the ground can do all this.
    const double on = car.now.grounded, off = 1 - on;
    Vec3 speed{float((drive_x + side_x * slide) * on + vx * off), float(old.y * off),
               float((drive_z + side_z * slide) * on + vz * off)};
    if (car.throttle < 0.1f || car.gear == 0) {
        const double size = length(speed);
        if (size < kStandstill) speed = {};
        else if (size < kCreeping) speed = speed * float(1 - std::min(step.time * 2, 1.0));
    }
    const Vec3 from = car.before.corner[corner];
    car.now.corner[corner] = {float(from.x + speed.x * step.time), float(from.y + speed.y * step.time),
                              float(from.z + speed.z * step.time)};
    return slip;
}

/// Grip of the road for the whole car: springs that suit the road hold better.
double road_grip(const Car& car, const Step& step) {
    double grip = 0, roughness = 0;
    for (const Wheel& wheel : car.now.wheel) {
        const RoadKind& kind = step.course.kind(wheel.road);
        grip += kind.grip[car.data->tyres] * 0.25;
        roughness += kind.roughness * 0.25;
    }
    const double misfit = roughness - (4 - car.data->suspension);
    const double cost = car.computer ? 0.05 : 0.1;
    return grip + (misfit <= 0 ? misfit * cost : -2 * misfit * cost);
}

}  // namespace

void move_on_tyres(Car& car, const Step& step) {
    const CarData& data = *car.data;
    const double grip = road_grip(car, step);
    car.before = car.now;

    // A car that slides less than its driver steers pulls itself straight.
    const bool with_slide = car.drift * car.steer >= 0 && std::abs(car.drift) >= 0.01f;
    const bool hands_still = std::abs(car.steer) <= data.max_steer * 0.1;
    car.straighten = 0;
    if ((with_slide || hands_still) && car.now.grounded >= 1) {
        const double ahead = std::abs(std::cos(car.drift)) - 0.7;
        if (ahead > 0)
            car.straighten = float(grip * data.straighten * std::min(car.now.speed / data.top_speed, 1.0f) * ahead);
    }

    const double front = car.now.heading + car.steer_now, rear = car.now.heading;
    const double slip = drive_wheel(car, kFrontRight, front, step) + drive_wheel(car, kFrontLeft, front, step) +
                        drive_wheel(car, kRearRight, rear, step) + drive_wheel(car, kRearLeft, rear, step);
    car.traction = float(1 - slip * 0.25 / (data.top_speed * kDriveSpeed));

    body_from_corners(car, step);
    corners_from_body(car);
    if (const auto direction = step.course.direction(car.now.place.x, car.now.place.z))
        car.road_direction = float(*direction);
}

}  // namespace rally
