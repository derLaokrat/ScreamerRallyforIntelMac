// Cars that meet: a blow somewhere in a step, and two that stand in one another.
// SPDX-License-Identifier: GPL-3.0-only
#include "contact.hpp"

namespace rally {

namespace {

/// The two corners of each side of a car, see Side.
constexpr int kEnds[kSides][2] = {{kRearRight, kFrontRight}, {kFrontRight, kFrontLeft}, {kFrontLeft, kRearLeft}, {kRearLeft, kRearRight}};
/// The body reaches this much further than the wheels.
constexpr float kReach = 1.4f;
constexpr float kNever = 2;

using Outline = std::array<Vec3, kCorners>;

/// The last bit depends on which corner is added last.
Vec3 middle(const Outline& corner, size_t last = kRearRight) {
    return (corner[kFrontLeft] + corner[kFrontRight] + corner[kRearLeft + kRearRight - last] + corner[last]) * 0.25;
}

/// The corners of the body. `cut`: rounded once more on the way, as the original does it for the
/// car whose corners it moves.
Outline outline(const Motion& motion, Vec3 centre, bool cut = false) {
    Outline all;
    for (size_t i = 0; i < kCorners; ++i) {
        const Vec3 at = motion.corner[i];
        const auto out = [](float corner, float from) { return (Real(corner) - from) * kReach; };
        const Real x = out(at.x, centre.x), y = out(at.y, centre.y);
        all[i] = {float((cut ? float(x) : x) + centre.x), float((cut ? float(y) : y) + centre.y),
                  float(out(at.z, centre.z)) + centre.z};
    }
    return all;
}

/// When a point on its way from p0 to p1 meets a side on its way from a0-b0 to a1-b1: 0 ... 1, or never.
float crossing(Vec3 p0, Vec3 p1, Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1) {
    const Vec3 way = p1 - p0, a = a1 - a0, b = b1 - b0;
    // The side keeps its mean direction and moves as far as its faster end.
    const Vec3 side = between(a0, b0, a1, b1);
    const float far = std::max(float(std::sqrt(Real(a.x * a.x + a.y * a.y + a.z * a.z))),
                               float(std::sqrt(Real(b.x) * b.x + b.y * b.y + b.z * b.z)));
    const Vec3 move = unit_length(a + b) * far;
    const auto half = [](float one, float other) { return float((Real(one) + other) * 0.5); };
    const Vec3 three = a0 + b0 + a1;
    const float qx = float((Real(three.x) + b1.x) * 0.25 - half(side.x, move.x));
    const float qz = float((Real(three.z) + b1.z) * 0.25) - half(side.z, move.z);
    const float det = float((Real(way.z) - move.z) * side.x + (Real(move.x) - way.x) * side.z);
    if (det == 0) return kNever;
    const float when = float(((Real(p0.x) - qx) * side.z + (Real(qz) - p0.z) * side.x) / det);
    if (when < 0 || when > 1 || (side.x == 0 && side.z == 0)) return kNever;
    const float where = side.x == 0 ? float(((Real(way.z) - move.z) * when + p0.z - qz) / side.z)
                                    : float(((Real(way.x) - move.x) * when + p0.x - qx) / side.x);
    return where < 0 || where > 1 ? kNever : when;
}

/// Back to a moment within the step.
void turn_back(Car& car, float share) {
    Motion& now = car.now;
    const Motion& old = car.before;
    const float rest = 1 - share;
    const auto mixed = [&](float a, float b) { return Real(b) * rest + Real(a) * share; };
    const auto angle = [&](float a, float b) { return wrap(Real(a * share) + b * rest); };
    now.place = {unit(mixed(now.place.x, old.place.x)), unit(mixed(now.place.y, old.place.y)), unit(mixed(now.place.z, old.place.z))};
    now.pitch = angle(now.pitch, old.pitch);
    now.heading = angle(now.heading, old.heading);
    now.roll = angle(now.roll, old.roll);
    for (size_t i = 0; i < kCorners; ++i) {
        now.corner[i] = now.corner[i] * share + old.corner[i] * rest;
        now.wheel[i].height = unit(mixed(now.wheel[i].height, old.wheel[i].height));
        now.wheel[i].spring = float(mixed(now.wheel[i].spring, old.wheel[i].spring));
    }
}

/// What a blow does to one of the two: it is pushed away, and it turns.
void bounce(Car& car, Vec3 place, Vec3 speed) {
    Motion& now = car.now;
    const Vec3 centre = middle(now.corner), to = unit_length(place - centre);
    const float direction = heading(to.x, to.z);
    const Vec3 along = to * (Real(speed.y) * to.y + Real(speed.x) * to.x + Real(speed.z) * to.z), across = speed - along;
    for (size_t i = 0; i < kCorners; ++i) {
        const Vec3 arm = now.corner[i] - centre;
        const float there = heading(arm.x, arm.z);
        const float share = float((1 - std::abs(wrap(Real(there) - direction) * Real(float(1 / kPi)))) * 0.3);
        const Real c = std::cos(Real(there) - direction), s = std::sin(Real(there) - direction);
        now.velocity[i].x += along.x + float(c * across.x - s * across.z) * share;
        now.velocity[i].z += along.z + float((c * across.z + s * across.x) * share);
    }
}

/// How far to push so that no corner of `points` is inside `box` any more, in lengths of (x, z).
float overlap(const Outline& points, const Outline& box, float x, float z) {
    float most = 0;
    for (const Vec3& p : points) {
        bool inside = true;
        Real first = 0;
        for (int side = 0; side < kSides; ++side) {
            const Vec3 a = box[size_t(kEnds[side][0])], e = box[size_t(kEnds[side][1])] - a, d = p - a;
            const Real beside = Real(d.z) * e.x - Real(d.x) * e.z + Real(d.y) * e.y;
            if (side == 0) first = beside;
            else if (beside * first < 0) inside = false;
        }
        if (!inside) continue;
        for (const auto& ends : kEnds) {
            const Vec3 a = box[size_t(ends[0])], b = box[size_t(ends[1])], e = b - a;
            const float det = float((Real(b.z) - a.z) * x - Real(z) * e.x);
            if (det == 0) continue;
            const Real dx = Real(a.x) - p.x, dz = Real(p.z) - a.z, share = 1 / Real(det);
            const float push = float((dx * e.z + dz * e.x) * share), where = float((dx * z + dz * x) * share);
            if (where >= 0 && where <= 1) most = std::max(most, push);
        }
    }
    return most;
}

}  // namespace

std::optional<Blow> collide(std::span<Car* const> cars, const Step& step) {
    float when = kNever;
    int one = 0, other = 0, corner = 0, side = 0;
    std::vector<Outline> before, now, points;
    for (const Car* car : cars) {
        const Vec3 centre = middle(car->now.corner);
        before.push_back(outline(car->before, middle(car->before.corner)));
        now.push_back(outline(car->now, centre));
        points.push_back(outline(car->now, centre, true));
    }
    for (size_t i = 0; i < cars.size(); ++i) {
        for (size_t j = 0; j < cars.size(); ++j) {
            const float near = (cars[i]->data->length + cars[j]->data->length) * 2;
            if (i == j || length(middle(cars[j]->now.corner) - middle(cars[i]->now.corner)) >= near) continue;
            for (int c = 0; c < kCorners; ++c) {
                for (int s = 0; s < kSides; ++s) {
                    const size_t a = size_t(kEnds[s][0]), b = size_t(kEnds[s][1]), p = size_t(c);
                    const float t = crossing(before[i][p], points[i][p], before[j][a], now[j][a], before[j][b], now[j][b]);
                    if (t < when) when = t, one = int(i), other = int(j), corner = c, side = s;
                }
            }
        }
    }
    if (when >= kNever) return std::nullopt;

    Car &x = *cars[size_t(one)], &y = *cars[size_t(other)];
    for (Car* car : {&x, &y}) {
        car->thrown = true;
        car->shaken = 1;
        turn_back(*car, when);
    }
    // The corner of one meets the side of the other between its two ends.
    const size_t a = size_t(kEnds[side][0]), b = size_t(kEnds[side][1]);
    const Vec3 place = x.now.corner[size_t(corner)], speed = x.now.velocity[size_t(corner)];
    const float to_a = float(length(y.now.corner[a] - place)), to_b = float(length(y.now.corner[b] - place));
    const float where = to_a * float(1 / (Real(to_a) + to_b));
    const Vec3 from_a = y.now.velocity[a] * (1 - Real(where)), from_b = y.now.velocity[b] * where;
    const Vec3 against{float(Real(speed.x) - from_a.x - from_b.x), float(Real(speed.y) - from_a.y - from_b.y),
                       speed.z - from_a.z - from_b.z};

    Blow blow;
    blow.when = when, blow.one = one, blow.other = other;
    blow.force = float(length(against));
    blow.place = place;
    blow.speed = sum(speed, from_a, from_b) * 0.5;
    hurt(x, step, is_front(corner) ? kSideFront : kSideBack, corner, 1, blow.force);
    hurt(y, step, Side(side), int(where >= 0.5f ? b : a), float(std::abs(Real(where) - 0.5) * 2), blow.force);
    bounce(x, place, against * -1);
    bounce(y, place, against);
    return blow;
}

void keep_apart(std::span<Car* const> cars) {
    for (size_t i = 0; i < cars.size(); ++i) {
        for (size_t j = i + 1; j < cars.size(); ++j) {
            Car &x = *cars[i], &y = *cars[j];
            const Vec3 here = middle(x.now.corner, kRearLeft), there = middle(y.now.corner, kRearLeft), way = there - here;
            if (std::hypot(way.x, way.y) >= x.data->length + y.data->length) continue;
            const Outline first = outline(x.now, here), second = outline(y.now, there);
            const float much = std::max(overlap(first, second, -way.x, -way.z), overlap(second, first, way.x, way.z));
            if (much <= 0) continue;
            const Vec3 push = Vec3{way.x, 0, way.z} * much;
            for (size_t c = 0; c < kCorners; ++c) {
                x.now.corner[c] = x.now.corner[c] - push, x.before.corner[c] = x.before.corner[c] - push;
                y.now.corner[c] = y.now.corner[c] + push, y.before.corner[c] = y.before.corner[c] + push;
            }
            // Two that stand nose to nose both turn away to the same side, past each other.
            if (x.now.speed >= 5 || y.now.speed >= 5 || x.slide_side || y.slide_side) continue;
            const auto gap = [](Vec3 a, Vec3 b) { return std::hypot(double(a.x) - b.x, double(a.z) - b.z); };
            if (gap(x.now.corner[kFrontRight], y.now.corner[kFrontLeft]) + gap(x.now.corner[kFrontLeft], y.now.corner[kFrontRight]) >= x.data->width * 3) continue;
            for (Car* car : {&x, &y}) {
                car->slide_angle = wrap(Real(car->now.heading) - kHalfTurn / 5);
                car->slide_side = sign(wrap(Real(car->slide_angle) - car->now.heading));
            }
        }
    }
}

}  // namespace rally
