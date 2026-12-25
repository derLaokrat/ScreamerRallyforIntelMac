// A race from the countdown to the finish: whose turn it is, clocks, laps, records, the ghost.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "camera.hpp"
#include "garage.hpp"

namespace rally {

/// One step of the game, on the watch. The cars move for a tenth longer, as they always did.
inline constexpr double kTick = 0.03;
inline constexpr float kMovement = 0.033f;
inline constexpr double kCountdown = 3;
/// Stands for a time that nobody has driven yet.
inline constexpr double kNoTime = 3599.999;
inline constexpr int kSectors = 5;

using Sectors = std::array<double, kSectors>;

/// The best that was ever driven on a course.
struct Records {
    double total = kNoTime, lap = kNoTime;
    Sectors sectors{kNoTime, kNoTime, kNoTime, kNoTime, kNoTime};  // of the best lap, each from its start
};

struct Times {
    double total = 0, lap = 0, best_lap = kNoTime;
    Sectors sectors{};                     // of this lap, 0 as long as it was not there
    std::vector<double> laps;
};

/// All that is needed to draw a car at one moment, and all that a ghost remembers.
struct Pose {
    Vec3 place;
    float pitch = 0, heading = 0, roll = 0;
    float lean_pitch = 0, lean_roll = 0, lift = 0;   // the body on its springs
    float steer = 0;                                 // the front wheels, for the eye
    float ground = 0, slope = 0, tilt = 0;           // the road below, for the shadow
    std::array<float, kCorners> turn{}, bump{};      // how far a wheel has rolled, and how high it stands
    std::array<float, kCorners> spin{};              // how far it has rolled in this step: more than half a turn, if need be
    uint32_t state = 0;                              // see State
    float scroll_x = 0, scroll_z = 0;                // of what the paint reflects
    float way = 0;                                   // laps since the start
};
/// Bits of Pose::state. The models of the cars know them.
enum State : uint32_t {
    kBraking = 0x200, kFrontBlurred = 0x400, kRearBlurred = 0x8000, kInTunnel = 0x80000,
    kTornFront = 0x800, kTornBack = 0x1000, kTornRight = 0x2000, kTornLeft = 0x4000,
};

/// A cloud of dust behind a wheel.
struct Puff {
    int number = 0;          // no two of a race have the same
    int kind = 0;            // 1 light, 2 dark
    double age = 0;          // 0 ... 1
    Vec3 place;              // in the world, or seen from the car
    bool with_car = false;   // where the camera is behind it, the dust stays with the car
};

/// A splinter from a wall.
struct Spark {
    int number = 0;
    Vec3 place, speed, angles;
    double left = 0;         // seconds
};

struct Happened {
    bool started = false, countdown = false;     // the lights went out; one more second is over
    int gear = 0;                                // -1, 1: a new gear
    float landed = 0;                            // speed of falling
    float hit = 0;                               // force of a blow
    std::optional<int> sector;                   // this one is finished
    std::optional<double> gap;                   // against the ghost, or the best lap, there
    bool lap = false, best_lap = false, record_lap = false;
    bool finished = false, record_total = false;
    std::optional<Turn> note;                    // the co-driver speaks
};

/// The race of another day, step by step.
struct Ghost {
    int model = 0;                 // of the garage
    double total = kNoTime;
    std::vector<Pose> poses;
    std::vector<double> sectors;   // the time at the end of each
};

class Race {
 public:
    struct Options {
        int laps = 3;            // 0: as many as you like
        bool automatic = true;
        bool damages = false;
        bool demo = false;       // the computer drives
        View view = View::Behind;
        Setup setup;
    };

    /// `model`: which car of the garage. The course, the garage and the ghost have to outlive the race.
    Race(const Course& course, const Garage& garage, int model, const Options& options, const Records& records,
         const Ghost* ghost = nullptr);

    /// The next step of the game.
    void step(const Controls& controls);
    void look(View view);

    const Course& course() const { return course_; }
    const Options& options() const { return options_; }
    const Car& car() const { return car_; }
    const Pose& pose() const { return pose_; }
    const Pose* ghost() const;
    const Garage& garage() const { return garage_; }
    int model() const { return model_; }
    int ghost_model() const { return ghost_ ? ghost_->model : 0; }
    const Camera& camera() const { return camera_; }
    const Times& times() const { return times_; }
    const Records& records() const { return records_; }
    const std::vector<Puff>& puffs() const { return puffs_; }
    /// Where a puff is in the world.
    Vec3 place_of(const Puff& puff) const;
    const std::vector<Spark>& sparks() const { return sparks_; }
    const Happened& happened() const { return happened_; }
    /// Seconds since the countdown began.
    double clock() const { return clock_; }
    bool started() const { return started_; }
    bool finished() const { return finished_; }
    double since_finish() const { return finished_ ? clock_ - finished_at_ : 0; }
    int lap() const;
    int skid() const { return skid_; }           // 0 ... 100: how much the tyres scream
    bool wrong_way() const { return car_.forwards <= -1; }
    bool in_tunnel() const { return in_tunnel_; }
    /// The drive of this race, for the next ghost.
    Ghost take_drive();

 private:
    void move(const Step& step);
    void measure(const Step& step);
    void new_sector(int before);
    void new_lap(double late);
    void show(const Step& step);
    void raise_dust(const Step& step);
    void throw_sparks(const Events& events, const Step& step);
    int random();

    const Course& course_;
    const Garage& garage_;
    const int model_;
    Options options_;
    CarData data_;
    Car car_;
    Controls controls_;
    Camera camera_;
    Records records_;
    Times times_;
    Pose pose_;
    Ghost drive_;
    const Ghost* ghost_;
    Happened happened_;
    std::vector<Puff> puffs_;
    std::vector<Spark> sparks_;
    double clock_ = 0, finished_at_ = 0, dust_ = 0, coast_ = 0, distance_ = 0;
    bool started_ = false, finished_ = false, in_tunnel_ = false;
    int skid_ = 0, made_ = 0;
    size_t note_ = 0;
    uint32_t seed_ = 1;
};

}  // namespace rally
