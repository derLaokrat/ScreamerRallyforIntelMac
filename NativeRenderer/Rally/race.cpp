// SPDX-License-Identifier: GPL-3.0-only
#include "race.hpp"

#include "contact.hpp"
#include "scene.hpp"

namespace rally {

namespace {
constexpr double kFastWheel = 0.29;      // of the top speed: from here on a wheel is a blur
constexpr double kSlipping = 0.93;       // traction below which dust flies and tyres scream
constexpr size_t kMostPuffs = 8, kMostSparks = 30;
constexpr int kTunnelRoad = 11;
constexpr double kShortest = 0.005;      // seconds of a step that are still worth driving
}  // namespace

Race::Race(const Course& course, const Garage& garage, const Options& options, const Records& records, const Ghost* ghost)
    : course_(course),
      garage_(garage),
      options_(options),
      players_(options.players.size()),
      records_(records),
      ghost_(ghost && !ghost->poses.empty() ? ghost : nullptr) {
    // Afterwards nobody moves any more: the cars know where their data are.
    racers_.reserve(options.players.size() + options.opponents.size());
    for (const Driver& driver : options.players) enter(driver, false);
    for (const int model : options.opponents) enter({model, "CP" + std::to_string(racers_.size() + 1 - players_.size()), true, {}}, true);
    const Step step(course_, kMovement, kTick);
    for (size_t n = 0; n < racers_.size(); ++n) {
        Racer& racer = racers_[n];
        racer.car.data = &racer.data;
        cars_.push_back(&racer.car);
        // The players start last. Alone, a race against the clock starts on the right: the ghost has the left side.
        const int row = int(racers_.size() - 1 - n);
        place_on_grid(racer.car, step, racers_.size() > 1 ? row : options.laps > 0 ? 1 : 0, row);
        racer.distance = racer.car.progress.distance;
        show(racer, step);
    }
    take_places(cars_);
    for (size_t n = 0; n < players_.size(); ++n) {
        players_[n].camera.look(options.view);
        players_[n].camera.follow(racers_[n].car, step);
    }
}

void Race::enter(const Driver& driver, bool computer) {
    Racer& racer = racers_.emplace_back();
    racer.model = driver.model;
    racer.name = driver.name;
    racer.data = prepare(garage_.models[size_t(driver.model)], driver.setup, garage_.rules, course_, computer, driver.automatic);
    racer.car.computer = computer;
}

Player* Race::player_of(const Racer& racer) {
    const size_t number = size_t(&racer - racers_.data());
    return number < players_.size() ? &players_[number] : nullptr;
}

int Race::random() {
    seed_ = seed_ * 0x41c64e6d + 0x3039;
    return int(seed_ >> 16 & 0x7fff);
}

void Race::look(View view) {
    options_.view = view;
    for (size_t n = 0; n < players_.size(); ++n)
        if (!finished(n)) players_[n].camera.look(view);     // then the cameras beside the course take over
}

int Race::lap(size_t player) const {
    const int now = std::max(car(player).progress.laps, 0) + 1;
    return options_.laps > 0 ? std::min(now, options_.laps) : now;
}

const Pose* Race::ghost() const {
    if (!ghost_) return nullptr;
    const size_t now = size_t(clock_ / kTick + 0.5);
    return now > 0 && now <= ghost_->poses.size() ? &ghost_->poses[now - 1] : nullptr;
}

std::optional<double> Race::lead() const {
    if (players_.size() < 2 || !started_) return std::nullopt;
    const bool first = racers_[0].car.progress.distance >= racers_[1].car.progress.distance;
    const std::vector<double>& way = players_[first ? 0 : 1].way;
    const double there = racers_[first ? 1 : 0].car.progress.distance;
    const auto after = std::upper_bound(way.begin(), way.end(), there);
    if (after == way.begin() || after == way.end()) return std::nullopt;      // side by side, or before the line
    const double before = *(after - 1), share = (there - before) / (*after - before);
    return (double(way.end() - after) - share) * kTick;
}

Ghost Race::take_drive() {
    drive_.model = own().model;
    drive_.total = own().times.total;
    return std::move(drive_);
}

void Race::step(const Controls& first, const Controls& second) {
    for (Player& player : players_) {
        player.happened = {};
        player.controls = &player == players_.data() ? first : second;
    }
    const int before = int(clock_);
    clock_ += kTick;
    beat_ += float(kTick);
    take_places(cars_);
    hold_back(cars_, garage_.rules.pace[size_t(options_.level)], beat_);
    const bool start = !started_ && beat_ > kCountdown;
    if (start) started_ = true;
    for (Player& player : players_) {
        player.happened.started = start;
        player.happened.countdown = clock_ < kCountdown + 1 && int(clock_) != before;
    }

    Step step(course_, kMovement, kTick);
    step.started = started_;
    step.damages = options_.damages;
    step.damage_factor = garage_.rules.damage[size_t(options_.level)];
    for (Car* car : cars_) car->thrown = false;
    for (Racer& racer : racers_) move(racer, step);
    if (racers_.size() > 1) meet(step);
    for (Racer& racer : racers_) measure(racer, step);
    for (Racer& racer : racers_) show(racer, step);
    fly(step);
    for (size_t n = 0; n < players_.size(); ++n) {
        Player& player = players_[n];
        listen(n);
        player.camera.follow(racers_[n].car, step);
        const double way = racers_[n].car.progress.distance;
        if (players_.size() > 1) player.way.push_back(player.way.empty() ? way : std::max(player.way.back(), way));
    }
    if (!finished()) drive_.poses.push_back(pose());
}

void Race::move(Racer& racer, const Step& step) {
    Events events;
    Car& car = racer.car;
    const float falling = car.now.wheel[0].fall;
    move_on_tyres(car, step);
    keep_on_road(car, step, events);
    stand_on_ground(car, step);
    settle_body(car, step, events);
    if (events.hit > 0) throw_sparks(events.hit, events.hit_place, events.hit_speed);
    Player* player = player_of(racer);
    if (!player) return;
    if (events.landed > 0) player->happened.landed = std::max(-falling, 0.0f);
    if (events.hit > 0) player->happened.hit = events.hit;
}

/// Two cars that hit each other go back to that moment, and drive the rest of the step from there.
void Race::meet(const Step& step) {
    if (const auto blow = collide(cars_, step)) {
        throw_sparks(blow->force, blow->place, blow->speed);
        for (size_t n = 0; n < players_.size(); ++n)
            if (size_t(blow->one) == n || size_t(blow->other) == n) players_[n].happened.bump = blow->force;
        const float left = float((1 - blow->when) * step.time);
        if (left > kShortest) {
            Step rest(course_, left, step.clock);
            rest.started = step.started, rest.damages = step.damages, rest.damage_factor = step.damage_factor;
            Events events;
            for (Car* car : cars_) keep_on_road(*car, rest, events), stand_on_ground(*car, rest);
            for (Racer& racer : racers_)
                if (racer.car.thrown) move(racer, rest);
        }
    }
    keep_apart(cars_);
}

/// The clocks, the engine, and where a car is on its way. Then its driver decides.
void Race::measure(Racer& racer, const Step& step) {
    Car& car = racer.car;
    Progress& p = car.progress;
    if (started_ && !p.done) {
        racer.times.total += kTick;
        racer.times.lap += kTick;
    }
    car.shaken = std::max(car.shaken - step.clock, 0.0f);
    racer.coast = std::max(racer.coast - step.clock, 0.0f);
    Player* player = player_of(racer);
    const Controls controls = player ? player->controls : Controls{};
    const int gear = car.gear;
    run_engine(car, step, p.done ? 0 : controls.shift);
    if (player && car.gear != gear && gear > 0) player->happened.gear = car.gear > gear ? 1 : -1;
    use_pedals(car, controls);

    const int rounds = measure_progress(car, step);
    p.lap += rounds;
    // The line is crossed somewhere between two steps.
    const double way = p.distance - racer.distance, beyond = p.distance - double(course_.line().length()) * p.lap;
    const double late = rounds > 0 && way > 0 ? std::clamp(beyond / way, 0.0, 1.0) * kTick : 0;
    racer.distance = p.distance;
    const bool lap = p.lap > p.laps && !p.done;
    if (lap) racer.times.lap -= late;

    const int size = course_.line().size(), sector = int(Real(p.line) * kSectors / size);
    if (sector != p.sector) {
        const int before = p.sector;
        p.sector = sector;
        if (sector > p.sectors) {
            p.sectors = sector;
            if (!p.done) new_sector(racer, before);
        }
    }
    p.laps = std::max(p.laps, p.lap);
    if (lap) new_lap(racer, late);
    take_wheel(racer, step);
}

void Race::take_wheel(Racer& racer, const Step& step) {
    Car& car = racer.car;
    const int number = int(&racer - racers_.data());
    const bool careful = options_.opponents.empty();
    if (car.progress.done) {
        // Over the line the computer takes the wheel, and stops.
        drive_by_computer(car, number, cars_, step, beat_, careful);
        if (racer.coast == 0) {
            car.brake = 1;
            car.throttle = 0;
        }
    } else if (car.computer || options_.demo) {
        drive_by_computer(car, number, cars_, step, beat_, careful);
    } else {
        turn_wheel(car, player_of(racer)->controls);
    }
    steer(car, step);
}

/// The co-driver looks at the next bend that he knows of.
void Race::listen(size_t n) {
    Player& player = players_[n];
    const auto& notes = course_.notes();
    const Note& next = notes[player.note];
    const Vec3 at = car(n).now.place;
    if (std::hypot(at.x - next.x, at.z - next.z) < 8000) {
        player.happened.note = next.turn;
        player.note = (player.note + 1) % notes.size();
    }
}

void Race::new_sector(Racer& racer, int before) {
    Times& times = racer.times;
    Player* player = player_of(racer);
    const size_t done = size_t((before % kSectors + kSectors) % kSectors);
    times.sectors[done] = times.lap;
    const size_t sector = size_t(racer.car.progress.sectors);
    if (racer.car.progress.place == 1) {
        if (first_.size() <= sector) first_.resize(sector + 1);
        first_[sector] = times.total;
    } else if (player && racers_.size() > 1 && sector < first_.size()) {
        player->happened.gap = times.total - first_[sector];
    }
    if (!player) return;
    player->happened.sector = int(done);
    if (players_.size() > 1) return;             // the rest is for one alone
    const size_t all = drive_.sectors.size();
    drive_.sectors.push_back(times.total);
    if (options_.laps == 0) {
        if (records_.sectors[done] < kNoTime) player->happened.gap = times.lap - records_.sectors[done];
    } else if (ghost_ && all < ghost_->sectors.size()) {
        player->happened.gap = times.total - ghost_->sectors[all];
    }
}

/// `late`: seconds since the line was crossed.
void Race::new_lap(Racer& racer, double late) {
    Times& times = racer.times;
    Progress& p = racer.car.progress;
    Player* player = player_of(racer);
    if (player) player->happened.lap = true;
    times.laps.push_back(times.lap);
    if (times.lap < times.best_lap) {
        times.best_lap = times.lap;
        if (player) player->happened.best_lap = true;
        if (player && times.lap < records_.lap) {
            records_.lap = times.lap;
            records_.sectors = times.sectors;
            player->happened.record_lap = true;
        }
    }
    if (options_.laps == 0 || p.laps < options_.laps) {
        times.lap = late;
        times.sectors = {};
        return;
    }
    p.done = true;
    times.total -= late;
    // The first ones roll out a little further than those behind them.
    const int behind = racers_.size() > 1 ? int(racers_.size()) - p.place : ghost_ && times.total < ghost_->total;
    racer.coast = float(behind * Real(0.2));
    if (!player) return;
    player->happened.finished = true;
    player->finished_at = clock_;
    if (times.total < records_.total) {
        records_.total = times.total;
        player->happened.record_total = true;
    }
    player->camera.look(View::Beside);
}

/// What can be seen of the car.
void Race::show(Racer& racer, const Step& step) {
    const Car& car = racer.car;
    const Motion& m = car.now;
    Pose& pose = racer.pose;
    const double top = racer.data.top_speed;
    racer.in_tunnel = m.wheel[kFrontRight].road == kTunnelRoad;
    pose.place = m.place;
    pose.pitch = m.pitch, pose.heading = m.heading, pose.roll = m.roll;
    pose.lean_pitch = car.lean_pitch, pose.lean_roll = car.lean_roll, pose.lift = m.spring;
    pose.ground = m.ground;
    pose.slope = float(std::atan((m.wheel[kFrontRight].ground - m.wheel[kRearRight].ground) / racer.data.length));
    pose.tilt = float(std::atan((m.wheel[kFrontLeft].ground - m.wheel[kFrontRight].ground) / racer.data.width));
    step.smooth.follow_angle(pose.steer, kPi / (4 * racer.data.max_steer) * car.steer, 80);

    // A driven wheel turns with the engine, the others with the road.
    const double road = std::cos(car.drift) * m.speed / top, engine = m.drive_speed / top;
    const double front = racer.data.drive[kFrontRight] < 0.2f ? road : engine;
    const double rear = racer.data.drive[kRearRight] < 0.2f ? road : engine;
    for (int i = 0; i < kCorners; ++i) {
        pose.spin[size_t(i)] = float(-kPi * (is_front(i) ? front : rear));
        pose.turn[size_t(i)] = float(std::remainder(pose.turn[size_t(i)] + pose.spin[size_t(i)], 2 * kPi));
        pose.bump[size_t(i)] = m.wheel[size_t(i)].bump;
    }
    pose.state = 0;
    if (std::abs(front) > kFastWheel) pose.state |= kFrontBlurred;
    if (std::abs(rear) > kFastWheel) pose.state |= kRearBlurred;
    if (car.brake + car.turn_brake != 0) pose.state |= kBraking;
    if (racer.in_tunnel) pose.state |= kInTunnel;
    static constexpr uint32_t kTorn[kSides] = {kTornRight, kTornFront, kTornLeft, kTornBack};
    for (int i = 0; i < kSides; ++i)
        if (car.damage.torn[size_t(i)]) pose.state |= kTorn[i];

    pose.way = float(car.progress.distance / course_.line().length());

    // The paint reflects the world going by, as the camera of its driver sees it.
    const Player* player = player_of(racer);
    const CameraPose& camera = (player ? *player : players_.front()).camera.pose();
    const Vec3 way = m.place - car.before.place;
    const Turned eye = turned(camera.pitch, camera.heading, camera.roll);
    const double much = (racer.in_tunnel ? 0.03 : 0.002) / 256;
    const auto scroll = [&](float& at, size_t axis) {
        at += float((way.x * eye[axis] + way.y * eye[3 + axis] + way.z * eye[6 + axis]) * much);
        at -= std::floor(at);
    };
    scroll(pose.scroll_x, 0);
    scroll(pose.scroll_z, 2);

    raise_dust(racer, step);
}

void Race::fly(const Step& step) {
    for (Spark& s : sparks_) {
        s.left -= step.clock;
        s.place = s.place + s.speed * step.time;
        s.speed.y -= float(2 * 9.81 * kMetre * step.time);
        s.angles = s.angles + Vec3{float(s.speed.x * -8e-4), float(s.speed.y * -4e-4), float(s.speed.z * -1.5e-4)} * step.time;
    }
    std::erase_if(sparks_, [](const Spark& s) { return s.left <= 0; });
}

void Race::raise_dust(Racer& racer, const Step& step) {
    std::vector<Puff>& puffs = racer.puffs;
    for (Puff& p : puffs) p.age += step.time * 1.5;
    std::erase_if(puffs, [](const Puff& p) { return p.age >= 1; });
    const Car& car = racer.car;
    const Motion& m = car.now;
    const bool slipping = car.traction < kSlipping;
    racer.skid = m.grounded > 0 && slipping ? int(std::min((kSlipping - car.traction) * 10, 1.0) * 100) : 0;
    if (m.grounded <= 0) return;
    if (racer.dust < 0.05) {
        racer.dust += step.clock;
        return;
    }
    racer.dust = 0;
    for (int rear : {kRearLeft, kRearRight}) {
        const RoadKind& road = course_.kind(m.wheel[size_t(rear - 1)].road);
        if (!slipping && !((road.dust & 4) && m.speed > 20)) continue;
        const int kind = road.dust & 3;
        if (kind != 1 && kind != 2) continue;
        if (std::count_if(puffs.begin(), puffs.end(), [&](const Puff& p) { return p.kind == kind; }) >= long(kMostPuffs))
            continue;
        const int scatter = (random() & 2 * road.dust_spread) - road.dust_spread;
        const float x = float((int(m.place.x) & 7) * scatter), z = float((int(m.place.z) & 7) * scatter);
        Puff puff;
        puff.number = ++made_;
        puff.kind = kind;
        puff.with_car = players_.size() == 1 && player_of(racer) && players_[0].camera.view() == View::Behind;
        const Vec3 wheel = puff.with_car ? garage_.models[size_t(racer.model)].hub[rear] : m.corner[size_t(rear)];
        puff.place = {wheel.x + x, puff.with_car ? 0 : m.wheel[size_t(rear)].height, wheel.z + z};
        puffs.push_back(puff);
    }
}

Vec3 Race::place_of(const Racer& racer, const Puff& puff) const {
    if (!puff.with_car) return puff.place;
    const Motion& m = racer.car.now;
    const double ch = std::cos(m.heading), sh = std::sin(m.heading), x = puff.place.x, z = puff.place.z;
    return m.place + Vec3{float(x * ch - z * sh), float(std::sin(m.pitch) * z), float(z * ch + x * sh)};
}

void Race::throw_sparks(double force, Vec3 place, Vec3 speed) {
    const int count = std::min(int(force / kMetre * 3.6 * 30 / 60), int(kMostSparks));
    for (int i = 0; i < count && sparks_.size() < kMostSparks; ++i) {
        const auto scatter = [&](int range) { return float(random() % range - range / 2); };
        Spark s;
        s.number = ++made_;
        s.place = place + Vec3{0, 100, 0};
        s.speed = {speed.x * 0.9f + scatter(3000), float(random() % 2000 + 1000),
                   speed.z * 0.9f + scatter(3000)};
        s.angles = {float(random() % 500 * 2 * kPi / 500), float(random() % 500 * 2 * kPi / 500),
                    float(random() % 500 * 2 * kPi / 500)};
        s.left = 2;
        sparks_.push_back(s);
    }
}

}  // namespace rally
