// SPDX-License-Identifier: GPL-3.0-or-later
#include "race.hpp"

#include "scene.hpp"

namespace rally {

namespace {
constexpr double kFastWheel = 0.29;      // of the top speed: from here on a wheel is a blur
constexpr double kSlipping = 0.93;       // traction below which dust flies and tyres scream
constexpr size_t kMostPuffs = 8, kMostSparks = 30;
constexpr int kTunnelRoad = 11;
}  // namespace

Race::Race(const Course& course, const Garage& garage, int model, const Options& options, const Records& records,
           const Ghost* ghost)
    : course_(course),
      garage_(garage),
      model_(model),
      options_(options),
      data_(prepare(garage.models[size_t(model)], options.setup, garage.rules, course, false, options.automatic)),
      camera_(options.view),
      records_(records),
      ghost_(ghost && !ghost->poses.empty() ? ghost : nullptr) {
    car_.data = &data_;
    const Step step(course_, kMovement, kTick);
    // A race against the clock starts on the right: the ghost has the left side.
    place_on_grid(car_, step, options.laps > 0 ? 1 : 0, 0);
    distance_ = car_.progress.distance;
    show(step);
    camera_.follow(car_, step);
}

int Race::random() {
    seed_ = seed_ * 0x41c64e6d + 0x3039;
    return int(seed_ >> 16 & 0x7fff);
}

void Race::look(View view) {
    if (finished_) return;     // the cameras beside the course have taken over
    options_.view = view;
    camera_.look(view);
}

int Race::lap() const {
    const int now = std::max(car_.progress.laps, 0) + 1;
    return options_.laps > 0 ? std::min(now, options_.laps) : now;
}

const Pose* Race::ghost() const {
    if (!ghost_) return nullptr;
    const size_t now = size_t(clock_ / kTick + 0.5);
    return now > 0 && now <= ghost_->poses.size() ? &ghost_->poses[now - 1] : nullptr;
}

Ghost Race::take_drive() {
    drive_.model = model_;
    drive_.total = times_.total;
    return std::move(drive_);
}

void Race::step(const Controls& controls) {
    happened_ = {};
    controls_ = controls;
    const int second = int(clock_);
    clock_ += kTick;
    if (!started_ && clock_ > kCountdown) started_ = happened_.started = true;
    happened_.countdown = clock_ < kCountdown + 1 && int(clock_) != second;

    Step step(course_, kMovement, kTick);
    step.started = started_;
    step.damages = options_.damages;
    move(step);
    measure(step);
    show(step);
    camera_.follow(car_, step);
    if (!finished_) drive_.poses.push_back(pose_);
}

void Race::move(const Step& step) {
    Events events;
    const float falling = car_.now.wheel[0].fall;
    move_on_tyres(car_, step);
    keep_on_road(car_, step, events);
    stand_on_ground(car_, step);
    settle_body(car_, step, events);
    if (events.landed > 0) happened_.landed = std::max(-falling, 0.0f);
    if (events.hit > 0) {
        happened_.hit = events.hit;
        throw_sparks(events, step);
    }
    car_.shaken = std::max(float(car_.shaken - step.clock), 0.0f);
}

/// The clocks, the engine, and where the car is on its way. Then the driver decides.
void Race::measure(const Step& step) {
    Progress& p = car_.progress;
    if (started_ && !finished_) {
        times_.total += step.clock;
        times_.lap += step.clock;
    }
    const int gear = car_.gear;
    run_engine(car_, step, finished_ ? 0 : controls_.shift);
    if (car_.gear != gear && gear > 0) happened_.gear = car_.gear > gear ? 1 : -1;
    use_pedals(car_, controls_);

    const int rounds = measure_progress(car_, step);
    p.lap += rounds;
    // The line is crossed somewhere between two steps.
    const double way = p.distance - distance_, beyond = p.distance - course_.line().length() * p.lap;
    const double late = rounds > 0 && way > 0 ? std::clamp(beyond / way, 0.0, 1.0) * step.clock : 0;
    distance_ = p.distance;
    const bool lap = p.lap > p.laps && !finished_;
    if (lap) times_.lap -= late;

    const int size = course_.line().size(), sector = int((double(size) * p.lap + p.line) * kSectors / size);
    if (sector != p.sector) {
        const int before = p.sector;
        p.sector = sector;
        if (sector > p.sectors) {
            p.sectors = sector;
            if (!finished_) new_sector(before);
        }
    }
    p.laps = std::max(p.laps, p.lap);
    if (lap) new_lap(late);

    if (finished_) {
        // Over the line the computer takes the wheel, and stops.
        Car* alone[] = {&car_};
        drive_by_computer(car_, 0, alone, step, clock_, true);
        if (coast_ > 0) {
            coast_ -= step.clock;
        } else {
            car_.brake = 1;
            car_.throttle = 0;
        }
    } else if (options_.demo) {
        Car* alone[] = {&car_};
        drive_by_computer(car_, 0, alone, step, clock_, false);
    } else {
        turn_wheel(car_, controls_);
    }
    steer(car_, step);

    // The co-driver looks at the next bend that he knows of.
    const auto& notes = course_.notes();
    const Note& next = notes[note_];
    if (std::hypot(car_.now.place.x - next.x, car_.now.place.z - next.z) < 8000) {
        happened_.note = next.turn;
        note_ = (note_ + 1) % notes.size();
    }
}

void Race::new_sector(int before) {
    const int done = (before % kSectors + kSectors) % kSectors;
    times_.sectors[size_t(done)] = times_.lap;
    happened_.sector = done;
    const size_t all = drive_.sectors.size();
    drive_.sectors.push_back(times_.total);
    if (options_.laps == 0) {
        if (records_.sectors[size_t(done)] < kNoTime) happened_.gap = times_.lap - records_.sectors[size_t(done)];
    } else if (ghost_ && all < ghost_->sectors.size()) {
        happened_.gap = times_.total - ghost_->sectors[all];
    }
}

/// `late`: seconds since the line was crossed.
void Race::new_lap(double late) {
    happened_.lap = true;
    times_.laps.push_back(times_.lap);
    if (times_.lap < times_.best_lap) {
        times_.best_lap = times_.lap;
        happened_.best_lap = true;
        if (times_.lap < records_.lap) {
            records_.lap = times_.lap;
            records_.sectors = times_.sectors;
            happened_.record_lap = true;
        }
    }
    if (options_.laps > 0 && car_.progress.laps >= options_.laps) {
        finished_ = happened_.finished = true;
        finished_at_ = clock_;
        times_.total -= late;
        coast_ = ghost_ && times_.total < ghost_->total ? 0.2 : 0;
        if (times_.total < records_.total) {
            records_.total = times_.total;
            happened_.record_total = true;
        }
        camera_.look(View::Beside);
    } else {
        times_.lap = late;
        times_.sectors = {};
    }
}

/// What can be seen of the car.
void Race::show(const Step& step) {
    const Motion& m = car_.now;
    const double top = data_.top_speed;
    in_tunnel_ = m.wheel[kFrontRight].road == kTunnelRoad;
    pose_.place = m.place;
    pose_.pitch = m.pitch, pose_.heading = m.heading, pose_.roll = m.roll;
    pose_.lean_pitch = car_.lean_pitch, pose_.lean_roll = car_.lean_roll, pose_.lift = m.spring;
    pose_.ground = m.ground;
    pose_.slope = float(std::atan((m.wheel[kFrontRight].ground - m.wheel[kRearRight].ground) / data_.length));
    pose_.tilt = float(std::atan((m.wheel[kFrontLeft].ground - m.wheel[kFrontRight].ground) / data_.width));
    step.smooth.follow_angle(pose_.steer, kPi / (4 * data_.max_steer) * car_.steer, 80);

    // A driven wheel turns with the engine, the others with the road.
    const double road = std::cos(car_.drift) * m.speed / top, engine = m.drive_speed / top;
    const double front = data_.drive[kFrontRight] < 0.2f ? road : engine;
    const double rear = data_.drive[kRearRight] < 0.2f ? road : engine;
    for (int i = 0; i < kCorners; ++i) {
        pose_.spin[size_t(i)] = float(-kPi * (is_front(i) ? front : rear));
        pose_.turn[size_t(i)] = float(std::remainder(pose_.turn[size_t(i)] + pose_.spin[size_t(i)], 2 * kPi));
        pose_.bump[size_t(i)] = m.wheel[size_t(i)].bump;
    }
    pose_.state = 0;
    if (std::abs(front) > kFastWheel) pose_.state |= kFrontBlurred;
    if (std::abs(rear) > kFastWheel) pose_.state |= kRearBlurred;
    if (car_.brake + car_.turn_brake != 0) pose_.state |= kBraking;
    if (in_tunnel_) pose_.state |= kInTunnel;
    static constexpr uint32_t kTorn[kSides] = {kTornRight, kTornFront, kTornLeft, kTornBack};
    for (int i = 0; i < kSides; ++i)
        if (car_.damage.torn[size_t(i)]) pose_.state |= kTorn[i];

    pose_.way = float(car_.progress.distance / course_.line().length());

    // The paint reflects the world going by, as the camera sees it.
    const Vec3 way = m.place - car_.before.place;
    const Turned eye = turned(camera_.pose().pitch, camera_.pose().heading, camera_.pose().roll);
    const double much = (in_tunnel_ ? 0.03 : 0.002) / 256;
    const auto scroll = [&](float& at, size_t axis) {
        at += float((way.x * eye[axis] + way.y * eye[3 + axis] + way.z * eye[6 + axis]) * much);
        at -= std::floor(at);
    };
    scroll(pose_.scroll_x, 0);
    scroll(pose_.scroll_z, 2);

    raise_dust(step);
    for (Spark& s : sparks_) {
        s.left -= step.clock;
        s.place = s.place + s.speed * step.time;
        s.speed.y -= float(2 * 9.81 * kMetre * step.time);
        s.angles = s.angles + Vec3{float(s.speed.x * -8e-4), float(s.speed.y * -4e-4), float(s.speed.z * -1.5e-4)} * step.time;
    }
    std::erase_if(sparks_, [](const Spark& s) { return s.left <= 0; });
}

void Race::raise_dust(const Step& step) {
    for (Puff& p : puffs_) p.age += step.time * 1.5;
    std::erase_if(puffs_, [](const Puff& p) { return p.age >= 1; });
    const Motion& m = car_.now;
    const bool slipping = car_.traction < kSlipping;
    skid_ = m.grounded > 0 && slipping ? int(std::min((kSlipping - car_.traction) * 10, 1.0) * 100) : 0;
    if (m.grounded <= 0) return;
    if (dust_ < 0.05) {
        dust_ += step.clock;
        return;
    }
    dust_ = 0;
    for (int rear : {kRearLeft, kRearRight}) {
        const RoadKind& road = course_.kind(m.wheel[size_t(rear - 1)].road);
        if (!slipping && !((road.dust & 4) && m.speed > 20)) continue;
        const int kind = road.dust & 3;
        if (kind != 1 && kind != 2) continue;
        if (std::count_if(puffs_.begin(), puffs_.end(), [&](const Puff& p) { return p.kind == kind; }) >= long(kMostPuffs))
            continue;
        const int scatter = (random() & 2 * road.dust_spread) - road.dust_spread;
        const float x = float((int(m.place.x) & 7) * scatter), z = float((int(m.place.z) & 7) * scatter);
        Puff puff;
        puff.number = ++made_;
        puff.kind = kind;
        puff.with_car = camera_.view() == View::Behind;
        const Vec3 wheel = puff.with_car ? garage_.models[size_t(model_)].hub[rear] : m.corner[size_t(rear)];
        puff.place = {wheel.x + x, puff.with_car ? 0 : m.wheel[size_t(rear)].height, wheel.z + z};
        puffs_.push_back(puff);
    }
}

Vec3 Race::place_of(const Puff& puff) const {
    if (!puff.with_car) return puff.place;
    const Motion& m = car_.now;
    const double ch = std::cos(m.heading), sh = std::sin(m.heading), x = puff.place.x, z = puff.place.z;
    return m.place + Vec3{float(x * ch - z * sh), float(std::sin(m.pitch) * z), float(z * ch + x * sh)};
}

void Race::throw_sparks(const Events& events, const Step&) {
    const int count = std::min(int(events.hit * kUnitsPerSecondToKmh * 30 / 60), int(kMostSparks));
    for (int i = 0; i < count && sparks_.size() < kMostSparks; ++i) {
        const auto scatter = [&](int range) { return float(random() % range - range / 2); };
        Spark s;
        s.number = ++made_;
        s.place = events.hit_place + Vec3{0, 100, 0};
        s.speed = {events.hit_speed.x * 0.9f + scatter(3000), float(random() % 2000 + 1000),
                   events.hit_speed.z * 0.9f + scatter(3000)};
        s.angles = {float(random() % 500 * 2 * kPi / 500), float(random() % 500 * 2 * kPi / 500),
                    float(random() % 500 * 2 * kPi / 500)};
        s.left = 2;
        sparks_.push_back(s);
    }
}

}  // namespace rally
