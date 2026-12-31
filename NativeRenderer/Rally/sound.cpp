// SPDX-License-Identifier: GPL-3.0-only
#include "sound.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace rally {

namespace {

constexpr double kSourceRate = 44100;
constexpr int kBlock = 64;                    // samples between two looks at the wishes
constexpr float kLasting = 0.42f;              // what never ends stays behind what happens once
constexpr float kSpeedOfSound = 343 * float(kMetre);
constexpr float kPlace = 0.35f;               // the part of a cycle in which another one takes over
constexpr const char* kLoopNames[] = {"asphalt", "sand", "stone", "wood", "grass", "gravel", "gravel-fast",
                                      "sand", "snow", "slide", "squeal", "scrape", "wind", "wet", "rain", "rain", "rain-roof"};

std::vector<float> read_wave(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<char> all((std::istreambuf_iterator<char>(file)), {});
    if (all.size() < 44 || std::memcmp(all.data(), "RIFF", 4) || std::memcmp(all.data() + 8, "WAVE", 4)) return {};
    for (size_t at = 12; at + 8 <= all.size();) {
        uint32_t size;
        std::memcpy(&size, all.data() + at + 4, 4);
        if (!std::memcmp(all.data() + at, "data", 4)) {
            const size_t count = std::min(size_t(size), all.size() - at - 8) / 2;
            std::vector<float> samples(count);
            for (size_t i = 0; i < count; ++i) {
                int16_t value;
                std::memcpy(&value, all.data() + at + 8 + 2 * i, 2);
                samples[i] = value / 32768.0f;
            }
            return samples;
        }
        at += 8 + size + (size & 1);
    }
    return {};
}

float sample_at(const std::vector<float>& s, double at) {
    const size_t i = size_t(at), next = i + 1 < s.size() ? i + 1 : 0;
    return s[i] + float(at - double(i)) * (s[next] - s[i]);
}

float smooth(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

/// Loud peaks bend instead of breaking.
float soften(float x) {
    const float a = std::abs(x);
    if (a <= 0.7f) return x;
    const float over = (a - 0.7f) / 0.3f;
    return std::copysign(0.7f + 0.3f * over / (1 + over), x);
}

}  // namespace

Sounds Sounds::load(const std::string& folder) {
    Sounds all;
    std::error_code failed;
    for (const auto& entry : std::filesystem::directory_iterator(folder, failed)) {
        if (entry.path().extension() != ".wav") continue;
        Sound sound{read_wave(entry.path())};
        if (!sound.samples.empty()) all.sounds_.emplace(entry.path().stem().string(), std::move(sound));
    }
    // Each line: an engine, the samples of a cycle, then "turns:cycles,cycles ..." for each speed.
    // Cycles between two commas follow each other, and after the last of them comes one more.
    std::ifstream list(std::filesystem::path(folder) / "engines.txt");
    for (std::string line; std::getline(list, line);) {
        std::istringstream words(line);
        std::string name;
        int size = 0;
        words >> name >> size;
        const Sound* sound = all.find("engine-" + name);
        if (!sound || size < 16) continue;
        std::vector<Turning> turnings;
        size_t at = 0;
        for (std::string word; words >> word;) {
            Turning t;
            t.size = size, t.speed = std::strtof(word.c_str(), nullptr);
            t.data = sound->samples.data() + at;
            std::vector<uint8_t> gap;
            for (size_t place = word.find(':'); place != std::string::npos; place = word.find(',', place + 1)) {
                const int run = std::atoi(word.c_str() + place + 1);
                if (run < 1 || run > 10000) break;
                gap.insert(gap.end(), size_t(run), 0);
                gap.push_back(1);
            }
            t.cycles = int(gap.size());
            at += gap.size() * size_t(size);
            if (gap.empty() || t.speed <= 0 || at > sound->samples.size()) break;
            all.gaps_.push_back(std::move(gap));
            t.gap = all.gaps_.back().data();
            turnings.push_back(t);
        }
        all.engines_.emplace(name, std::move(turnings));
    }
    return all;
}

std::vector<Turning> Sounds::engine(std::string_view name) const {
    const auto found = engines_.find(name);
    return found == engines_.end() ? std::vector<Turning>() : found->second;
}

const Sound* Sounds::find(std::string_view name) const {
    const auto found = sounds_.find(name);
    return found == sounds_.end() ? nullptr : &found->second;
}

Mixer::Mixer(const Sounds& sounds, double rate) : sounds_(sounds), rate_(rate) {
    for (int i = 0; i < kLoops; ++i) loops_[size_t(i)].sound = sounds.find(kLoopNames[i]);
    // On the right the same rain is at another place of its recording, so it falls all around.
    if (const Sound* rain = loops_[kRainRight].sound) loops_[kRainRight].at = double(rain->samples.size()) / 2;
    constexpr double seconds[] = {0.0397, 0.0533, 0.0671, 0.0829};
    for (size_t i = 0; i < echoes_.size(); ++i) echoes_[i].line.assign(size_t(seconds[i] * rate), 0.0f);
    near_.assign(size_t(0.05 * rate), 0.0f);
    wanted_.reserve(64);
}

float Mixer::chance() {
    seed_ = seed_ * 1664525u + 1013904223u;
    return float(seed_ >> 8) / float(1 << 24);
}

void Mixer::enter(const std::vector<std::string>& engines) {
    for (Ear& ear : ears_) ear = {}, ear.distance.fill(-1);
    std::array<Motor, kMostCars> motors{};
    for (size_t n = 0; n < std::min(engines.size(), kMostCars); ++n) motors[n].fit(sounds_.engine(engines[n]));
    const std::lock_guard held(lock_);
    const float volume = wish_.volume;
    wish_ = {};
    wish_.volume = volume;
    wanted_motors_ = motors;
    new_race_ = true;
}

void Mixer::volume(float volume) {
    const std::lock_guard held(lock_);
    wish_.volume = volume;
}

void Mixer::pause(bool paused) {
    const std::lock_guard held(lock_);
    wish_.paused = paused;
}

void Mixer::play(std::string_view name, float gain, float pitch, float side) {
    Shot shot;
    shot.sound = sounds_.find(name);
    if (!shot.sound) return;
    shot.left = gain * std::min(1.0f, 1 - side);
    shot.right = gain * std::min(1.0f, 1 + side);
    shot.pitch = pitch;
    const std::lock_guard held(lock_);
    if (wanted_.size() < wanted_.capacity()) wanted_.push_back(shot);
}

void Mixer::click(std::string_view name) {
    Shot shot;
    shot.sound = sounds_.find(name);
    if (!shot.sound) return;
    shot.left = shot.right = 1;
    shot.page = true;
    const std::lock_guard held(lock_);
    if (wanted_.size() < wanted_.capacity()) wanted_.push_back(shot);
}

namespace {
/// Where a car is for the ear.
struct Heard {
    float away = 0;            // meters
    float pan = 0, doppler = 1;
};
/// `before`: the distance at the last step, in units.
Heard listen(const CameraPose& ear, Vec3 place, float& before) {
    const Vec3 way = place - ear.place;
    const float distance = float(length(way));
    Heard h;
    h.away = distance / float(kMetre);
    h.pan = float(-0.7 * (way.x * std::cos(ear.heading) + way.z * std::sin(ear.heading)) / std::max(distance, 1.0f));
    if (before >= 0) h.doppler = std::clamp(1 / (1 + (distance - before) / float(kTick) / kSpeedOfSound), 0.7f, 1.5f);
    before = distance;
    return h;
}
}  // namespace

/// The opponents: loud beside a player, and a mere hum a hundred meters away.
void Mixer::hear_others(const Race& race, Scene& scene) {
    const auto& racers = race.racers();
    const size_t players = race.players().size();
    for (size_t n = players; n < std::min(racers.size(), kMostCars); ++n) {
        const Car& car = racers[n].car;
        for (size_t p = 0; p < players; ++p) {
            CameraPose ear = race.camera(p).pose();
            if (race.camera(p).view() != View::Beside) ear.place = race.car(p).now.place;
            const Heard h = listen(ear, car.now.place, ears_[p].distance[n]);
            const float level = 0.95f / (1 + h.away / 7) * std::clamp(1.4f - h.away / 130, 0.0f, 1.0f);
            if (p > 0 && level <= scene.engines[n].level) continue;      // the other one is closer
            scene.engines[n] = {std::clamp(car.rpm / float(car.data->max_rpm), 0.0f, 1.0f), std::clamp(car.throttle, 0.0f, 1.0f), level, h.pan, h.doppler,
                                std::clamp(h.away / 90, 0.0f, 0.8f)};
        }
    }
}

void Mixer::hear(const Race& race) {
    Scene scene;
    {
        const std::lock_guard held(lock_);
        scene.volume = wish_.volume, scene.paused = wish_.paused;
    }
    for (size_t n = 0; n < race.players().size(); ++n) hear_player(race, n, scene);
    hear_others(race, scene);
    hear_rain(race, scene);
    if (const Happened& now = race.happened(); now.countdown) play(now.started ? "go" : "count");

    const std::lock_guard held(lock_);
    wish_ = scene;
}

/// It falls around everybody, inside a car on its roof, and in a tunnel on nobody.
void Mixer::hear_rain(const Race& race, Scene& scene) {
    if (!race.rains()) return;
    const float each = 1 / float(race.players().size());
    float open = 0, roof = 0;
    for (size_t n = 0; n < race.players().size(); ++n) {
        const View view = race.camera(n).view();
        if (race.own(n).in_tunnel && view != View::Beside) continue;
        open += each * (view == View::Inside ? 0.15f : 0.6f), roof += view == View::Inside ? 0.75f * each : 0;
    }
    scene.loops[kRainLeft] = {open, 0.25f * open, 1}, scene.loops[kRainRight] = {0.25f * open, open, 1}, scene.loops[kRainRoof] = {roof, roof, 1};
}

void Mixer::hear_player(const Race& race, size_t number, Scene& scene) {
    const Car& car = race.car(number);
    const Motion& m = car.now;
    const Happened& now = race.happened(number);
    const Camera& camera = race.camera(number);
    Ear& ear = ears_[number];

    // Beside the course the car comes and goes. Everywhere else the ear travels with it.
    if (ear.cuts != camera.cuts()) ear.distance.fill(-1), ear.cuts = camera.cuts();      // a new camera is no movement
    const bool beside = camera.view() == View::Beside;
    const Heard own = beside ? listen(camera.pose(), m.place, ear.distance[number]) : Heard{};
    // Of two players the first one sits on the right, where the arrow keys are.
    const bool alone = race.players().size() == 1;
    const float pan = std::clamp(own.pan + (alone ? 0 : number ? -0.4f : 0.4f), -1.0f, 1.0f);
    const float gain = (beside ? 1.25f / (1 + own.away / 14) : 1) * (alone ? 1 : 0.7f);
    if (number == 0) scene.doppler = own.doppler;
    if (race.own(number).in_tunnel) scene.room += alone ? 1 : 0.5f;

    const float throttle = std::clamp(car.throttle, 0.0f, 1.0f);
    const float rpm = std::clamp(car.rpm / float(car.data->max_rpm), 0.0f, 1.0f);
    const float speed = std::clamp(m.speed / float(car.data->top_speed), 0.0f, 1.3f);
    scene.engines[number] = {rpm, throttle, gain, pan, own.doppler, 0};

    // The turbo needs a moment, and lets go with a sigh. What is left burns in the exhaust.
    const auto one_of = [&](const char* name, int count) { return name + std::to_string(1 + int(chance() * (float(count) - 0.01f))); };
    ear.boost += (throttle * smooth(rpm * 1.6f - 0.35f) - ear.boost) * (throttle > 0.1f ? 0.05f : 0.2f);
    if (throttle < 0.2f && ear.throttle >= 0.2f) {
        if (ear.boost > 0.5f) play(one_of("sigh-", 4), 0.3f * ear.boost * gain, 0.92f + 0.16f * chance(), pan);
        ear.lifted = 0;
    }
    ear.throttle = throttle;
    ear.lifted += float(kTick);
    if (throttle < 0.2f && ear.lifted > 0.1f && ear.lifted < 1.1f && rpm > 0.5f && chance() < 0.14f)
        play(one_of("bang-", chance() < 0.8f ? 4 : 7), (0.3f + 0.45f * chance()) * gain, 0.85f + 0.3f * chance(), pan);
    if (now.gear != 0) {
        play("gear", 0.25f * gain, 0.95f + 0.1f * chance(), pan);
        if (now.gear > 0 && chance() < 0.6f) play(one_of("bang-", 4), 0.45f * gain, 0.9f + 0.2f * chance(), pan);
    }

    const auto add = [&](Loop loop, float left, float right, float pitch) {
        // Two cars on the same ground share its sound. The louder one leads.
        Level& level = scene.loops[loop];
        const float before = level.left + level.right, more = (left + right) * gain;
        if (more <= 0) return;
        level.left += left * gain * std::min(1.0f, 1 - pan), level.right += right * gain * std::min(1.0f, 1 + pan);
        level.pitch = (level.pitch * before + pitch * more) / (before + more);
    };
    // Each wheel rolls and slides on what is below it.
    const float rolling = smooth(speed * 1.8f), slide = float(race.own(number).skid) / 100, wet = race.wet();
    for (int i = 0; i < kCorners; ++i) {
        const Wheel& wheel = m.wheel[i];
        if (m.grounded <= 0 || !wheel.over_ground) continue;
        const RoadKind& road = race.course().kind(wheel.road);
        const float near = 0.25f, far = 0.12f, pitch = 0.7f + 0.55f * speed;
        const bool on_left = i == kFrontLeft || i == kRearLeft;
        const float left = rolling * (on_left ? near : far), right = rolling * (on_left ? far : near);
        const float fast = smooth(speed * 2 - 0.6f);
        const auto gravel = [&](float share) {
            add(kGravel, left * (1 - fast) * share, right * (1 - fast) * share, pitch);
            add(kGravelFast, left * fast * share, right * fast * share, pitch);
        };
        switch (road.ground()) {
            case Ground::Asphalt: add(kAsphalt, left * 0.9f, right * 0.9f, pitch); break;
            case Ground::Dirt: add(kDirt, left * 0.8f, right * 0.8f, pitch * 0.9f); break;
            case Ground::Stone: add(kStone, left, right, pitch); break;
            case Ground::Wood: add(kWood, left * 1.2f, right * 1.2f, pitch); break;
            case Ground::Grass: add(kGrass, left * 1.1f, right * 1.1f, pitch); break;
            case Ground::Gravel: gravel(1); break;
            case Ground::Sand:
                add(kSand, left * 0.8f, right * 0.8f, pitch);
                gravel(0.4f);
                break;
            case Ground::Snow: add(kSnow, left * 1.2f, right * 1.2f, pitch); break;
        }
        if (wet > 0) add(kWet, 1.4f * left * wet * fast, 1.4f * right * wet * fast, 0.75f + 0.45f * speed);
        if (slide <= 0 || is_front(i)) continue;
        // On water tyres hardly scream.
        const float loud = slide * smooth(speed * 3) * 0.5f, force = loud * (road.hard() ? 1 - 0.75f * wet : 1);
        if (wet > 0) add(kWet, 0.5f * loud * wet, 0.5f * loud * wet, 1);
        switch (road.skid_sound) {
            case 0: break;
            case 1: add(kSqueal, force, force, 0.86f + 0.2f * slide + 0.12f * speed); break;
            case 2:
                add(kSqueal, force * 0.4f, force * 0.4f, 0.8f + 0.2f * slide);
                add(kSlide, force * 0.5f, force * 0.5f, 0.8f + 0.3f * speed);
                break;
            default: add(kSlide, force * 1.2f, force * 1.2f, 0.85f + 0.3f * speed);
        }
    }
    if (car.at_wall && m.speed > 4) {
        const float force = 0.35f + 0.65f * smooth(speed * 2);
        add(kScrape, force, force, 0.75f + 0.5f * speed);
    }
    add(kWind, 0.8f * speed * speed, 0.8f * speed * speed, 0.7f + 0.5f * speed);

    // Blows, landings, stones against the floor.
    ear.silent -= kTick;
    if (const float blow = std::max(now.hit, now.bump); blow > 500 && ear.silent <= 0) {
        const float force = smooth((blow - 300) / 11000);
        const int which = force < 0.12f ? 1 + int(chance() * 1.99f) : force < 0.5f ? 3 + int(chance() * 1.99f) : 5 + int(chance() * 2.99f);
        play("hit-" + std::to_string(which), (0.25f + 0.9f * force) * gain, 0.92f + 0.16f * chance(), pan);
        ear.silent = 0.18;
    }
    if (now.landed > 0) {
        const float force = smooth(now.landed / 3000);
        play(chance() < 0.5f ? "land-1" : "land-2", (0.3f + 0.7f * force) * gain, 0.85f + 0.2f * chance(), pan);
        const Ground below = race.course().kind(m.wheel[0].road).ground();
        if (below != Ground::Asphalt && below != Ground::Dirt && below != Ground::Wood) play(chance() < 0.5f ? "dirt-1" : "dirt-2", (0.15f + 0.45f * force) * gain, 1, pan);
    }
    // The watch. Only who drives alone, or in a race with a list, can beat a record.
    if (alone && (now.record_lap || now.record_total)) play("best");
    else if (now.lap && !now.finished) play("lap", 1, 1, pan);
}

/// Takes the new wishes, if the game is not just writing them.
void Mixer::take_over() {
    const std::unique_lock held(lock_, std::try_to_lock);
    if (!held) return;
    goal_ = wish_;
    if (new_race_) {
        motors_ = wanted_motors_;
        new_race_ = false;
        now_ = goal_;
        for (Voice& v : loops_) v.left = v.right = 0;
        for (Shot& s : shots_) s.sound = nullptr;
    }
    for (const Shot& shot : wanted_) {
        // The one that has been heard longest makes room.
        Shot* place = &shots_[0];
        for (Shot& s : shots_) {
            if (!s.sound) {
                place = &s;
                break;
            }
            if (s.at > place->at) place = &s;
        }
        *place = shot;
    }
    wanted_.clear();
}

void Motor::fit(const std::vector<Turning>& turnings) {
    *this = {};
    turnings_ = std::min(turnings.size(), kMostTurnings);
    std::copy_n(turnings.begin(), turnings_, engine_.begin());
    if (turnings_ == 0) return;
    slowest_ = std::clamp(engine_[0].speed * 0.9f, 1500.0f, 2100.0f);
    fastest_ = std::clamp(engine_[turnings_ - 1].speed * 1.06f, 5000.0f, 8300.0f);
}

void Motor::lead(const Tone& goal, float share) {
    const auto step = [&](float Tone::*part) { step_.*part = (goal.*part - now_.*part) * share; };
    step(&Tone::rpm), step(&Tone::throttle), step(&Tone::level), step(&Tone::pan), step(&Tone::doppler), step(&Tone::dull);
}

float Motor::run(double rate) {
    now_.rpm += step_.rpm, now_.throttle += step_.throttle, now_.level += step_.level;
    now_.pan += step_.pan, now_.doppler += step_.doppler, now_.dull += step_.dull;
    const double turns = slowest_ + (fastest_ - slowest_) * now_.rpm;
    cycle_ += turns * now_.doppler * (1 + 0.012f * unsteady_) / 120 / rate;
    if (cycle_ >= 1) {
        cycle_ -= std::floor(cycle_);
        next_cycle();
    }
    const float open = (0.05f + 0.75f * now_.throttle * now_.throttle + 0.12f * now_.rpm) * (1 - now_.dull);
    soft_[0] += (sample(turns) - soft_[0]) * open;
    soft_[1] += (soft_[0] - soft_[1]) * std::min(open * 1.6f, 1.0f);
    return kLasting * soft_[1] * now_.level * (0.55f + 0.5f * now_.throttle + 0.3f * now_.rpm);
}

void Motor::next_cycle() {
    const auto roll = [this] { return (dice_ = dice_ * 1664525u + 1013904223u) >> 8 & 0xffff; };
    for (size_t i = 0; i < turnings_; ++i) {
        const Turning& t = engine_[i];
        Needle& needle = needles_[i];
        const int next = needle.now + 1;
        needle.before = -1;
        needle.now = next;
        if (!t.gap[next] && roll() > 0x1800) continue;
        needle.before = next;
        do needle.now = int(roll() * uint32_t(t.cycles) >> 16);
        while (t.gap[needle.now]);
    }
    // No engine turns quite evenly.
    unsteady_ += (float(roll()) / 65536.0f - 0.5f - unsteady_) * 0.25f;
}

/// The two speeds that were recorded next to this one, side by side.
float Motor::sample(double turns_per_minute) const {
    size_t high = 0;
    while (high + 1 < turnings_ && engine_[high].speed < turns_per_minute) ++high;
    const size_t low = high > 0 ? high - 1 : 0;
    const float gap = engine_[high].speed - engine_[low].speed;
    const float upper = gap > 0 ? std::clamp((float(turns_per_minute) - engine_[low].speed) / gap, 0.0f, 1.0f) : 1;
    const auto one = [&](size_t i) {
        const Turning& t = engine_[i];
        const auto at = [&](int cycle) {
            const double place = (cycle + cycle_) * t.size;
            const size_t n = size_t(place);
            const float a = t.data[n], b = n + 1 < size_t(t.cycles) * size_t(t.size) ? t.data[n + 1] : a;
            return a + float(place - double(n)) * (b - a);
        };
        const Needle& needle = needles_[i];
        const float now = at(needle.now);
        if (needle.before < 0 || cycle_ >= kPlace) return now;
        const float share = smooth(float(cycle_) / kPlace);
        return now * share + at(needle.before) * (1 - share);
    };
    float sum = 0;
    if (upper < 1) sum += one(low) * std::sqrt(1 - upper);
    if (upper > 0) sum += one(high) * std::sqrt(upper);
    return sum;
}

void Mixer::room(float in, float& left, float& right) {
    float out[4], sum = 0;
    for (size_t i = 0; i < 4; ++i) {
        out[i] = echoes_[i].line[echoes_[i].at];
        sum += out[i];
    }
    for (size_t i = 0; i < 4; ++i) {
        Echo& e = echoes_[i];
        const float back = (out[i] - sum * 0.5f) * 0.86f;
        e.dull += (back - e.dull) * 0.45f;
        e.line[e.at] = in + e.dull + 1e-20f;
        e.at = e.at + 1 < e.line.size() ? e.at + 1 : 0;
    }
    left += out[0] + out[2];
    right += out[1] + out[3];
}

void Mixer::render(float* left, float* right, int frames) {
    const double resample = kSourceRate / rate_;
    const float lazy = 1 - std::exp(-float(kBlock / rate_ / 0.03));
    for (int begin = 0; begin < frames; begin += kBlock) {
        take_over();
        const int count = std::min(kBlock, frames - begin);
        const float level = goal_.paused ? 0 : goal_.volume, volume_step = (level - now_.volume) * lazy / kBlock;
        const auto step_to = [&](float from, float to) { return (to - from) * lazy / kBlock; };
        const float room_step = step_to(now_.room, goal_.room), doppler_step = step_to(now_.doppler, goal_.doppler);
        for (size_t n = 0; n < kMostCars; ++n) motors_[n].lead(goal_.engines[n], lazy / kBlock);
        std::array<Level, kLoops> step;
        for (size_t i = 0; i < kLoops; ++i)
            step[i] = {step_to(loops_[i].left, goal_.loops[i].left), step_to(loops_[i].right, goal_.loops[i].right),
                       step_to(loops_[i].pitch, goal_.loops[i].pitch)};

        for (int i = begin; i < begin + count; ++i) {
            now_.room += room_step, now_.doppler += doppler_step, now_.volume += volume_step;
            float l = 0, r = 0;
            const auto shots = [&](bool page) {
                for (Shot& shot : shots_) {
                    if (!shot.sound || shot.page != page) continue;
                    const float s = sample_at(shot.sound->samples, shot.at);
                    l += s * shot.left, r += s * shot.right;
                    shot.at += shot.pitch * resample;
                    if (shot.at >= double(shot.sound->samples.size() - 1)) shot.sound = nullptr;
                }
            };
            shots(true);
            if (now_.volume < 1e-4f && level == 0) {      // a break: the race stands still
                left[i] = soften(l * goal_.volume), right[i] = soften(r * goal_.volume);
                continue;
            }
            const float page_left = l * goal_.volume, page_right = r * goal_.volume;
            l = r = 0;

            const float engine = motors_[0].silent() ? 0 : motors_[0].run(rate_);
            // Close echoes give it width.
            near_[near_at_] = engine;
            const auto back = [&](double ms) {
                const size_t late = size_t(ms * rate_ / 1000);
                return near_[(near_at_ + near_.size() - late) % near_.size()];
            };
            l += (engine + 0.22f * back(11.3) + 0.14f * back(27.1)) * std::min(1.0f, 1 - motors_[0].pan());
            r += (engine + 0.22f * back(15.7) + 0.14f * back(34.9)) * std::min(1.0f, 1 + motors_[0].pan());
            near_at_ = near_at_ + 1 < near_.size() ? near_at_ + 1 : 0;

            for (size_t n = 0; n < kLoops; ++n) {
                Voice& v = loops_[n];
                v.left += step[n].left, v.right += step[n].right, v.pitch += step[n].pitch;
                if (!v.sound || v.left + v.right < 1e-4f) continue;
                const float s = kLasting * sample_at(v.sound->samples, v.at);
                l += s * v.left, r += s * v.right;
                v.at += v.pitch * (n < kRainLeft ? now_.doppler : 1) * resample;
                const double size = double(v.sound->samples.size());
                while (v.at >= size) v.at -= size;
            }
            shots(false);
            for (size_t n = 1; n < kMostCars; ++n) {
                if (motors_[n].silent()) continue;
                const float other = motors_[n].run(rate_), side = motors_[n].pan();
                l += other * std::min(1.0f, 1 - side), r += other * std::min(1.0f, 1 + side);
            }
            if (now_.room > 1e-3f) {
                float wet_left = 0, wet_right = 0;
                room((l + r) * 0.5f * now_.room, wet_left, wet_right);
                l += wet_left * 0.3f, r += wet_right * 0.3f;
            }
            left[i] = soften(page_left + l * now_.volume);
            right[i] = soften(page_right + r * now_.volume);
        }
    }
}

}  // namespace rally
