// Cars that meet: a blow somewhere in a step, and two that stand in one another.
// SPDX-License-Identifier: GPL-3.0-only
#include "contact.hpp"

namespace rally {

namespace {

/// The two corners of each side of a car, see Side.
constexpr int kEnds[kSides][2] = {{kRearRight, kFrontRight}, {kFrontRight, kFrontLeft}, {kFrontLeft, kRearLeft}, {kRearLeft, kRearRight}};
/// The body reaches this much further than the wheels.
constexpr double kReach = 1.4;
constexpr double kNever = 2;

using Outline = std::array<Vec3, kCorners>;

Vec3 middle(const Outline& corner) {
    return (corner[0] + corner[2] + corner[1] + corner[3]) * 0.25;
}

Outline outline(const Motion& motion) {
    const Vec3 centre = middle(motion.corner);
    Outline all;
    for (size_t i = 0; i < kCorners; ++i) all[i] = (motion.corner[i] - centre) * kReach + centre;
    return all;
}

/// When a point on its way from p0 to p1 meets a side on its way from a0-b0 to a1-b1: 0 ... 1, or never.
double crossing(Vec3 p0, Vec3 p1, Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1) {
    const Vec3 a = a1 - a0, b = b1 - b0, both = a + b;
    // The side keeps its mean direction and moves as far as its faster end.
    const double ex = ((double(b0.x) - a0.x) + (double(b1.x) - a1.x)) * 0.5, ez = ((double(b0.z) - a0.z) + (double(b1.z) - a1.z)) * 0.5;
    const double far = std::max(length(a), length(b)), all = length(both);
    const double vx = all == 0 ? 0 : both.x / all * far, vz = all == 0 ? 0 : both.z / all * far;
    const double qx = (double(a0.x) + b0.x + a1.x + b1.x) * 0.25 - (ex + vx) * 0.5;
    const double qz = (double(a0.z) + b0.z + a1.z + b1.z) * 0.25 - (ez + vz) * 0.5;
    const double px = double(p1.x) - p0.x, pz = double(p1.z) - p0.z;
    const double det = (vx - px) * ez + (pz - vz) * ex;
    if (det == 0) return kNever;
    const double when = ((p0.x - qx) * ez + (qz - p0.z) * ex) / det;
    if (when < 0 || when > 1) return kNever;
    if (ex == 0 && ez == 0) return kNever;
    const double where = ex == 0 ? ((pz - vz) * when + p0.z - qz) / ez : ((px - vx) * when + p0.x - qx) / ex;
    return where < 0 || where > 1 ? kNever : when;
}

/// Back to a moment within the step.
void turn_back(Car& car, double share) {
    Motion& now = car.now;
    const Motion& old = car.before;
    const auto between = [&](double a, double b) { return a * share + b * (1 - share); };
    now.place = {unit(between(now.place.x, old.place.x)), unit(between(now.place.y, old.place.y)), unit(between(now.place.z, old.place.z))};
    now.pitch = float(wrap(between(now.pitch, old.pitch)));
    now.heading = float(wrap(between(now.heading, old.heading)));
    now.roll = float(wrap(between(now.roll, old.roll)));
    for (size_t i = 0; i < kCorners; ++i) {
        const Vec3 a = now.corner[i], b = old.corner[i];
        now.corner[i] = {float(between(a.x, b.x)), float(between(a.y, b.y)), float(between(a.z, b.z))};
        now.wheel[i].height = unit(between(now.wheel[i].height, old.wheel[i].height));
        now.wheel[i].spring = float(between(now.wheel[i].spring, old.wheel[i].spring));
    }
}

/// What a blow does to one of the two: it is pushed away, and it turns.
void bounce(Car& car, Vec3 place, Vec3 speed) {
    Motion& now = car.now;
    const Vec3 centre = middle(now.corner), way = place - centre;
    const double far = length(way);
    const Vec3 to = far == 0 ? Vec3{} : way * (1 / far);
    const double direction = heading(to.x, to.z);
    const Vec3 along = to * (double(speed.x) * to.x + double(speed.y) * to.y + double(speed.z) * to.z), across = speed - along;
    for (size_t i = 0; i < kCorners; ++i) {
        const Vec3 arm = now.corner[i] - centre;
        const double turn = heading(arm.x, arm.z) - direction, share = (1 - std::abs(wrap(turn)) / kPi) * 0.3;
        const double c = std::cos(turn), s = std::sin(turn);
        now.velocity[i].x += float(along.x + (across.x * c - across.z * s) * share);
        now.velocity[i].z += float(along.z + (across.x * s + across.z * c) * share);
    }
}

/// How far to push so that no corner of `points` is inside `box` any more, in lengths of (x, z).
double overlap(const Outline& points, const Outline& box, double x, double z) {
    double most = 0;
    for (const Vec3& p : points) {
        bool inside = true;
        double first = 0;
        for (int side = 0; side < kSides; ++side) {
            const Vec3 a = box[size_t(kEnds[side][0])], e = box[size_t(kEnds[side][1])] - a, d = p - a;
            const double beside = double(d.z) * e.x - double(d.x) * e.z + double(d.y) * e.y;
            if (side == 0) first = beside;
            else if (beside * first < 0) inside = false;
        }
        if (!inside) continue;
        for (const auto& ends : kEnds) {
            const Vec3 a = box[size_t(ends[0])], e = box[size_t(ends[1])] - a;
            const double det = e.z * x - z * e.x;
            if (det == 0) continue;
            const double dx = double(a.x) - p.x, dz = double(p.z) - a.z;
            const double push = (dz * e.x + dx * e.z) / det, where = (dz * x + dx * z) / det;
            if (where >= 0 && where <= 1) most = std::max(most, push);
        }
    }
    return most;
}

}  // namespace

std::optional<Blow> collide(std::span<Car* const> cars, const Step& step) {
    double when = kNever;
    int one = 0, other = 0, corner = 0, side = 0;
    std::vector<Outline> now, before;
    for (const Car* car : cars) now.push_back(outline(car->now)), before.push_back(outline(car->before));
    for (size_t i = 0; i < cars.size(); ++i) {
        for (size_t j = 0; j < cars.size(); ++j) {
            const double near = unit((cars[i]->data->length + cars[j]->data->length) * 2);
            if (i == j || length(middle(cars[j]->now.corner) - middle(cars[i]->now.corner)) >= near) continue;
            for (int c = 0; c < kCorners; ++c) {
                for (int s = 0; s < kSides; ++s) {
                    const size_t a = size_t(kEnds[s][0]), b = size_t(kEnds[s][1]), p = size_t(c);
                    const double t = crossing(before[i][p], now[i][p], before[j][a], now[j][a], before[j][b], now[j][b]);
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
    const double to_a = length(y.now.corner[a] - place), to_b = length(y.now.corner[b] - place), where = to_a / (to_a + to_b);
    const Vec3 from_a = y.now.velocity[a] * (1 - where), from_b = y.now.velocity[b] * where, against = speed - from_a - from_b;

    Blow blow;
    blow.when = when, blow.one = one, blow.other = other;
    blow.force = float(length(against));
    blow.place = place;
    blow.speed = sum(speed, from_a, from_b) * 0.5;
    hurt(x, step, is_front(corner) ? kSideFront : kSideBack, corner, 1, blow.force);
    hurt(y, step, Side(side), int(where >= 0.5 ? b : a), std::abs(where - 0.5) * 2, blow.force);
    bounce(x, place, against * -1);
    bounce(y, place, against);
    return blow;
}

void keep_apart(std::span<Car* const> cars) {
    for (size_t i = 0; i < cars.size(); ++i) {
        for (size_t j = i + 1; j < cars.size(); ++j) {
            Car &x = *cars[i], &y = *cars[j];
            const Vec3 way = middle(y.now.corner) - middle(x.now.corner);
            if (std::hypot(way.x, way.y) >= x.data->length + y.data->length) continue;
            const Outline first = outline(x.now), second = outline(y.now);
            const double much = std::max(overlap(first, second, -way.x, -way.z), overlap(second, first, way.x, way.z));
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
                car->slide_angle = float(wrap(car->now.heading - kPi / 5));
                car->slide_side = sign(wrap(car->slide_angle - car->now.heading));
            }
        }
    }
}

}  // namespace rally
