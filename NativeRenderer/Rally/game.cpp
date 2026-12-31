// SPDX-License-Identifier: GPL-3.0-only
#include "game.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numeric>
#include <utility>

#include "drive.hpp"
#include "words.hpp"

namespace rally {

namespace {

constexpr double kSpeedShown = 1.513;               // km/h on the instruments: the game likes to exaggerate
constexpr double kTurnStays = 1, kMessageStays = 4, kFirstPage = 4, kReplayRunsOut = 3, kLeadStays = 0.5;     // seconds
constexpr double kRepeatAfter = 0.4, kRepeatEvery = 0.1;
constexpr double kMovingSpeed = 0.33;               // rounds a second of what moves by itself
constexpr int kWonMusic = 6, kMenuMusic = 3, kMusic[] = {3, 7, 5, 8, 2, 4, 9};     // by the numbers of the courses
constexpr size_t kGrid = 6;
constexpr int kHall = 6;                            // the stadium. Its lamps are always on
constexpr const char* kViews[] = {"", "External", "In-car", "Back", "Bonnet", "", "Near"};
constexpr const char* kEngines[] = {"motrail", "skendell", "kino", "sonell", "shield"};
const std::vector<std::string> kUpDown{"up", "down"}, kLeftRight{"left", "right"}, kEnter{"enter"};

/// The ear tells soft steps apart better than loud ones, so the gain grows with the square.
float loudness(int step) { return float(step * step) / float(Saved::kLoudest * Saved::kLoudest); }

double driven(double seconds) { return seconds > 0 && seconds < 3599 ? seconds : 0; }

std::optional<Key> menu_key(std::string_view name) {
    static const std::map<std::string, Key, std::less<>> keys{
        {"up", Key::Up}, {"down", Key::Down}, {"left", Key::Left}, {"right", Key::Right}, {"enter", Key::Enter},
        {"space", Key::Enter}, {"escape", Key::Escape}, {"backspace", Key::Backspace}};
    const auto found = keys.find(name);
    if (found != keys.end()) return found->second;
    return name.size() == 1 && std::isalpha(static_cast<unsigned char>(name[0])) ? std::optional(Key::Letter) : std::nullopt;
}

}  // namespace

Game::Game(const Files& files, double sound_rate)
    : files_(files),
      guests_(guests_in(files.library)),
      saved_([&] {
          Saved s(int(guests_.size()));
          s.load(files.saved);
          return s;
      }()),
      menus_(saved_, guests_),
      garage_(Garage::load(files.library + "/cars/cars.rally")),
      sounds_(Sounds::load(files.sounds)),
      mixer_(sounds_, sound_rate) {
    mixer_.volume(loudness(saved_.volume(Saved::Sounds)));
}

Game::~Game() { leave(); }

/// Something has been chosen, or driven. It may have been the volume.
void Game::save() {
    mixer_.volume(loudness(saved_.volume(Saved::Sounds)));
    saved_.save(files_.saved);
}

int Game::like(int track) const { return track < int(kTrackList.size()) ? track : guests_[size_t(track) - kTrackList.size()].like; }

std::string Game::course_name(int track) const {
    if (track >= int(kTrackList.size())) return guests_[size_t(track) - kTrackList.size()].name;
    const auto found = std::find_if(kTrackList.begin(), kTrackList.end(), [&](const TrackInfo& t) { return t.number == track; });
    return found == kTrackList.end() ? "" : found->name;
}

/// The one over the usual distance knows the best lap as well. Those over other distances are only there for their ghosts.
std::string Game::drive_file(int track, int laps) const {
    return files_.drives + "/course-" + std::to_string(track) + (laps == kUsualLaps ? "" : "-laps-" + std::to_string(laps)) + ".drive";
}

float Game::music_volume() const { return loudness(saved_.volume(Saved::Music)); }

int Game::music() const {
    if (saved_.volume(Saved::Music) == 0) return 0;
    if (menus_.won()) return kWonMusic;
    return race_ && phase_ != Phase::Loading ? kMusic[like(course_number_)] : kMenuMusic;
}

// ---- keys -------------------------------------------------------------------
void Game::key(std::string_view name, bool down) {
    const std::string known(name);
    if (!down) {
        held_.erase(known);
        repeated_.reset();
        return;
    }
    if (!held_.insert(known).second) return;
    if (phase_ == Phase::Replay && (name == "escape" || name == "enter")) return end_replay();
    if (phase_ == Phase::Driving || phase_ == Phase::Loading || phase_ == Phase::Replay) {
        if (name == "escape" && phase_ == Phase::Driving) {
            phase_ = Phase::Pause, choice_ = 0;
            mixer_.pause(true);
            fresh_ = true;
        }
        if (name == "f1") look(View::Inside);
        if (name == "f2") look(View::Bonnet);
        if (name == "f3") look(View::Near);
        if (name == "f4") look(View::Behind);
        if (name == "f9") look(View::Beside);
        if (name == "m") mirror_ = !mirror_;
        if (name == "rshift" || name == "lshift") shift_[0] = 1;
        if (name == "ctrl" || name == "alt") shift_[0] = -1;
        if (name == "2") shift_[1] = 1;
        if (name == "1") shift_[1] = -1;
        return;
    }
    const auto key = menu_key(name);
    if (!key) return;
    press(*key, *key == Key::Letter ? char(std::toupper(static_cast<unsigned char>(name[0]))) : '\0');
    if (*key == Key::Up || *key == Key::Down || *key == Key::Left || *key == Key::Right) {
        repeated_ = key;
        repeat_in_ = kRepeatAfter;
    }
}

void Game::let_go() {
    if (phase_ == Phase::Driving && race_->started()) key("escape", true);
    held_.clear();
    repeated_.reset();
    shift_ = {};
}

void Game::point(int item) {
    if (phase_ == Phase::Pages) menus_.point(item), follow({});
    else if ((phase_ == Phase::Pause || phase_ == Phase::Result) && item >= 0) choose(item - choice_);
    fresh_ = true;
}

void Game::click(int item) {
    fresh_ = true;
    if (phase_ == Phase::Pages) {
        menus_.seed(uint32_t(time_ * 1000));
        follow(menus_.click(item));
        return;
    }
    point(item);
    press(Key::Enter);
}

void Game::look(View view) {
    if (replay_) return replay_->look(view);
    view_ = view;
    if (race_) race_->look(view);
}

void Game::press(Key key, char letter) {
    fresh_ = true;
    if (phase_ == Phase::Pause) return press_pause(key);
    if (phase_ == Phase::Finish || phase_ == Phase::Result) return press_result(key);
    menus_.seed(uint32_t(time_ * 1000));
    follow(menus_.press(key, letter));
}

/// What comes of a key or a click on the pages.
void Game::follow(const Wish& wish) {
    if (const char* sound = menus_.sound()) mixer_.click(sound);
    if (menus_.changed()) save();
    if (wish.kind == Wish::Quit) farewell_ = true;
    if (wish.kind == Wish::Race) begin(wish.laps);
}

std::vector<Game::Choice> Game::choices() const {
    if (phase_ == Phase::Pause) {
        std::vector<Choice> all{Choice::Resume};
        if (kind_ != Kind::League) all.push_back(Choice::Restart);             // there is no second try
        if (course_number_ != kHall) all.push_back(Choice::Weather);
        all.insert(all.end(), {Choice::Music, Choice::Sounds, Choice::Exit});
        return all;
    }
    if (kind_ == Kind::League) return {Choice::Continue, Choice::Replay};
    if (kind_ == Kind::Arcade) return {Choice::Again, Choice::Replay, Choice::Exit};
    return {Choice::Again, Choice::Exit};
}

std::vector<MenuHud::Row> Game::choice_rows() const {
    static constexpr std::array<const char*, 7> kNames{"Resume", "Restart", "Race again", "Continue", "Replay", "Exit", "Time and weather"};
    std::vector<MenuHud::Row> rows;
    for (const Choice choice : choices()) {
        if (choice == Choice::Music || choice == Choice::Sounds) rows.push_back(menus_.volume_row(choice == Choice::Music ? Saved::Music : Saved::Sounds));
        else rows.push_back({say(kNames[size_t(choice)]), choice == Choice::Weather ? say(name_of(light_)) : "", false});
    }
    return rows;
}

void Game::choose(int way) {
    const int next = std::clamp(choice_ + way, 0, int(choices().size()) - 1);
    if (next != choice_) mixer_.click("move");
    choice_ = next;
}

void Game::change_light(int way) {
    constexpr int count = int(Light::Count);
    do light_ = Light((int(light_) + way + count) % count);
    while (!has(course_number_, light_));
    if (kind_ != Kind::League) menus_.wish(light_);    // a league goes on as it has drawn its races
    const bool rain = light_ == Light::Rain;
    if (race_->rains() != rain) race_->rain(rain), showers_.push_back(driven_.size());
    mixer_.click("move");
}

Light Game::light() const {
    if (!replay_) return light_;
    return replay_->rains() ? Light::Rain : light_ == Light::Rain ? Light::Day : light_;
}

void Game::press_pause(Key key) {
    if (key == Key::Up || key == Key::Down) return choose(key == Key::Up ? -1 : 1);
    const Choice choice = key == Key::Escape ? Choice::Resume : choices()[size_t(choice_)];
    const int way = key == Key::Left ? -1 : key == Key::Right || key == Key::Enter ? 1 : 0;
    if (way && choice == Choice::Weather) return change_light(way);
    if (way && (choice == Choice::Music || choice == Choice::Sounds)) {
        menus_.turn(choice == Choice::Music ? Saved::Music : Saved::Sounds, way, key == Key::Enter);
        return follow({});
    }
    if (key != Key::Enter && key != Key::Escape) return;
    if (choice == Choice::Resume) {
        mixer_.click("back");
        phase_ = Phase::Driving;
        step_at_ = std::max(step_at_, time_);
        mixer_.pause(false);
    } else if (choice == Choice::Restart) {
        const int laps = laps_;
        mixer_.click("choose");
        leave();
        begin(laps);
    } else {
        end_race();
    }
}

/// The drivers by their places. Who gives up is the last one.
std::vector<int> Game::order(bool given_up) const {
    const auto& racers = race_->racers();
    std::vector<int> all(racers.size());
    std::iota(all.begin(), all.end(), 0);
    std::sort(all.begin(), all.end(), [&](int a, int b) { return racers[size_t(a)].car.progress.place < racers[size_t(b)].car.progress.place; });
    if (given_up) all.erase(std::find(all.begin(), all.end(), 0)), all.push_back(0);
    return all;
}

/// Back to the pages. In a league the points come first.
void Game::end_race() {
    const auto places = order(!race_->finished());
    leave();
    if (menus_.league()) menus_.raced(places), save();
}

void Game::press_result(Key key) {
    if (phase_ == Phase::Finish) {
        if (key == Key::Enter || key == Key::Escape) phase_ = Phase::Result, choice_ = 0;
        return;
    }
    if (key == Key::Left || key == Key::Right) return choose(key == Key::Left ? -1 : 1);
    if (key != Key::Enter && key != Key::Escape) return;
    const Choice choice = key == Key::Enter ? choices()[size_t(choice_)] : Choice::Exit;
    mixer_.click("choose");
    if (choice == Choice::Replay) return replay();
    const int laps = laps_;
    end_race();
    if (choice == Choice::Again) begin(laps);
}

// ---- once more, from beside the course --------------------------------------
void Game::replay() {
    Race::Options options = race_->options();
    options.view = View::Beside;
    replay_ = std::make_unique<Race>(*course_, garage_, options, before_);
    replayed_ = 0;
    ++race_number_;
    messages_ = {};
    phase_ = Phase::Replay;
    start_engines();
}

void Game::end_replay() {
    replay_.reset();
    ++race_number_;
    phase_ = Phase::Result;
    fresh_ = true;
    start_engines();
}

// ---- a race -----------------------------------------------------------------
void Game::begin(int laps) {
    const int track = menus_.track();
    if (track != course_number_ || !course_) {
        course_ = Course::load(files_.library + "/course-" + std::to_string(track) + "/course.rally");
        course_number_ = course_ ? track : -1;
    }
    if (!course_ || garage_.models.size() < kCarList.size()) return;     // the library is not complete
    if (autopilot_ && laps > 1) laps = 1;
    kind_ = menus_.race(), laps_ = laps;
    const bool clock = kind_ == Kind::TimeAttack;
    distance_ = int(std::find(std::begin(kLapCounts), std::end(kLapCounts), laps > 0 ? laps : kUsualLaps) - std::begin(kLapCounts));

    Records records;
    if (kind_ != Kind::Duel) {
        if (const double best = driven(saved_.totals(kind_, track, distance_).front().seconds)) records.total = best;
        if (const double best = driven(saved_.laps(kind_, track).front().seconds)) records.lap = best;
    }
    ghost_ = {};
    if (auto drive = clock ? load_drive(drive_file(track)) : std::nullopt) {
        // The parts of a lap that is not the best one any more are of no use.
        if (std::abs(drive->lap - records.lap) < 0.002) records.sectors = drive->sectors;
        if (laps == kUsualLaps) ghost_ = std::move(drive->ghost);
    }
    if (clock && laps > 0 && laps != kUsualLaps)
        if (auto drive = load_drive(drive_file(track, laps))) ghost_ = std::move(drive->ghost);
    Race::Options options;
    options.players = menus_.drivers();
    options.opponents = opponents(options.players.front().model);
    options.arcade = kind_ == Kind::Arcade;
    options.laps = laps;
    options.demo = autopilot_;
    options.damages = saved_.setting(Saved::Damages) == 1;
    options.view = view_;
    options.level = menus_.league() ? menus_.league()->rules().level : Level(2 - saved_.setting(Saved::Opponents));
    light_ = menus_.light();
    options.rain = light_ == Light::Rain;
    const bool with_ghost = laps > 0 && saved_.setting(Saved::GhostCar) == 0 && !ghost_.poses.empty();
    race_ = std::make_unique<Race>(*course_, garage_, options, records, with_ghost ? &ghost_ : nullptr);
    before_ = records;
    driven_.clear(), showers_.clear();
    ++race_number_;
    reached_ = -1, measured_ = 0;
    messages_ = {};
    shift_ = {};
    phase_ = Phase::Loading;
    fresh_ = true;
}

/// The cars take turns, all but the player's. The fifth one drives in the last championship, and among
/// professionals once the player has it as well. The second player takes the place of the first one of them.
std::vector<int> Game::opponents(int own) const {
    if (kind_ == Kind::TimeAttack || (kind_ == Kind::Duel && saved_.setting(Saved::TwoPlayerOpponents) == 0)) return {};
    const int kinds = kind_ == Kind::League ? menus_.league()->rules().cars : 4;
    std::vector<int> others{(own + 1) % 4};
    while (others.size() < kGrid - 1) {
        const int next = (others.back() + 1) % kinds;
        others.push_back(next == own ? (next + 1) % kinds : next);
    }
    if (kind_ != Kind::League && saved_.cars_open() > 4 && saved_.setting(Saved::Opponents) == 2) others.back() = 4;
    if (kind_ == Kind::Duel) others.erase(others.begin());
    return others;
}

void Game::on_screen(int race) {
    if (phase_ != Phase::Loading || race != race_number_) return;
    phase_ = Phase::Driving;
    step_at_ = time_;
    start_engines();
}

void Game::start_engines() {
    std::vector<std::string> engines;
    for (const Racer& racer : race_->racers()) engines.push_back(kEngines[racer.model]);
    mixer_.enter(engines);
    mixer_.pause(false);
}

/// Back to the pages. What was reached on a free run counts as well.
void Game::leave() {
    if (!race_) return;
    const Times& times = race_->times();
    if (kind_ == Kind::TimeAttack && !race_->finished() && driven(times.best_lap)) {
        saved_.enter_lap(Kind::TimeAttack, course_number_, {times.best_lap, saved_.name(), race_->own().model});
        save();
        keep_lap();
    }
    race_.reset();
    mixer_.enter({});
    mixer_.pause(false);
    phase_ = Phase::Pages;
    fresh_ = true;
}

/// The best lap of a drive against the clock, and its parts.
void Game::keep_lap() {
    const std::string file = drive_file(course_number_);
    BestDrive drive = load_drive(file).value_or(BestDrive{});
    const double lap = race_->times().best_lap;
    if (lap >= drive.lap || race_->records().lap != lap) return;
    drive.lap = lap, drive.sectors = race_->records().sectors;
    save_drive(file, drive);
}

/// The fastest race over this distance is the ghost of the next one. That of this race drives on, so the new one waits in its file.
void Game::keep_drive() {
    const std::string file = drive_file(course_number_, laps_);
    BestDrive drive = load_drive(file).value_or(BestDrive{});
    if (!drive.ghost.poses.empty() && race_->times().total >= drive.ghost.total) return;
    drive.ghost = race_->take_drive();
    save_drive(file, drive);
}

/// The race is over: the tables, and the ghost of the next one.
void Game::finish() {
    const Times& times = race_->times();
    phase_ = Phase::Finish;
    fresh_ = true;
    reached_ = saved_.enter_total(kind_, course_number_, distance_, {times.total, saved_.name(), race_->own().model});
    saved_.enter_lap(kind_, course_number_, {times.best_lap, saved_.name(), race_->own().model});
    save();
    if (kind_ == Kind::TimeAttack) keep_lap(), keep_drive();
}

Controls Game::controls(size_t player) {
    // The other one of two sits on the left, with the letters.
    Controls c;
    c.steer = float(held(player ? "d" : "right")) - float(held(player ? "a" : "left"));
    c.throttle = float(held(player ? "w" : "up"));
    c.brake = float(player ? held("s") || held("x") : held("down"));
    c.shift = std::exchange(shift_[player], 0);
    return c;
}

void Game::step() {
    Race& race = replay_ ? *replay_ : *race_;
    Controls first, second;
    if (replay_ && replayed_ < driven_.size()) {
        if (std::count(showers_.begin(), showers_.end(), replayed_) % 2) replay_->rain(!replay_->rains());
        first = driven_[replayed_++];
    }
    if (phase_ == Phase::Driving) {
        first = controls(0), second = controls(1);
        if (kind_ != Kind::Duel) driven_.push_back(first);
    }
    race.step(first, second);
    mixer_.hear(race);
    remember(race);
    if (replay_) {
        if (race.since_finish() > kReplayRunsOut) end_replay();
    } else if (kind_ == Kind::Duel) {
        if (phase_ == Phase::Driving && race.finished(0) && race.finished(1)) phase_ = Phase::Result, choice_ = 0, fresh_ = true;
    } else {
        if (race.happened().finished) finish();
        if (phase_ == Phase::Finish && race.since_finish() > kFirstPage) phase_ = Phase::Result, choice_ = 0;
    }
}

/// What the instruments have to say for a while.
void Game::remember(const Race& race) {
    const bool duel = kind_ == Kind::Duel;
    for (size_t n = 0; n < race.players().size(); ++n) {
        Messages& m = messages_[n];
        const Happened& now = race.happened(n);
        m.gap_left -= kTick, m.best_left -= kTick, m.turn_left -= kTick;
        if (now.gap && !duel) m.gap = *now.gap, m.gap_left = kMessageStays;
        if (now.best_lap && race.times(n).laps.size() > 1 && !duel) m.best_left = kMessageStays;
        if (now.note) m.turn = int(*now.note), m.turn_left = kTurnStays;
    }
    // Hundredths that never stand still cannot be read.
    if (!duel || (measured_ -= kTick) > 0) return;
    measured_ = kLeadStays;
    const auto lead = race.lead();
    const bool first = race.car(0).progress.distance >= race.car(1).progress.distance;
    for (size_t n : {0u, 1u}) {
        messages_[n].gap = lead.value_or(0) * (first == (n == 0) ? -1 : 1);
        messages_[n].gap_left = lead ? 2 * kLeadStays : 0;
    }
}

void Game::advance(double time) {
    const double gone = time_ < 0 ? 0 : std::clamp(time - time_, 0.0, 0.25);
    time_ = std::max(time, time_);
    const bool moves = phase_ != Phase::Pages && phase_ != Phase::Loading && phase_ != Phase::Pause;
    if (repeated_ && phase_ != Phase::Driving) {
        repeat_in_ -= gone;
        if (repeat_in_ <= 0) press(*repeated_), repeat_in_ += kRepeatEvery;
    }
    if (moves && race_) {
        // Steps take their time, whatever the display does. One of them always lies ahead.
        if (step_at_ < time - 0.25) step_at_ = time - kTick;
        while (race_ && step_at_ < time) {
            step_at_ += kTick;
            step();
            show(step_at_);
        }
        return;
    }
    // A race that waits stands at its last step, which lay ahead.
    if (fresh_) show(race_ ? std::max(step_at_, time) : time);
}

// ---- what there is to see ---------------------------------------------------
void Game::show(double at) {
    fresh_ = false;
    Picture p;
    p.at = at;
    p.track = race_ ? course_number_ : menus_.track();
    switch (phase_) {
        case Phase::Pages: p.page = menus_.page(); break;
        case Phase::Loading: p.page = loading_page(); break;
        case Phase::Pause: p.page = pause_page(); break;
        case Phase::Finish: p.page = finish_page(); break;
        case Phase::Result: p.page = result_page(); break;
        case Phase::Driving:
        case Phase::Replay: break;
    }
    if (p.page) p.track = p.page->track;
    p.like = like(p.track);
    if (race_) {
        const Race& race = seen();
        p.race = race_number_;
        p.scene = scene_of(race, mirror_);
        p.clock = race.clock();
        p.light = light(), p.wet = race.wet();
        const double rounds = p.clock * kMovingSpeed;
        p.moving = uint16_t((rounds - std::floor(rounds)) * 65535);
        const size_t players = race.players().size();
        const bool driving = phase_ == Phase::Driving || phase_ == Phase::Pause;
        if (phase_ == Phase::Replay || (driving && (players > 1 || race.camera().view() != View::Beside)))
            for (size_t n = 0; n < players; ++n) p.huds.push_back(instruments(n));
        if (players > 1 && phase_ == Phase::Pause)
            for (auto& hud : p.huds) calm(hud);
        // The first one has a label, and in a duel the other player.
        p.labels.resize(players);
        const auto& racers = race.racers();
        if (players > 1) p.labels = {car_name(1), car_name(0)};
        else
            for (size_t n = 1; n < racers.size(); ++n)
                if (racers[n].car.progress.place == 1) p.labels[0] = car_name(n);
    }
    pictures_.push_back(std::move(p));
}

RaceHud::Values Game::instruments(size_t player) const {
    const Race& race = seen();
    const Car& car = race.car(player);
    const Messages& m = messages_[player];
    const size_t players = race.players().size();
    const Times& times = race.times(player);
    const Records& records = race.records();
    RaceHud::Values v;
    v.lap = race.lap(player), v.laps = laps_ > 0 ? laps_ : v.lap;
    v.lapTime = times.lap, v.totalTime = times.total;
    v.bestLap = driven(records.lap), v.bestTotal = driven(records.total);
    v.speed = std::abs(car.now.speed) * kSpeedShown;
    v.engine = std::clamp(double(car.rpm / car.data->max_rpm), 0.0, 1.0);
    v.gear = car.gear;
    const auto part = [](double way) { return way > 0 ? way - std::floor(way) : 0; };
    const auto& racers = race.racers();
    if (const Pose* ghost = race.ghost()) v.course.push_back({part(ghost->way), false, 0});
    if (racers.size() > 1) v.place = race.place(player), v.cars = int(racers.size());
    for (size_t n = racers.size(); n-- > 0;)
        if (!v.course.empty() || racers.size() > 1) v.course.push_back({part(racers[n].pose.way), n == player, players > 1 && n < players ? int(n) + 1 : 0});
    if (laps_ == 0)
        for (size_t n = 0; n < size_t(kSectors); ++n) v.sectors.push_back({driven(times.sectors[n]), driven(records.sectors[n])});
    const double clock = race.clock();
    if (clock < kCountdown + 1) v.countdown = int(kCountdown) - int(clock);
    if (m.turn_left > 0) v.turn = m.turn;
    if (m.gap_left > 0) v.gapShown = true, v.gap = m.gap;
    v.newBestLap = m.best_left > 0;
    v.wrongWay = race.wrong_way(player) && race.started();
    if (players > 1) {
        v.player = int(player) + 1, v.name = race.own(player).name;
        v.bestLap = driven(times.best_lap), v.bestTotal = 0;
        if (race.finished(player)) v.finished = race.place(player);
    }
    if (replay_) v.camera = kViews[size_t(race.camera().view())], v.instruments = race.camera().view() != View::Beside;
    return v;
}

void Game::calm(RaceHud::Values& v) {
    v.name.clear(), v.course.clear();
    v.countdown = -1, v.turn = RaceHud::NoTurn;
    v.gapShown = v.newBestLap = v.wrongWay = false;
}

MenuHud::Values Game::loading_page() const {
    MenuHud::Values v;
    v.screen = "loading", v.title = say(course_name(course_number_)), v.over = say("Loading");
    v.track = course_number_, v.light = int(light_);
    return v;
}

MenuHud::Values Game::pause_page() const {
    MenuHud::Values v;
    v.screen = "pause", v.title = say("Pause");
    v.rows = choice_rows();
    v.selected = choice_, v.track = course_number_, v.light = int(light_);
    const Choice chosen = choices()[size_t(choice_)];
    const bool sideways = chosen == Choice::Weather || chosen == Choice::Music || chosen == Choice::Sounds;
    v.hints = {{kUpDown, say("Choose")}, sideways ? MenuHud::Hint{kLeftRight, say("Change")} : MenuHud::Hint{kEnter, say("Select")}};
    return v;
}

std::vector<MenuHud::Fact> Game::result_facts() const {
    const Times& times = race_->times();
    std::vector<MenuHud::Fact> facts;
    if (race_->racers().size() > 1)
        facts.push_back({say("Place"), say(std::string(kPlaces[race_->place() - 1]) + " of " + std::to_string(race_->racers().size())), "", 0, -1});
    facts.push_back({say("Total time"), clock_text(times.total), "", 0, -1});
    facts.push_back({say("Best lap"), clock_text(times.best_lap), "", 0, -1});
    return facts;
}

MenuHud::Values Game::finish_page() const {
    MenuHud::Values v;
    const auto facts = result_facts();
    v.screen = "finish", v.track = course_number_, v.light = int(light_);
    if (kind_ == Kind::TimeAttack) {
        v.title = facts[0].value, v.over = facts[0].label, v.facts = {facts[1]};
    } else {
        v.title = say(kPlaces[race_->place() - 1]), v.over = say(race_->place() == 1 ? "Congratulations!" : "Finish");
        v.facts = {facts[1], facts[2]};
    }
    return v;
}

MenuHud::Table Game::best_times() const {
    MenuHud::Table table;
    const auto times = saved_.totals(kind_, course_number_, distance_);
    for (size_t n = 0; n < times.size(); ++n) {
        const bool known = times[n].seconds > 0;
        table.rows.push_back({std::to_string(n + 1), known ? times[n].name : "–",
                              known && times[n].car >= 0 && times[n].car < 5 ? kCarList[size_t(times[n].car)].name : "–", clock_text(times[n].seconds), ""});
    }
    table.selected = reached_;
    return table;
}

/// Who has come in so far, and the points for it.
MenuHud::Table Game::arrived() const {
    MenuHud::Table table;
    for (const int driver : order(false)) {
        const Racer& racer = race_->racers()[size_t(driver)];
        if (!racer.car.progress.done) continue;
        if (driver == 0) table.selected = int(table.rows.size());
        const int points = kind_ == Kind::League ? League::points(racer.car.progress.place) : -1;
        table.rows.push_back({std::to_string(racer.car.progress.place), racer.name, kCarList[size_t(racer.model)].name, clock_text(racer.times.total),
                              points < 0 ? "" : say(std::to_string(points) + (points == 1 ? " pt" : " pts"))});
    }
    return table;
}

/// Who has won a duel, and by how much.
MenuHud::Values Game::duel_result_page() const {
    MenuHud::Values v;
    const auto& racers = race_->racers();
    const size_t first = race_->place(0) < race_->place(1) ? 0 : 1;
    const std::string &winner = racers[first].name, &loser = racers[1 - first].name;
    v.title = say(race_->place(first) == 1 ? winner + " wins" : winner + " ahead of " + loser);
    v.table = arrived();
    v.table->selected = -1;
    for (const int driver : order(false))
        if (racers[size_t(driver)].car.progress.done) v.table->players.push_back(driver < 2 ? driver + 1 : 0);
    for (size_t n : {0u, 1u}) v.facts.push_back({say("Best lap " + racers[n].name), clock_text(racers[n].times.best_lap), "", 0, -1});
    return v;
}

MenuHud::Values Game::result_page() const {
    MenuHud::Values v;
    if (kind_ == Kind::Duel) v = duel_result_page();
    else v.title = say("Result");
    v.screen = "result";
    v.over = say(mode_name(kind_)) + ", " + say(course_name(course_number_));
    if (kind_ != Kind::League) v.over += ", " + say(kLapWords[distance_]);
    v.track = course_number_, v.light = int(light_);
    if (kind_ == Kind::League) v.table = arrived();
    if (kind_ != Kind::Duel) v.facts = result_facts();
    if (kind_ == Kind::Arcade || kind_ == Kind::TimeAttack) {
        v.table = best_times();
        if (reached_ == 0) v.facts[v.facts.size() - 2].note = say("New record");
    }
    v.choices = choice_rows();
    v.choice = choice_;
    v.hints = {{kLeftRight, say("Choose")}, {kEnter, say("Select")}};
    return v;
}

}  // namespace rally
