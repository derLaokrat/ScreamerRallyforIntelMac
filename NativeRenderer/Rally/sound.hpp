// What a race sounds like. The recordings and drawn sounds are mixed here, sample by sample.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "race.hpp"

namespace rally {

struct Sound {
    std::vector<float> samples;
};

/// An engine at one speed: some of its cycles (two turns each) out of a recording. In all of
/// them the same cylinder fires at the same moment.
struct Turning {
    float speed = 0;                // turns a minute
    int cycles = 0, size = 0;       // `size` samples each
    const float* data = nullptr;
    const uint8_t* gap = nullptr;   // 1 for a cycle after which another place of the recording follows
};

/// All the sounds of the game, read from a folder of WAV files.
class Sounds {
 public:
    static Sounds load(const std::string& folder);
    /// nullptr if there is no such sound.
    const Sound* find(std::string_view name) const;
    /// From slow to fast. Empty if there is no such engine.
    std::vector<Turning> engine(std::string_view name) const;
    bool empty() const { return sounds_.empty(); }

 private:
    std::map<std::string, Sound, std::less<>> sounds_;
    std::map<std::string, std::vector<Turning>, std::less<>> engines_;
    std::vector<std::vector<uint8_t>> gaps_;
};

/// One running engine.
class Motor {
 public:
    /// How it runs, and how it reaches the ear.
    struct Tone {
        float rpm = 0, throttle = 0;      // 0 ... 1
        float level = 0, pan = 0, doppler = 1, dull = 0;
    };
    void fit(const std::vector<Turning>& turnings);
    /// Glides from `now` to `goal`, a little further with each sample.
    void lead(const Tone& goal, float share);
    /// The next sample.
    float run(double rate);
    float pan() const { return now_.pan; }
    bool silent() const { return turnings_ == 0 || (now_.level < 1e-4f && step_.level <= 0); }

 private:
    /// Which of the recorded cycles is heard. Now and then it goes on with another one, so that
    /// nothing comes round again and again.
    struct Needle {
        int now = 0, before = -1;      // -1: there was no jump
    };
    static constexpr size_t kMostTurnings = 24;
    void next_cycle();
    float sample(double turns_per_minute) const;

    std::array<Turning, kMostTurnings> engine_{};
    std::array<Needle, kMostTurnings> needles_{};
    size_t turnings_ = 0;
    float slowest_ = 900, fastest_ = 7500;   // turns a minute at rest, and at the limit
    uint32_t dice_ = 11;
    float unsteady_ = 0;
    double cycle_ = 0;                       // 0 ... 1
    float soft_[2] = {};                     // the closed throttle takes the edge off
    Tone now_, step_;
};

/// The game tells after each step what there is to hear, the loudspeaker asks for samples
/// whenever it needs some. Neither waits for the other.
class Mixer {
 public:
    explicit Mixer(const Sounds& sounds, double rate = 44100);

    /// A race begins with these engines, the player's first. Without any all is quiet.
    void enter(const std::vector<std::string>& engines);
    void hear(const Race& race);
    /// One single sound of the race. `side`: -1 left ... 1 right.
    void play(std::string_view name, float gain = 1, float pitch = 1, float side = 0);
    /// One of the pages, which a pause does not silence.
    void click(std::string_view name);
    void pause(bool paused);
    void volume(float volume);

    /// Fills both channels. Never waits.
    void render(float* left, float* right, int frames);

 private:
    static constexpr size_t kMostCars = 6;
    enum Loop { kAsphalt, kDirt, kStone, kWood, kGrass, kGravel, kGravelFast, kSand, kSnow, kSlide, kSqueal,
                kScrape, kWind, kWet, kRainLeft, kRainRight, kRainRoof, kLoops };
    struct Voice {             // a loop
        const Sound* sound = nullptr;
        double at = 0;
        float left = 0, right = 0, pitch = 1;
    };
    struct Level {
        float left = 0, right = 0, pitch = 1;
    };
    struct Shot {
        const Sound* sound = nullptr;
        double at = 0;
        float left = 0, right = 0, pitch = 1;
        bool page = false;     // not of the race
    };
    /// The wish of the game, taken over by render().
    struct Scene {
        std::array<Level, kLoops> loops{};
        std::array<Motor::Tone, kMostCars> engines{};
        float room = 0, doppler = 1, volume = 1;
        bool paused = false;
    };
    struct Echo {              // walls of a tunnel
        std::vector<float> line;
        size_t at = 0;
        float dull = 0;
    };

    void take_over();
    /// The car of a player, from the driver's seat or from beside the course.
    void hear_player(const Race& race, size_t number, Scene& scene);
    void hear_others(const Race& race, Scene& scene);
    void hear_rain(const Race& race, Scene& scene);
    void room(float in, float& left, float& right);
    float chance();

    const Sounds& sounds_;
    double rate_;

    // Shared, for the length of a few copies.
    std::mutex lock_;
    Scene wish_;
    std::vector<Shot> wanted_;
    std::array<Motor, kMostCars> wanted_motors_{};
    bool new_race_ = false;

    // Only the game's side.
    struct Ear {               // of a player
        float boost = 0, throttle = 0, lifted = 1;
        std::array<float, kMostCars> distance{};  // of each car. Below 0: not known yet
        int cuts = 0;                             // of the camera
        double silent = 0;
    };
    std::array<Ear, 2> ears_;
    uint32_t seed_ = 7;

    // Only the loudspeaker's side.
    Scene now_, goal_;
    std::array<Voice, kLoops> loops_{};
    std::array<Motor, kMostCars> motors_{};
    std::array<Shot, 24> shots_{};
    std::array<Echo, 4> echoes_;
    std::vector<float> near_;  // a little of the engine comes back from the ground and the walls
    size_t near_at_ = 0;
};

}  // namespace rally
