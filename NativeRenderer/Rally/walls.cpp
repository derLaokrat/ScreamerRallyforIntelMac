// Where the car stands, and what happens when it leaves the road.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "car.hpp"

namespace rally {

namespace {

constexpr double kInside = 2;  // a car is set back to 5 mm inside the border

/// Finds the corners off the road and how far each must move to be on it again.
bool leave_road(Car& car, const Step& step) {
    bool any = false;
    for (int i = 0; i < kCorners; ++i) {
        const Vec3 corner = car.now.corner[i];
        car.outside[i].out = !step.course.on_road(corner.x, corner.z);
        any |= car.outside[i].out;
    }
    if (!any) return false;
    for (int i = 0; i < kCorners; ++i) {
        Outside& o = car.outside[i];
        if (!o.out) {
            o.push_x = o.push_z = o.angle = 0;
            continue;
        }
        const double x = unit(car.now.corner[i].x), z = unit(car.now.corner[i].z);
        const Border* border = step.course.border(x, z);
        if (!border) continue;
        // Turned along the border, the corner has to come back to its inner side.
        o.angle = float(wrap(kPi - border->angle));
        const double c = std::cos(o.angle), s = std::sin(o.angle);
        const double rx = x - border->x, rz = z - border->z;
        const double along = unit(rz * c - rx * s);
        o.push_x = unit(kInside * c - along * s) - float(rx);
        o.push_z = unit(along * c + kInside * s) - float(rz);
    }
    return true;
}

/// A corner that hits hard breaks something.
void hurt(Car& car, const Step& step, Side side, int corner, double sideways, double force) {
    if (!step.damages) return;
    float& dent = car.damage.side[side];
    dent = float(dent + (1 - sideways) * force * 5e-5);
    if (dent >= 1) {
        dent = 1;
        if (force > 2000) car.damage.torn[side] = true;
    }
    force *= step.damage_factor;
    float& wheel = car.damage.wheel[corner];
    wheel = float(std::min(wheel + sideways * force * 2e-5, 2.0));
    double engine = car.damage.engine;
    if (is_front(corner)) engine += sideways * force * 1e-5;
    if (side == kSideFront) engine += (1 - sideways) * force * 1e-5;
    car.damage.engine = float(std::min(engine, 2.0));
}

/// The direction the nose turns to when it scrapes along a wall. Both ways along the wall are
/// possible: the driver's wish decides, or the course.
double way_along(const Car& car, double wall) {
    const double other = wrap(wall - kPi);
    if (car.computer && car.now.speed < 30)
        return std::abs(wrap(wall - car.road_direction)) <= kPi / 2 ? wall : other;
    if (car.now.speed >= 20 || std::abs(car.steer) <= car.data->max_steer * 0.2) {
        const bool usual = (kPi / 2 - std::abs(wrap(car.now.heading - car.road_direction))) * car.forwards >= 0;
        return usual || std::abs(wrap(car.road_direction - wall)) <= kPi / 2 ? wall : other;
    }
    const double wish = car.now.heading + sign(car.steer) * kPi / 2;
    return std::abs(wrap(wish - wall)) > kPi / 2 ? other : wall;
}

}  // namespace

void keep_on_road(Car& car, const Step& step, Events& events) {
    Motion& now = car.now;
    car.at_wall = leave_road(car, step);
    if (!car.at_wall) return;

    // The corner that is farthest out decides.
    car.wall_push_x = car.wall_push_z = 0;
    int first = 0;
    for (int i = 0; i < kCorners; ++i) {
        const Outside& o = car.outside[i];
        if (!o.out || std::abs(o.push_x) + std::abs(o.push_z) < std::abs(car.wall_push_x) + std::abs(car.wall_push_z))
            continue;
        car.wall_push_x = o.push_x, car.wall_push_z = o.push_z, car.wall_angle = o.angle;
        first = i;
    }
    const double push = heading(car.wall_push_x, car.wall_push_z);
    const Vec3 corner = now.corner[first];
    const Border* border = nullptr;
    for (int i = 0; i < kCorners; ++i)
        if (car.outside[i].out)
            if (const Border* b = step.course.border(unit(now.corner[i].x), unit(now.corner[i].z))) border = b;
    if (!border) {
        car.at_wall = false;
        return;
    }

    // A border on the far side of a wheel that still stands on the road is none.
    for (int i = 0; i < kCorners; ++i) {
        if (car.outside[i].out) continue;
        const double to_border = heading(border->x - now.corner[i].x, border->z - now.corner[i].z);
        if (std::abs(wrap(push - to_border)) < kPi / 2) {
            car.at_wall = false;
            return;
        }
        break;
    }

    now.place.x += car.wall_push_x;
    now.place.z += car.wall_push_z;
    if (std::abs(wrap(car.wall_angle - now.heading)) > kPi / 2) car.wall_angle = float(wrap(car.wall_angle - kPi));
    const double wall = car.wall_angle;
    const Vec3 speed = now.velocity[first];
    events.hit_place = corner;
    events.hit_speed = speed;

    double force = 0;
    if (std::abs(car.drift) * now.speed / car.data->top_speed < 0.2 * kPi) {
        const double nx = std::sin(now.heading), nz = -std::cos(now.heading), wx = std::sin(wall), wz = -std::cos(wall);
        const double across = wz * nx - nz * wx;
        double towards = 0;
        if (across != 0)
            towards = ((now.place.z - border->z) * wx + (border->x - now.place.x) * wz) / across;
        if (across == 0) {
            car.slide_angle = car.wall_angle;
            car.slide_side = sign(wrap(wall - now.heading));
        } else {
            if (towards > 0) {
                const double along = way_along(car, wall);
                car.slide_side = sign(wrap(along - now.heading));
                car.slide_angle = float(along + car.slide_side * kPi * 0.06);
            }
            const double hit = wrap(push + kPi - now.heading);
            force = length(speed) * std::abs(std::sin(wrap(heading(speed.x, speed.z) - wall)));
            const double from_side = std::abs(std::abs(hit) - kPi / 2), edge = kPi / 4;
            if (std::abs(hit) < edge) hurt(car, step, kSideFront, first, std::abs(hit) / edge, force);
            else if (std::abs(hit) > 3 * edge) hurt(car, step, kSideBack, first, (kPi - std::abs(hit)) / edge, force);
            else hurt(car, step, hit >= 0 ? kSideLeft : kSideRight, first, from_side / edge, force);
        }
    }

    // A car that is already on its way back does not feel the wall.
    if (car.wall_push_x * std::sin(now.course) - car.wall_push_z * std::cos(now.course) > 0) {
        car.at_wall = false;
    } else {
        double fall = 0;
        for (const Wheel& wheel : now.wheel) fall += wheel.fall * 0.25;
        for (Wheel& wheel : now.wheel) wheel.fall = float(fall);
    }
    events.hit = std::max(events.hit, float(force));
    car.speed_limit = 0.3f;
    car.shaken = 1;
}

void stand_on_ground(Car& car, const Step& step) {
    Motion& now = car.now;
    int found = 0, on[kCorners];
    double sum = 0;
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = now.wheel[i];
        const auto footing = step.course.footing(now.corner[i].x, now.corner[i].z);
        wheel.over_ground = footing.has_value();
        if (!footing) continue;
        wheel.ground = footing->height;
        wheel.normal = footing->normal;
        wheel.road = footing->kind;
        sum += footing->height;
        on[found++] = i;
    }
    if (found == 0 || found == kCorners) return;

    // Wheels over nothing stand on the plane of the other three, or on their mean height.
    double height = sum / found;
    Vec3 up;
    const Vec3 base = now.corner[on[0]];
    const double base_height = now.wheel[on[0]].ground;
    if (found == 3) {
        const auto rel = [&](int i) {
            return Vec3{now.corner[i].x - base.x, float(now.wheel[i].ground - base_height), now.corner[i].z - base.z};
        };
        const Vec3 a = rel(on[1]), b = rel(on[2]);
        const Vec3 n{float(double(a.y) * b.z - double(a.z) * b.y), float(double(a.z) * b.x - double(a.x) * b.z),
                     float(double(a.x) * b.y - double(a.y) * b.x)};
        up = n * float(1 / length(n));
    }
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = now.wheel[i];
        if (wheel.over_ground) continue;
        if (found == 3 && up.y != 0) {
            const Vec3 to = now.corner[i] - base;
            height = base_height - (double(to.x) * up.x + double(to.z) * up.z) / up.y;
        }
        wheel.ground = unit(height);
        wheel.over_ground = true;
    }
}

}  // namespace rally
