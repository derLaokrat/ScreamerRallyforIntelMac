// A race from the countdown to the finish: whose turn it is, clocks, laps, records, the ghost.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "camera.hpp"
#include "field.hpp"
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

/// One car of a race, and all that belongs to it.
struct Racer {
    int model = 0;             // of the garage
    std::string name;
    CarData data;
    Car car;
    Pose pose;
    Times times;
    std::vector<Puff> puffs;
    bool in_tunnel = false;
    int skid = 0;              // 0 ... 100: how much the tyres scream
    double distance = 0;       // on the way so far, at the end of the last step
    double coast = 0;          // after the finish: seconds until the brakes
    double dust = 0;           // seconds since the last cloud
};

struct Happened {
    bool started = false, countdown = false;     // the lights went out; one more second is over
    int gear = 0;                                // -1, 1: a new gear
    float landed = 0;                            // speed of falling
    float hit = 0;                               // force of a blow against a wall
    float bump = 0;                              // and against another car
    std::optional<int> sector;                   // this one is finished
    std::optional<double> gap;                   // to the leader, the ghost or the best lap there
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
        std::string name;
        std::vector<int> opponents;                  // their cars, from the back of the grid to the front
        Level level = Level::Normal;
    };

    /// `model`: which car of the garage. The course, the garage and the ghost have to outlive the race.
    Race(const Course& course, const Garage& garage, int model, const Options& options, const Records& records,
         const Ghost* ghost = nullptr);

    /// The next step of the game.
    void step(const Controls& controls);
    void look(View view);

    const Course& course() const { return course_; }
    const Options& options() const { return options_; }
    /// All cars. The first one is the player's.
    const std::vector<Racer>& racers() const { return racers_; }
    const Racer& own() const { return racers_.front(); }
    const Car& car() const { return own().car; }
    const Pose& pose() const { return own().pose; }
    const Pose* ghost() const;
    const Garage& garage() const { return garage_; }
    int model() const { return own().model; }
    int ghost_model() const { return ghost_ ? ghost_->model : 0; }
    const Camera& camera() const { return camera_; }
    const Times& times() const { return own().times; }
    const Records& records() const { return records_; }
    /// Where a puff of this car is in the world.
    Vec3 place_of(const Racer& racer, const Puff& puff) const;
    const std::vector<Spark>& sparks() const { return sparks_; }
    const Happened& happened() const { return happened_; }
    /// Seconds since the countdown began.
    double clock() const { return clock_; }
    bool started() const { return started_; }
    /// Of the player.
    bool finished() const { return own().car.progress.done; }
    double since_finish() const { return finished() ? clock_ - finished_at_ : 0; }
    int place() const { return own().car.progress.place; }
    int lap() const;
    int skid() const { return own().skid; }
    bool wrong_way() const { return car().forwards <= -1; }
    bool in_tunnel() const { return own().in_tunnel; }
    /// The drive of this race, for the next ghost.
    Ghost take_drive();

 private:
    void enter(int model, const std::string& name, const Setup& setup, bool computer);
    void move(Racer& racer, const Step& step);
    void meet(const Step& step);
    void measure(Racer& racer, const Step& step);
    void new_sector(Racer& racer, int before);
    void new_lap(Racer& racer, double late);
    void take_wheel(Racer& racer, const Step& step);
    void listen();
    void show(Racer& racer, const Step& step);
    void raise_dust(Racer& racer, const Step& step);
    void throw_sparks(double force, Vec3 place, Vec3 speed);
    void fly(const Step& step);
    bool is_own(const Racer& racer) const { return &racer == racers_.data(); }
    int random();

    const Course& course_;
    const Garage& garage_;
    Options options_;
    std::vector<Racer> racers_;
    std::vector<Car*> cars_;                         // the same ones, for those who only care for them
    Controls controls_;
    Camera camera_;
    Records records_;
    Ghost drive_;
    const Ghost* ghost_;
    Happened happened_;
    std::vector<Spark> sparks_;
    std::vector<double> first_;                      // when the leader was through with each sector
    double clock_ = 0, finished_at_ = 0;
    bool started_ = false;
    int made_ = 0;
    size_t note_ = 0;
    uint32_t seed_ = 1;
};

}  // namespace rally
