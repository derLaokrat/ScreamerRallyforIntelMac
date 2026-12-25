// Where the car stands, and what happens when it leaves the road.
// SPDX-License-Identifier: GPL-3.0-only
#include "car.hpp"

namespace rally {

namespace {

constexpr int kInside = 2;                      // a car is set back to 5 mm inside the border
constexpr double kEdge = kHalfTurn / 4.0;       // an eighth of a turn away the next side begins

Spot under(Vec3 corner) { return {int(corner.x), int(corner.z)}; }

/// Finds the corners off the road and how far each must move to be on it again.
bool leave_road(Car& car, const Step& step) {
    bool any = false;
    for (int i = 0; i < kCorners; ++i) {
        car.outside[i].out = !step.course.on_road(under(car.now.corner[i]));
        any |= car.outside[i].out;
    }
    if (!any) return false;
    for (int i = 0; i < kCorners; ++i) {
        Outside& o = car.outside[i];
        if (!o.out) {
            o.push_x = o.push_z = o.angle = 0;
            continue;
        }
        const Spot corner = under(car.now.corner[i]);
        const Border* border = step.course.border(corner);
        if (!border) continue;
        // Turned along the border, the corner has to come back to its inner side.
        o.angle = wrap(Real(kHalfTurn) - border->angle);
        const Spot from{corner.x - int(border->x), corner.z - int(border->z)};
        const Spot back = seen_from(-o.angle, {kInside, seen_from(o.angle, from).z});
        o.push_x = float(back.x - from.x);
        o.push_z = float(back.z - from.z);
    }
    return true;
}

/// The direction the nose turns to when it scrapes along a wall. Both ways along the wall are
/// possible: the driver's wish decides, or the course.
float way_along(const Car& car) {
    const float wall = car.wall_angle, road = car.road_direction;
    const auto apart = [](Real a, float b) { return std::abs(wrap(a - b)); };
    if (car.computer && car.now.speed < 30) return apart(wall, road) <= kQuarterTurn ? wall : wrap(Real(wall) - kHalfTurn);
    bool this_way;
    if (car.now.speed >= 20 || std::abs(car.steer) <= car.data->max_steer * Real(0.2)) {
        const bool usual = (kQuarterTurn - Real(apart(car.now.heading, road))) * car.forwards >= 0;
        this_way = usual || apart(road, wall) <= kQuarterTurn;
    } else {
        const float wish = float(sign(car.steer) * Real(kQuarterTurn) + car.now.heading);
        this_way = apart(wish, wall) <= kQuarterTurn;
    }
    return this_way ? wall : wrap(Real(wall) + kHalfTurn);
}

/// Whether the nose points at the wall (more than 0) or away from it. Nothing for a car that is
/// parallel to it.
std::optional<float> towards_wall(const Car& car, const Border& border) {
    const auto sine = [](float angle) { return float(std::sin(Real(angle))); };
    const auto cosine = [](float angle) { return float(-std::cos(Real(angle))); };
    const Real nx = sine(car.now.heading), nz = cosine(car.now.heading), wx = sine(car.wall_angle), wz = cosine(car.wall_angle);
    const float across = float(wz * nx - nz * wx);
    if (across == 0) return std::nullopt;
    const Real dx = Real(border.x) - car.now.place.x, dz = Real(car.now.place.z) - border.z;
    return float((dx * wz + dz * wx) * (1 / Real(across)));
}

/// How hard a corner hits the wall, and which side of the car takes it.
float strike(Car& car, const Step& step, int corner) {
    const Vec3 speed = car.now.velocity[corner];
    const float from = float(Real(heading(car.wall_push_x, car.wall_push_z)) + kHalfTurn);
    const float hit = wrap(Real(from) - car.now.heading), size = std::abs(hit);
    const Real aslant = std::sin(Real(wrap(Real(heading(speed.x, speed.z)) - car.wall_angle)));
    const float force = float(std::abs(aslant) * length(speed));
    // The closer to the edge between two sides, the more the wheel gets of it. A blow from behind
    // broke the wheel on one side at once in the original, because of a wrong sign.
    const auto share = [](Real angle) { return float(angle * (4 / double(kHalfTurn))); };
    if (size < kEdge) hurt(car, step, kSideFront, corner, share(size), force);
    else if (size > 3 * kEdge) hurt(car, step, kSideBack, corner, share(Real(kHalfTurn) - size), force);
    else hurt(car, step, hit >= 0 ? kSideLeft : kSideRight, corner, share(std::abs(Real(size) - kQuarterTurn)), force);
    return force;
}

}  // namespace

/// A corner that hits hard breaks something.
void hurt(Car& car, const Step& step, Side side, int corner, float sideways, float force) {
    if (!step.damages) return;
    Damage& damage = car.damage;
    float& dent = damage.side[side];
    dent = float((1 - Real(sideways)) * force * 5e-5f + dent);
    if (dent >= 1) {
        dent = 1;
        if (force > 2000) damage.torn[side] = true;
    }
    force *= step.damage_factor;
    float &wheel = damage.wheel[corner], &engine = damage.engine;
    wheel = std::min(float(Real(sideways) * force * 2e-5f + wheel), 2.0f);
    damage.spring_calm[corner] = int((1 - Real(wheel)) * 55 + Real(wheel) * 99);
    if (is_front(corner)) engine = float(Real(sideways) * force * 1e-5f + engine);
    if (side == kSideFront) engine = float((1 - Real(sideways)) * force * 1e-5f + engine);
    engine = std::min(engine, 2.0f);
}

void keep_on_road(Car& car, const Step& step, Events& events) {
    Motion& now = car.now;
    car.at_wall = leave_road(car, step);
    if (!car.at_wall) return;

    // The corner that is farthest out decides.
    car.wall_push_x = car.wall_push_z = 0;
    int first = 0;
    const Border* border = nullptr;
    for (int i = 0; i < kCorners; ++i) {
        const Outside& o = car.outside[i];
        if (!o.out) continue;
        if (const Border* nearest = step.course.border(under(now.corner[i]))) border = nearest;
        if (std::abs(o.push_x) + std::abs(o.push_z) < std::abs(car.wall_push_x) + std::abs(car.wall_push_z)) continue;
        car.wall_push_x = o.push_x, car.wall_push_z = o.push_z, car.wall_angle = o.angle;
        first = i;
    }
    if (!border) {
        car.at_wall = false;
        return;
    }

    // A border on the far side of a wheel that still stands on the road is none.
    for (int i = 0; i < kCorners; ++i) {
        if (car.outside[i].out) continue;
        const float to_border = heading(border->x - now.corner[i].x, border->z - now.corner[i].z);
        if (std::abs(wrap(Real(heading(car.wall_push_x, car.wall_push_z)) - to_border)) < kQuarterTurn) {
            car.at_wall = false;
            return;
        }
        break;
    }

    events.hit_place = now.corner[first];
    events.hit_speed = now.velocity[first];
    now.place.x += car.wall_push_x;
    now.place.z += car.wall_push_z;
    if (std::abs(wrap(Real(car.wall_angle) - now.heading)) > kQuarterTurn) car.wall_angle = wrap(Real(car.wall_angle) - kHalfTurn);

    float force = 0;
    if (std::abs(Real(car.drift)) * now.speed / car.data->top_speed < 0.2 * kHalfTurn) {
        const auto turn_to = [&](float angle) { car.slide_side = sign(wrap(Real(angle) - now.heading)); };
        const auto towards = towards_wall(car, *border);
        if (!towards) {
            car.slide_angle = car.wall_angle;
            turn_to(car.wall_angle);
        } else {
            if (*towards > 0) {
                const float along = way_along(car);
                turn_to(along);
                car.slide_angle = float(car.slide_side * Real(kHalfTurn) * 0.06 + along);
            }
            force = strike(car, step, first);
        }
    }

    // A car that is already on its way back does not feel the wall.
    const Real course = now.course;
    if (car.wall_push_x * std::sin(course) - car.wall_push_z * std::cos(course) > 0) {
        car.at_wall = false;
    } else {
        Real fall = 0;
        for (const Wheel& wheel : now.wheel) fall += wheel.fall;
        for (Wheel& wheel : now.wheel) wheel.fall = float(fall * 0.25);
    }
    events.hit = std::max(events.hit, force);
    car.speed_limit = 0.3f;
    car.shaken = 1;
}

void stand_on_ground(Car& car, const Step& step) {
    Motion& now = car.now;
    int found = 0, on[kCorners];
    float height = 0;
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = now.wheel[i];
        const auto footing = step.course.footing(under(now.corner[i]));
        wheel.over_ground = footing.has_value();
        if (!footing) continue;
        wheel.ground = footing->height;
        wheel.normal = footing->normal;
        wheel.road = footing->kind;
        height += footing->height;
        on[found++] = i;
    }
    if (found == 0 || found == kCorners) return;

    // Wheels over nothing stand on the plane of the other three, or on their mean height.
    height /= found;
    Vec3 up, base;
    if (found == 3) {
        const auto standing = [&](int i) { return Vec3{now.corner[i].x, now.wheel[i].ground, now.corner[i].z}; };
        base = standing(on[0]);
        const Vec3 one = standing(on[1]), a = one - base, b = standing(on[2]) - base;
        up = unit_length({float(Real(a.y) * b.z - Real(a.z) * b.y), float(Real(a.z) * b.x - (Real(one.x) - base.x) * b.z),
                          float(Real(a.x) * b.y - Real(a.y) * b.x)});
    }
    for (int i = 0; i < kCorners; ++i) {
        Wheel& wheel = now.wheel[i];
        if (wheel.over_ground) continue;
        Real below = height;
        if (up.y != 0) {
            const Real dx = Real(now.corner[i].x) - base.x, dz = Real(now.corner[i].z) - base.z;
            below = base.y - (dz * up.z + dx * up.x) / up.y;
        }
        wheel.ground = unit(below);
        wheel.over_ground = true;
    }
}

}  // namespace rally
