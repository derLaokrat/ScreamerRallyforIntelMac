// SPDX-License-Identifier: GPL-3.0-only
#include "dust.hpp"

#include <algorithm>

#include "course.hpp"

namespace rally {

namespace {
constexpr double kSlipping = 0.93;            // the traction below which a tyre slips
constexpr float kGravity = float(9.81 * kMetre), kGrow = 2.8f;     // how fast a cloud spreads
constexpr float kClouds = 80, kClods = 75;    // of one wheel in a second, at most
constexpr uint32_t kSmoke = 0xd6d8da;         // of a tyre on a hard road

/// How much a ground gives: behind a wheel that rolls and one that slides, and how much of it are clods.
struct Loose {
    float rolling = 0, sliding = 0, clods = 0;
    bool smoke = false, snow = false;
    uint32_t color = 0;
};

/// The game names six kinds of ground (see sound.cpp).
Loose loose(const RoadKind& road, const RoadKind* snow) {
    if (!(road.dust & 3)) return {};
    const bool hard = road.rolling_sound == 1 || road.rolling_sound == 2 || (road.rolling_sound == 0 && road.skid_sound == 1);
    // In winter there is powder on every road.
    if (hard && snow) return {0.35f, 0.7f, 0, false, true, snow->color};
    if (hard) return {0, road.rolling_sound == 0 ? 0.8f : 0.45f, 0, true, false, kSmoke};       // asphalt; stone and wood
    switch (road.rolling_sound) {
        case 0: return {0.5f, 1, 0.4f, false, false, road.color};                               // dirt
        case 3:                                                                                 // grass; gravel
            return road.dust_spread < 32 ? Loose{0.12f, 0.5f, 1, false, false, road.color} : Loose{0.55f, 1, 1, false, false, road.color};
        case 4: return {0.7f, 1, 0.5f, false, false, road.color};                               // sand
        default: return {0.6f, 1, 0.9f, false, true, road.color};                               // snow
    }
}

/// Dust is paler than the ground it comes from.
uint32_t paler(uint32_t color, float much) {
    uint32_t mixed = 0;
    for (int shift : {16, 8, 0}) {
        const float part = float(color >> shift & 255);
        mixed |= uint32_t(part + (255 - part) * much + 0.5f) << shift;
    }
    return mixed;
}
}  // namespace

double slipping(const Car& car) {
    return car.now.grounded > 0 && car.traction < kSlipping ? std::min((kSlipping - car.traction) * 10, 1.0) : 0;
}

float Grain::size_at(double clock) const {
    return cloud() ? grown + (size - grown) * std::exp(-kGrow * float(clock - born)) : size;
}

Vec3 Grain::place_at(double clock) const {
    const float t = float(clock - born);
    if (!cloud()) return place + speed * t - Vec3{0, 0.5f * kGravity * t * t, 0};
    // It stands on the ground while it grows. Dust goes on rising, snow comes down.
    const float drift = look == kPowder ? -0.25f : 0.3f;
    return place + speed * ((1 - std::exp(-stop * t)) / stop) + Vec3{0, 0.6f * (size_at(clock) - size) + drift * float(kMetre) * t, 0};
}

float Dust::chance() {
    seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
    return float(seed_ >> 8) / float(1 << 24);
}

void Dust::raise(const Car& car, const Course& course, const Step& step, double clock, bool close_by) {
    const Motion& m = car.now;
    const float fast = std::min(std::abs(m.speed) / 90, 1.0f);
    const float slide = std::max(float(slipping(car)), std::min(2 * std::abs(std::sin(car.drift)), 1.0f) * fast);
    for (size_t i = 0; i < kCorners; ++i) {
        const Wheel& wheel = m.wheel[i];
        const Vec3 from = car.before.corner[i], way = m.corner[i] - from;
        if (!wheel.carries || std::hypot(way.x, way.z) > 6 * kMetre) continue;
        const Loose ground = loose(course.kind(wheel.road), course.snow());
        // The front wheels only push their way. The rear ones drive, and they are the ones that slide.
        const float share = is_front(int(i)) ? 0.4f : 1.0f, slides = is_front(int(i)) ? 0 : slide;
        const float much = std::min(ground.rolling * fast * fast + ground.sliding * slides * (0.35f + 0.65f * fast), 1.0f);
        if (much < 0.02f) continue;
        const Vec3 speed = way * (1 / step.clock);
        const auto start = [&](Grain::Look look) -> Grain& {
            // Somewhere on the way that the wheel took in this step.
            const float part = chance();
            Grain& g = grains_.emplace_back();
            g.number = ++made_, g.look = look;
            g.born = clock - (1 - part) * step.clock;
            g.place = from + way * part + Vec3{chance(-60, 60), 0, chance(-60, 60)};
            g.place.y = wheel.ground;
            return g;
        };
        for (int n = count(kClouds * (close_by ? 1 : 0.4f) * share * (0.55f + 0.45f * much) * step.clock); n > 0 && grains_.size() < most; --n) {
            Grain& g = start(ground.snow ? Grain::kPowder : Grain::kDust);
            // Half of it stays in the air where it was raised. The other half whirls behind the tail
            // and goes along with the car, until the wake lets go of it.
            const bool wake = chance() < 0.6f;
            const float along = wake ? chance(0.88f, 0.99f) : chance(0.2f, 0.6f), aside = (wake ? 0.5f : 1.0f) * float(kMetre);
            g.stop = wake ? 0.9f : 2.6f;
            g.speed = Vec3{speed.x * along + chance(-aside, aside), float(kMetre) * chance(0.3f, 0.8f + 1.4f * much),
                           speed.z * along + chance(-aside, aside)};
            g.lasts = chance(0.7f, 1.3f);
            g.size = chance(90, 150), g.grown = chance(300, 480) + 200 * much;
            g.place.y += 0.55f * g.size;
            g.thick = (0.3f + 0.35f * much) * (close_by ? 1 : 1.5f);
            g.color = ground.smoke ? ground.color : paler(ground.color, ground.snow ? 0.75f : 0.3f);
        }
        const float clods = share * ground.clods * std::min(0.3f * fast * fast + slides * (0.3f + 0.7f * fast), 1.0f);
        for (int n = count(kClods * clods * step.clock); n > 0 && grains_.size() < most; --n) {
            Grain& g = start(ground.snow ? Grain::kSnow : Grain::kEarth);
            const float along = chance(0.45f, 0.97f), aside = 1.6f * float(kMetre), up = float(kMetre) * chance(1.2f, 2.6f + 2.4f * slides);
            g.speed = Vec3{speed.x * along + chance(-aside, aside), up, speed.z * along + chance(-aside, aside)};
            // Many small ones, and a few that one can see from afar.
            const float big = chance();
            g.size = g.grown = 5 + (ground.snow ? 20.0f : 17.0f) * big * big * big;
            g.lasts = 2 * up / kGravity;                 // until it is on the ground again
            g.thick = 1;
            g.color = ground.snow ? paler(ground.color, 0.6f) : ground.color;
        }
    }
}

void Dust::settle(double clock) {
    std::erase_if(grains_, [&](const Grain& g) { return clock - g.born > g.lasts; });
}

}  // namespace rally
