// Small helpers of the driving model.
// SPDX-License-Identifier: GPL-3.0-only
//
// Lengths are counted in steps of 2.5 mm, 400 to the metre. Seen along -z, x points to the
// left and y up. Angles are radians: 0 looks along -z, and they grow to the left. Speeds are
// km/h, times are seconds.
#pragma once

#include <algorithm>
#include <cmath>

namespace rally {

/// The maths processor of 1997 calculated with 80 bits and cut a number to 32 bits whenever it
/// was put away. Intel Macs still have it. The driving model calculates in the same way and puts
/// the same numbers away, so with the same keys a car takes the same way as in the original, to
/// the last bit.
using Real = long double;

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr float kHalfTurn = float(kPi), kFullTurn = float(2 * kPi), kQuarterTurn = float(kPi / 2);
inline constexpr double kMetre = 400;

/// Places are whole numbers of units, cut off and not rounded, as in the original.
inline float unit(Real v) { return float(std::trunc(v)); }

struct Vec3 {
    float x = 0, y = 0, z = 0;
    friend Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend Vec3 operator*(Vec3 a, Real k) { return {float(a.x * k), float(a.y * k), float(a.z * k)}; }
};

/// Adds without rounding in between.
template <class... More>
Vec3 sum(Vec3 first, More... more) {
    return {float((Real(first.x) + ... + Real(more.x))), float((Real(first.y) + ... + Real(more.y))),
            float((Real(first.z) + ... + Real(more.z)))};
}

inline Real length(Vec3 v) { return std::sqrt(Real(v.y) * v.y + Real(v.x) * v.x + Real(v.z) * v.z); }

/// The same direction with the length 1.
inline Vec3 unit_length(Vec3 v) {
    const float size = float(length(v));
    return size == 0 ? Vec3{} : v * (1 / size);
}

/// The mean of two ways, from a to b and from c to d.
inline Vec3 between(Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
    const Vec3 second = d - c;
    const auto half = [](float from, float to, float more) { return float((Real(to) - from + more) * 0.5); };
    return {half(a.x, b.x, second.x), half(a.y, b.y, second.y), half(a.z, b.z, second.z)};
}

/// Folds an angle into -pi ... pi.
inline float wrap(Real a) {
    float folded = float(a);
    if (a > kHalfTurn) do folded -= kFullTurn; while (folded > kHalfTurn);
    while (folded < -kHalfTurn) folded += kFullTurn;
    return folded;
}

/// The direction of a step (x, z), 0 ... 2 pi.
inline float heading(Real x, Real z) {
    float a = z == 0 ? kQuarterTurn : float(std::atan(std::abs(x / z)));
    if (z > 0) a = kHalfTurn - a;
    if (x < 0) a = kFullTurn - a;
    return a;
}

/// How far along the way from a to b a place lies: 0 at a, 1 at b.
inline float along(Vec3 place, Vec3 a, Vec3 b) {
    const Vec3 way = a - b;
    const float size = float((Real(a.z) - b.z) * way.z + (Real(a.x) - b.x) * way.x);
    if (size == 0) return 0;
    return float(((Real(way.z) - place.z) * a.z + (Real(way.x) - place.x) * a.x + Real(b.x) * place.x +
                  Real(b.z) * place.z) / size);
}

/// A place on the map, in whole units.
struct Spot {
    int x = 0, z = 0;
};

/// Where a place lies for something that is turned by an angle.
inline Spot seen_from(float angle, Spot p) {
    const Real c = std::cos(Real(angle)), s = std::sin(Real(angle));
    return {int(p.x * c + p.z * s), int(p.z * c - p.x * s)};
}

inline int sign(Real v) { return v < 0 ? -1 : 1; }

/// Values that glide after a target. `keep(n)` is the share of the distance left after one
/// step: n = 0 closes half of it in a fiftieth of a second, n = 99 takes seconds.
class Smoothing {
 public:
    explicit Smoothing(float step) : rate_(std::min(std::floor(1 / double(step)) + 1, 50.0)) {}
    float keep(int n) const {
        // The original has a table with a hundred numbers for each rate. A wheel that is more than
        // worn out asks for one beyond them and gets the start of the next line: its spring snaps back.
        const double rate = n < 100 ? rate_ : rate_ + 1;
        return rate > 50 ? 0 : float(std::pow(0.5 + double(0.005f) * (n % 100), 50 / rate));
    }
    void follow(float& value, float target, int n) const {
        value = float((Real(value) - target) * keep(n) + target);
    }
    /// The short way round. The result is between 0 and 2 pi.
    void follow_angle(float& value, float target, int n) const {
        if (value != target) {
            // Two of the four cases round once more than the others, as the original does.
            Real left = Real(value) - target;
            if (left >= kHalfTurn) left -= kFullTurn;
            else if (left > 0) left = float(left);
            else if (left <= -kHalfTurn) left = Real(float(left)) + kFullTurn;
            value = float(left * keep(n) + target);
        }
        if (value < 0) value += kFullTurn;
        else if (value >= kFullTurn) value -= kFullTurn;
    }

 private:
    double rate_;  // steps per second, 50 at most
};

}  // namespace rally
