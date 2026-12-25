// SPDX-License-Identifier: GPL-3.0-or-later
#include "camera.hpp"

namespace rally {

namespace {
constexpr double kEyeHeight = 400;       // of the driver
constexpr double kChaseTilt = -0.274, kBonnetTilt = -0.3;

/// Turns a point of a leaning thing into the world's directions.
Vec3 turned(double up, double back, double pitch, double heading, double roll) {
    const double cp = std::cos(pitch), sp = std::sin(pitch), ch = std::cos(heading), sh = std::sin(heading);
    const double x = -up * std::sin(roll), y = up * std::cos(roll);
    const double z = back * cp + y * sp, height = y * cp - back * sp;
    return {float(x * ch - z * sh), float(height), float(z * ch + x * sh)};
}
}  // namespace

CameraPose mirror_pose(const Car& car) {
    const Motion& m = car.now;
    return {{m.place.x, float(m.place.y + m.spring + kEyeHeight), m.place.z},
            -m.pitch - car.lean_pitch, float(m.heading + kPi), float(-m.roll - car.lean_roll * 0.5)};
}

void Camera::follow(const Car& car, const Step& step) {
    const Motion& m = car.now;
    const bool cut = view_ != shown_;
    if (cut) ++cuts_;
    shown_ = view_;
    switch (view_) {
        case View::Beside: beside(car, step, cut); break;
        case View::Behind: chase(car, step, 1300, 200, cut); break;
        case View::Near: chase(car, step, 1040, 240, cut); break;
        case View::Bonnet: bonnet(car, step, cut); break;
        case View::Mirror: pose_ = mirror_pose(car); break;
        case View::Inside:
            pose_ = {{m.place.x, float(m.place.y + m.spring + kEyeHeight), m.place.z},
                     m.pitch + car.lean_pitch, m.heading, float(m.roll + car.lean_roll * 0.5)};
            break;
    }
}

/// Behind the car, a little towards where it slides. The faster, the closer it keeps up.
void Camera::chase(const Car& car, const Step& step, double distance, double height, bool cut) {
    const Motion& m = car.now;
    const double fast = m.speed / car.data->top_speed;
    const double heading = m.heading - wrap(m.heading - m.course) * 0.3 * fast;
    const int calm = int(95 - fast * 10);
    if (cut) {
        distance_ = float(distance);
        pose_.roll = 0;
        pose_.pitch = float(kChaseTilt);
        pose_.heading = float(wrap(heading));
    } else {
        step.smooth.follow(distance_, distance, 80);
        step.smooth.follow_angle(pose_.roll, 0, calm);
        step.smooth.follow_angle(pose_.pitch, kChaseTilt, calm);
        step.smooth.follow_angle(pose_.heading, heading, calm);
    }
    const double y = m.place.y + height - std::sin(pose_.pitch) * distance_;
    if (!cut) step.smooth.follow(pose_.place.y, unit(y), 60);
    pose_.place.y = unit(cut ? y : pose_.place.y);
    const double level = std::cos(pose_.pitch) * distance_;
    pose_.place.x = unit(m.place.x - level * std::sin(pose_.heading));
    pose_.place.z = unit(m.place.z + level * std::cos(pose_.heading));
}

void Camera::bonnet(const Car& car, const Step& step, bool cut) {
    const Motion& m = car.now;
    const double pitch = wrap(m.pitch + car.lean_pitch) * 0.5 + kBonnetTilt;
    const double roll = wrap(m.roll + car.lean_roll) * 0.5;
    if (cut) {
        pose_.pitch = float(pitch), pose_.roll = float(roll), pose_.heading = m.heading;
    } else {
        step.smooth.follow_angle(pose_.pitch, pitch, 60);
        step.smooth.follow_angle(pose_.roll, roll, 60);
        step.smooth.follow_angle(pose_.heading, m.heading, 80);
    }
    const Vec3 eye = turned(car.data->eye_up, car.data->eye_back, pose_.pitch, pose_.heading, pose_.roll);
    pose_.place = {unit(m.place.x + eye.x), unit(m.place.y + m.spring + eye.y), unit(m.place.z + eye.z)};
}

/// Turns the camera towards something.
void Camera::aim(Vec3 at) {
    const double x = at.x - pose_.place.x, y = at.y - pose_.place.y, z = at.z - pose_.place.z;
    pose_.heading = float(wrap(heading(x, z)));
    pose_.pitch = float(std::atan2(y, std::hypot(x, z)));
}

void Camera::beside(const Car& car, const Step& step, bool cut) {
    const auto& stands = step.course.stands();
    const Vec3 at = car.now.place;
    // Measured in steps of 64 units, as in the original: it decides when the picture changes.
    const auto coarse = [](double v) { return std::floor(v / 64); };
    int nearest = -1, best = 0;
    for (int i = 0; i < int(stands.size()); ++i) {
        const double away = std::hypot(coarse(stands[i].x) - coarse(at.x), coarse(stands[i].z) - coarse(at.z));
        if (away > 0 && (nearest < 0 || away < best)) nearest = i, best = int(away);
    }
    if (nearest < 0) return;
    const bool change = cut || nearest != stand_;
    if (change && !cut) ++cuts_;
    stand_ = nearest;
    const Stand& s = stands[size_t(nearest)];
    const Vec3 there{s.x, s.y, s.z};
    pose_.roll = 0;
    switch (s.kind) {
        case Stand::Fixed:
            pose_ = {there, float(wrap(s.pitch)), float(wrap(s.heading)), float(wrap(s.roll))};
            return;
        case Stand::Riding: {
            // Drives along, the way it looks.
            const double way = s.value * car.now.speed * 111 * step.time;
            const double level = std::cos(pose_.pitch) * way;
            Vec3& place = pose_.place;
            if (change) place = there;
            else if (s.value != 0)
                place = {unit(place.x + std::sin(pose_.heading) * level), unit(place.y + std::sin(pose_.pitch) * way),
                         unit(place.z - std::cos(pose_.heading) * level)};
            pose_.roll = float(wrap(s.roll));
            break;
        }
        case Stand::Reaching:
            // Comes some of the way towards the car.
            pose_.place = at + (there - at) * (0.8 - s.value * 0.75);
            pose_.roll = float(wrap(s.roll));
            break;
        case Stand::Circling: {
            const double turn = circle_ * 2 * kPi, up = 440 + 220 * std::sin(swing_ * 4 * kPi);
            pose_.place = at + Vec3{float(1100 * std::cos(turn)), float(up), float(-1100 * std::sin(turn))};
            const float on = float((s.value * 0.5 + 0.1) * step.time);
            circle_ = std::fmod(circle_ + on, 1.0f);
            swing_ = std::fmod(swing_ + on, 1.0f);
            break;
        }
        case Stand::Ahead: {
            const double far = 1320 + 500 * s.value, turn = s.heading + kPi;
            pose_.place = at + Vec3{float(far * std::cos(turn)), float(550 + 200 * s.value), float(-far * std::sin(turn))};
            break;
        }
    }
    aim(at);
}

}  // namespace rally
