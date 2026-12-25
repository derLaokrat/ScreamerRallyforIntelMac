// SPDX-License-Identifier: GPL-3.0-only
#include "game.hpp"

#include <cctype>
#include <cmath>
#include <utility>

#include "drive.hpp"
#include "words.hpp"

namespace rally {

namespace {

constexpr double kSpeedShown = 1.513;               // km/h on the instruments: the game likes to exaggerate
constexpr double kTurnStays = 1, kMessageStays = 4, kFirstPage = 4;     // seconds
constexpr double kRepeatAfter = 0.4, kRepeatEvery = 0.1;
constexpr double kMovingSpeed = 0.33;               // rounds a second of what moves by itself
constexpr int kUsualDistance = 1;                   // of a race against the clock: three laps
constexpr int kMenuMusic = 3, kMusic[] = {3, 7, 5, 8, 2, 4, 9};     // by the numbers of the courses
constexpr size_t kOpponents = 5;
constexpr const char* kPlaces[] = {"1st", "2nd", "3rd", "4th", "5th", "6th"};
constexpr const char* kEngines[] = {"motrail", "skendell", "kino", "sonell", "shield"};
const std::vector<std::string> kUpDown{"up", "down"}, kLeftRight{"left", "right"}, kEnter{"enter"};

double driven(double seconds) { return seconds > 0 && seconds < 3599 ? seconds : 0; }

const char* course_name(int number) {
    for (const TrackInfo& t : kTrackList)
        if (t.number == number) return t.name;
    return "";
}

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
      saved_([&] {
          Saved s;
          s.load(files.saved);
          return s;
      }()),
      menus_(saved_),
      garage_(Garage::load(files.library + "/cars/cars.rally")),
      sounds_(Sounds::load(files.sounds)),
      mixer_(sounds_, sound_rate) {}

Game::~Game() { leave(); }

void Game::come_back() {
    saved_.load(files_.saved);
    fresh_ = true;
}

void Game::save() { saved_.save(files_.saved); }

std::string Game::drive_file(int track) const { return files_.drives + "/course-" + std::to_string(track) + ".drive"; }

int Game::music() const {
    if (saved_.setting(Saved::Music) != 0) return 0;
    return race_ && phase_ != Phase::Loading ? kMusic[course_number_] : kMenuMusic;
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
    if (phase_ == Phase::Driving || phase_ == Phase::Loading) {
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
        if (name == "rshift" || name == "lshift") shift_ = 1;
        if (name == "ctrl" || name == "alt") shift_ = -1;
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
    shift_ = 0;
}

void Game::look(View view) {
    view_ = view;
    if (race_) race_->look(view);
}

void Game::press(Key key, char letter) {
    fresh_ = true;
    if (phase_ == Phase::Pause) return press_pause(key);
    if (phase_ == Phase::Finish || phase_ == Phase::Result) return press_result(key);
    const Wish wish = menus_.press(key, letter);
    if (const char* sound = menus_.sound()) mixer_.click(sound);
    if (menus_.changed()) save();
    if (wish.kind == Wish::Quit) request_ = {Request::Quit, 0};
    if (wish.kind == Wish::Old) request_ = {Request::OldMode, wish.mode};
    if (wish.kind == Wish::Race) begin(wish.laps);
}

void Game::press_pause(Key key) {
    enum { Resume, Again, Leave, Count };
    if (key == Key::Up || key == Key::Down) {
        const int next = std::clamp(choice_ + (key == Key::Up ? -1 : 1), 0, Count - 1);
        if (next != choice_) mixer_.click("move");
        choice_ = next;
    } else if (key == Key::Escape || (key == Key::Enter && choice_ == Resume)) {
        mixer_.click("back");
        phase_ = Phase::Driving;
        step_at_ = std::max(step_at_, time_);
        mixer_.pause(false);
    } else if (key == Key::Enter && choice_ == Again) {
        const int laps = laps_;
        mixer_.click("choose");
        leave();
        begin(laps);
    } else if (key == Key::Enter) {
        leave();
    }
}

void Game::press_result(Key key) {
    if (phase_ == Phase::Finish) {
        if (key == Key::Enter || key == Key::Escape) phase_ = Phase::Result, choice_ = 0;
        return;
    }
    if (key == Key::Left || key == Key::Right) {
        choice_ = key == Key::Right;
        mixer_.click("move");
    } else if (key == Key::Escape || (key == Key::Enter && choice_ == 1)) {
        leave();
    } else if (key == Key::Enter) {
        const int laps = laps_;
        leave();
        begin(laps);
    }
}

// ---- a race -----------------------------------------------------------------
void Game::begin(int laps) {
    const int track = menus_.track(), car = menus_.car();
    if (track != course_number_ || !course_) {
        course_ = Course::load(files_.library + "/course-" + std::to_string(track) + "/course.rally");
        course_number_ = course_ ? track : -1;
    }
    if (!course_ || size_t(car) >= garage_.models.size()) return;     // the library is not complete
    kind_ = menus_.race(), laps_ = laps;
    const bool clock = kind_ == Kind::TimeAttack;
    distance_ = clock ? kUsualDistance : saved_.setting(Saved::Laps);

    Records records;
    if (const double best = driven(saved_.totals(kind_, track, distance_).front().seconds)) records.total = best;
    if (const double best = driven(saved_.laps(kind_, track).front().seconds)) records.lap = best;
    ghost_ = {};
    if (auto drive = clock ? load_drive(drive_file(track)) : std::nullopt) {
        // The parts of a lap that is not the best one any more are of no use.
        if (std::abs(drive->lap - records.lap) < 0.002) records.sectors = drive->sectors;
        ghost_ = std::move(drive->ghost);
    }
    Race::Options options;
    options.laps = laps;
    options.automatic = saved_.setting(Saved::Transmission) == 0;
    options.damages = saved_.setting(Saved::Damages) == 1;
    options.view = view_;
    options.setup = menus_.setup();
    options.name = saved_.name();
    options.level = Level(2 - saved_.setting(Saved::Opponents));
    if (!clock) options.opponents = opponents(car);
    const bool with_ghost = laps > 0 && saved_.setting(Saved::GhostCar) == 0 && !ghost_.poses.empty();
    race_ = std::make_unique<Race>(*course_, garage_, car, options, records, with_ghost ? &ghost_ : nullptr);
    ++race_number_;
    reached_ = -1, record_ = false;
    gap_left_ = best_left_ = turn_left_ = 0;
    shift_ = 0;
    phase_ = Phase::Loading;
    fresh_ = true;
}

/// The four usual cars take turns, all but the player's. Who has the fifth one meets it among professionals.
std::vector<int> Game::opponents(int car) const {
    std::vector<int> others;
    const int first = (car + 1) % 4;
    for (int next = first; others.size() < kOpponents; next = (next + 1) % 4 == car ? first : (next + 1) % 4) others.push_back(next);
    if (saved_.cars_open() > 4 && saved_.setting(Saved::Opponents) == 2) others.back() = 4;
    return others;
}

void Game::on_screen(int race) {
    if (phase_ != Phase::Loading || race != race_number_) return;
    phase_ = Phase::Driving;
    step_at_ = time_;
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
        saved_.enter_lap(Kind::TimeAttack, course_number_, {times.best_lap, saved_.name(), race_->model()});
        save();
        BestDrive drive = load_drive(drive_file(course_number_)).value_or(BestDrive{});
        if (race_->records().lap < drive.lap) {
            drive.lap = race_->records().lap, drive.sectors = race_->records().sectors;
            save_drive(drive_file(course_number_), drive);
        }
    }
    race_.reset();
    mixer_.enter({});
    mixer_.pause(false);
    phase_ = Phase::Pages;
    fresh_ = true;
}

/// The race is over: the tables, and the ghost of the next one.
void Game::finish() {
    const Times& times = race_->times();
    const Records& records = race_->records();
    reached_ = saved_.enter_total(kind_, course_number_, distance_, {times.total, saved_.name(), race_->model()});
    saved_.enter_lap(kind_, course_number_, {times.best_lap, saved_.name(), race_->model()});
    save();
    phase_ = Phase::Finish;
    fresh_ = true;
    if (kind_ != Kind::TimeAttack) return;
    BestDrive drive = load_drive(drive_file(course_number_)).value_or(BestDrive{});
    const bool better_lap = times.best_lap < drive.lap && records.lap == times.best_lap;
    const bool better_race = drive.ghost.poses.empty() || times.total < drive.ghost.total;
    if (better_lap) drive.lap = records.lap, drive.sectors = records.sectors;
    // The ghost of this race drives on, so the next one waits in its file.
    if (better_race) drive.ghost = race_->take_drive();
    if (better_lap || better_race) save_drive(drive_file(course_number_), drive);
}

Controls Game::controls() {
    Controls c;
    c.steer = float(held("right")) - float(held("left"));
    c.throttle = float(held("up"));
    c.brake = float(held("down"));
    c.shift = std::exchange(shift_, 0);
    return c;
}

void Game::step() {
    race_->step(phase_ == Phase::Driving ? controls() : Controls{});
    mixer_.hear(*race_);
    const Happened& now = race_->happened();
    gap_left_ -= kTick, best_left_ -= kTick, turn_left_ -= kTick;
    if (now.gap) gap_ = *now.gap, gap_left_ = kMessageStays;
    if (now.best_lap && race_->times().laps.size() > 1) best_left_ = kMessageStays;
    if (now.note) turn_ = int(*now.note), turn_left_ = kTurnStays;
    if (now.finished) finish();
    if (phase_ == Phase::Finish && race_->since_finish() > kFirstPage) phase_ = Phase::Result, choice_ = 0;
}

void Game::advance(double time) {
    const double gone = time_ < 0 ? 0 : std::clamp(time - time_, 0.0, 0.25);
    time_ = std::max(time, time_);
    const bool moves = phase_ == Phase::Driving || phase_ == Phase::Finish || phase_ == Phase::Result;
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
        case Phase::Driving: break;
    }
    if (p.page) p.track = p.page->track, p.night = p.page->night;
    if (race_) {
        p.race = race_number_;
        p.scene = scene_of(*race_, mirror_);
        p.view = race_->camera().view();
        p.cuts = race_->camera().cuts();
        p.clock = race_->clock();
        const double rounds = p.clock * kMovingSpeed;
        p.moving = uint16_t((rounds - std::floor(rounds)) * 65535);
        if ((phase_ == Phase::Driving || phase_ == Phase::Pause) && p.view != View::Beside) p.hud = instruments();
        const auto& racers = race_->racers();
        for (size_t n = 1; n < racers.size(); ++n)
            if (racers[n].car.progress.place == 1) p.leader = "car " + std::to_string(n);
    }
    pictures_.push_back(std::move(p));
}

RaceHud::Values Game::instruments() const {
    const Car& car = race_->car();
    const Times& times = race_->times();
    const Records& records = race_->records();
    RaceHud::Values v;
    v.lap = race_->lap(), v.laps = laps_ > 0 ? laps_ : v.lap;
    v.lapTime = times.lap, v.totalTime = times.total;
    v.bestLap = driven(records.lap), v.bestTotal = driven(records.total);
    v.speed = std::abs(car.now.speed) * kSpeedShown;
    v.engine = std::clamp(double(car.rpm / car.data->max_rpm), 0.0, 1.0);
    v.gear = car.gear;
    const auto part = [](double way) { return way > 0 ? way - std::floor(way) : 0; };
    const auto& racers = race_->racers();
    if (const Pose* ghost = race_->ghost()) v.course.push_back({part(ghost->way), false, 0});
    if (racers.size() > 1) v.place = race_->place(), v.cars = int(racers.size());
    for (size_t n = racers.size(); n-- > 0;)
        if (!v.course.empty() || racers.size() > 1) v.course.push_back({part(racers[n].pose.way), n == 0, 0});
    if (laps_ == 0)
        for (size_t n = 0; n < size_t(kSectors); ++n) v.sectors.push_back({driven(times.sectors[n]), driven(records.sectors[n])});
    const double clock = race_->clock();
    if (clock < kCountdown + 1) v.countdown = int(kCountdown) - int(clock);
    if (turn_left_ > 0) v.turn = turn_;
    if (gap_left_ > 0) v.gapShown = true, v.gap = gap_;
    v.newBestLap = best_left_ > 0;
    v.wrongWay = race_->wrong_way() && race_->started();
    return v;
}

MenuHud::Values Game::loading_page() const {
    MenuHud::Values v;
    v.screen = "loading", v.title = say(course_name(course_number_)), v.over = say("Loading");
    v.track = course_number_, v.night = false;
    return v;
}

MenuHud::Values Game::pause_page() const {
    MenuHud::Values v;
    v.screen = "pause", v.title = say("Pause");
    v.rows = {{say("Resume"), "", false}, {say("Restart"), "", false}, {say("Exit"), "", false}};
    v.selected = choice_, v.track = course_number_, v.night = false;
    v.hints = {{kUpDown, say("Choose")}, {kEnter, say("Select")}};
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
    v.screen = "finish", v.track = course_number_, v.night = false;
    if (kind_ == Kind::TimeAttack) {
        v.title = facts[0].value, v.over = facts[0].label, v.facts = {facts[1]};
    } else {
        v.title = say(kPlaces[race_->place() - 1]), v.over = say(race_->place() == 1 ? "Congratulations!" : "Finish");
        v.facts = {facts[1], facts[2]};
    }
    return v;
}

MenuHud::Values Game::result_page() const {
    MenuHud::Values v;
    v.screen = "result", v.title = say("Result");
    v.over = say(kind_ == Kind::TimeAttack ? "Time attack" : "Arcade") + ", " + say(course_name(course_number_)) + ", " + say(kLapWords[distance_]);
    v.track = course_number_, v.night = false;
    MenuHud::Table table;
    const auto times = saved_.totals(kind_, course_number_, distance_);
    for (size_t n = 0; n < times.size(); ++n) {
        const bool known = times[n].seconds > 0;
        table.rows.push_back({std::to_string(n + 1), known ? times[n].name : "–",
                              known && times[n].car >= 0 && times[n].car < 5 ? kCarList[size_t(times[n].car)].name : "–", clock_text(times[n].seconds), ""});
    }
    table.selected = reached_;
    v.table = std::move(table);
    v.facts = result_facts();
    if (reached_ == 0) v.facts[v.facts.size() - 2].note = say("New record");
    v.choices = {{say("Race again"), "", false}, {say("Exit"), "", false}};
    v.choice = choice_;
    v.hints = {{kLeftRight, say("Choose")}, {kEnter, say("Select")}};
    return v;
}

}  // namespace rally
