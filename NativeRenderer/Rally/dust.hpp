// What the wheels throw up: clouds that hang in the air, and clods that fall down again.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <vector>

#include "car.hpp"

namespace rally {

/// A cloud or a clod. Its start says where it is at any later moment, also between two steps of
/// the race: a cloud comes to a stop in the air, grows, and rises or sinks a little. A clod falls.
struct Grain {
    enum Look : uint8_t { kDust, kPowder, kSpray, kEarth, kSnow };   // clouds, those of snow and of water, clods, lumps of snow

    uint32_t number = 0;         // no two of a race have the same
    Look look = kDust;
    uint32_t color = 0;          // 0xRRGGBB
    double born = 0;             // on the clock of the race
    float lasts = 0;             // seconds
    Vec3 place, speed;           // at the start, in units and units a second
    float stop = 1;              // how soon the air stops a cloud
    float size = 0, grown = 0;   // from the middle to the edge, at the start and in the end
    float thick = 0;             // 0 ... 1

    bool cloud() const { return look <= kSpray; }
    float size_at(double clock) const;
    Vec3 place_at(double clock) const;
};

/// Everything that is in the air during a race, but for the rain itself.
class Dust {
 public:
    static constexpr size_t most = 2400;

    /// What the wheels of a car throw up during the step that ends at this moment. From close by many
    /// thin clouds make one that moves, from afar fewer and thicker ones do.
    void raise(const Car& car, const Course& course, const Step& step, double clock, bool close_by);
    /// Takes away what was over at this moment.
    void settle(double clock);
    const std::vector<Grain>& grains() const { return grains_; }

 private:
    float chance();                                  // 0 ... 1
    float chance(float from, float to) { return from + (to - from) * chance(); }
    int count(float many) { return int(many + chance()); }

    std::vector<Grain> grains_;
    uint32_t made_ = 0, seed_ = 2463534242;
};

/// How far the wheels slip on their ground, 0 ... 1: that far tyres scream and dust flies.
double slipping(const Car& car);

}  // namespace rally
