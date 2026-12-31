// A race from the countdown to the finish: whose turn it is, clocks, laps, records, the ghost.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "camera.hpp"
#include "dust.hpp"
#include "field.hpp"
#include "garage.hpp"

namespace rally {

/// One step of the game, on the watch. The cars move for a tenth longer, as they always did.
inline constexpr double kTick = 0.03;
inline constexpr float kMovement = 0.03299998f;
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
    std::array<float, kCorners> turn{}, rise{};      // how far a wheel has rolled, and how far the road lifts it
    std::array<float, kCorners> spin{};              // how far it has rolled in this step: more than half a turn, if need be
    uint32_t state = 0;                              // see State
    float scroll_x = 0, scroll_z = 0;                // of what the paint reflects
    float way = 0;                                   // laps since the start
};
/// Bits of Pose::state. The models of the cars know them.
enum State : uint32_t {
    kBraking = 0x200, kInTunnel = 0x80000,
    kTornFront = 0x800, kTornBack = 0x1000, kTornRight = 0x2000, kTornLeft = 0x4000,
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
    bool in_tunnel = false;
    int skid = 0;              // 0 ... 100: how much the tyres scream
    double distance = 0;       // on the way so far, at the end of the last step
    float coast = 0;           // after the finish: seconds until the brakes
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

/// Somebody before the screen. Two of them share it.
struct Player {
    Controls controls;
    Camera camera;
    Happened happened;
    double finished_at = 0;
    size_t note = 0;                             // the next bend that the co-driver knows of
    std::vector<double> way;                     // how far after every step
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
        std::vector<Driver> players{1};              // one or two
        std::vector<int> opponents;                  // their cars, from the back of the grid to the front
        bool arcade = true;                          // in all other races the opponents have better cars, and more courage
        int laps = 3;                                // 0: as many as you like
        bool damages = false;
        bool demo = false;                           // the computer drives
        View view = View::Behind;
        Level level = Level::Normal;
        bool rain = false;                           // from the beginning, so the road is wet
    };

    /// The course, the garage and the ghost have to outlive the race.
    Race(const Course& course, const Garage& garage, const Options& options, const Records& records, const Ghost* ghost = nullptr);

    /// The next step of the game.
    void step(const Controls& first, const Controls& second = {});
    void look(View view);
    /// From now on it rains, or it stops. The road takes its time.
    void rain(bool falls) { rains_ = falls; }
    bool rains() const { return rains_; }
    float wet() const { return wet_; }

    const Course& course() const { return course_; }
    const Garage& garage() const { return garage_; }
    const Options& options() const { return options_; }
    /// All cars. The first ones are those of the players.
    const std::vector<Racer>& racers() const { return racers_; }
    const std::vector<Player>& players() const { return players_; }
    const std::vector<Spark>& sparks() const { return sparks_; }
    /// Dust, smoke, snow and clods.
    const std::vector<Grain>& grains() const { return dust_.grains(); }
    const Records& records() const { return records_; }
    const Pose* ghost() const;
    int ghost_model() const { return ghost_ ? ghost_->model : 0; }
    /// Seconds since the countdown began.
    double clock() const { return clock_; }
    bool started() const { return started_; }
    /// The drive of this race, for the next ghost.
    Ghost take_drive();

    // Of one player, usually the only one.
    const Racer& own(size_t player = 0) const { return racers_[player]; }
    const Car& car(size_t player = 0) const { return own(player).car; }
    const Pose& pose(size_t player = 0) const { return own(player).pose; }
    const Times& times(size_t player = 0) const { return own(player).times; }
    const Camera& camera(size_t player = 0) const { return players_[player].camera; }
    const Happened& happened(size_t player = 0) const { return players_[player].happened; }
    bool finished(size_t player = 0) const { return car(player).progress.done; }
    double since_finish(size_t player = 0) const { return finished(player) ? clock_ - players_[player].finished_at : 0; }
    int place(size_t player = 0) const { return car(player).progress.place; }
    int lap(size_t player = 0) const;
    bool wrong_way(size_t player = 0) const { return car(player).forwards <= -1; }
    /// Between two players: how many seconds ago the one in front was where the other is now.
    std::optional<double> lead() const;

 private:
    void enter(const Driver& driver, bool computer);
    void move(Racer& racer, const Step& step);
    void meet(const Step& step);
    void measure(Racer& racer, const Step& step);
    void new_sector(Racer& racer, int before);
    void new_lap(Racer& racer, double late);
    void take_wheel(Racer& racer, const Step& step);
    void listen(size_t player);
    float rise(const Racer& racer, int corner) const;
    void show(Racer& racer, const Step& step);
    void throw_sparks(double force, Vec3 place, Vec3 speed);
    void fly(const Step& step);
    /// Null for those that the computer drives.
    Player* player_of(const Racer& racer);
    const Player* player_of(const Racer& racer) const { return const_cast<Race*>(this)->player_of(racer); }
    int random();

    const Course& course_;
    const Garage& garage_;
    Options options_;
    std::vector<Racer> racers_;
    std::vector<Car*> cars_;                         // the same ones, for those who only care for them
    std::vector<Player> players_;
    Records records_;
    Ghost drive_;
    const Ghost* ghost_;
    std::vector<Spark> sparks_;
    Dust dust_;
    std::vector<double> first_;                      // when the leader was through with each sector
    double clock_ = 0;
    float beat_ = 0;                                 // the same as the original counts it: the computer drivers go by it
    float direction_ = 0;                            // of the road, as the last car was told
    bool started_ = false, rains_ = false;
    float wet_ = 0;                                  // the road, 0 ... 1
    int made_ = 0;
    uint32_t seed_ = 1;
};

}  // namespace rally
