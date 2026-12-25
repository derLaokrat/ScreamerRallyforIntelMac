// Small helpers of the driving model.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Lengths are counted in steps of 2.5 mm, 400 to the metre. Seen along -z, x points to the
// left and y up. Angles are radians: 0 looks along -z, and they grow to the left. Speeds are
// km/h, times are seconds.
#pragma once

#include <algorithm>
#include <cmath>

namespace rally {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kMetre = 400;
inline constexpr double kUnitsPerSecondToKmh = 3600 * 2.5e-6;

/// Places are whole numbers of units, cut off and not rounded, as in the original.
inline float unit(double v) { return float(std::trunc(v)); }

struct Vec3 {
    float x = 0, y = 0, z = 0;
    friend Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend Vec3 operator*(Vec3 a, double k) { return {float(a.x * k), float(a.y * k), float(a.z * k)}; }
};

/// Adds without rounding in between.
template <class... More>
Vec3 sum(Vec3 first, More... more) {
    return {float((double(first.x) + ... + double(more.x))), float((double(first.y) + ... + double(more.y))),
            float((double(first.z) + ... + double(more.z)))};
}

inline double length(Vec3 v) { return std::sqrt(double(v.x) * v.x + double(v.y) * v.y + double(v.z) * v.z); }

/// Folds an angle into -pi ... pi.
inline double wrap(double a) { return std::remainder(a, 2 * kPi); }

/// The direction of a step (x, z), 0 ... 2 pi.
inline double heading(double x, double z) {
    if (x == 0 && z == 0) return kPi / 2;
    const double a = std::atan2(x, -z);
    return a < 0 ? a + 2 * kPi : a;
}

inline int sign(double v) { return v < 0 ? -1 : 1; }

/// Values that glide after a target. `keep(n)` is the share of the distance left after one
/// step: n = 0 closes half of it in a fiftieth of a second, n = 99 takes seconds.
class Smoothing {
 public:
    explicit Smoothing(double step) : rate_(std::min(std::floor(1 / step) + 1, 50.0)) {}
    double keep(int n) const {
        // The original has a table with a hundred numbers for each rate. A wheel that is more than
        // worn out asks for one beyond them and gets the start of the next line: its spring snaps back.
        const double rate = n < 100 ? rate_ : std::min(rate_ + 1, 50.0);
        return std::pow(0.5 + 0.005 * (n % 100), 50 / rate);
    }
    void follow(float& value, double target, int n) const { value = float((value - target) * keep(n) + target); }
    void follow_angle(float& value, double target, int n) const {
        value = float(wrap(target + wrap(value - target) * keep(n)));
    }

 private:
    double rate_;  // steps per second, 50 at most
};

}  // namespace rally
