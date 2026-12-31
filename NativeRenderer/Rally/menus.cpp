// SPDX-License-Identifier: GPL-3.0-only
#include "menus.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "words.hpp"

namespace rally {

namespace {

using Values = MenuHud::Values;

struct Mode {
    const char *icon, *text, *note;
};
constexpr Mode kModes[] = {{"arcade", "Arcade", "One race against five opponents"},
                           {"cup", "Championship", "Easy, medium or hard, with the final in the stadium"},
                           {"clock", "Time attack", "Alone against the clock"},
                           {"players", "Two players", "Two cars on a split screen"},
                           {"gear", "Settings", "Gearbox, opponents, volume and high scores"}};
constexpr int kDone = 27, kCells = 28;          // of the letters for a name
constexpr int kArcade = 0, kChampionship = 1, kTimeAttack = 2, kDuel = 3, kSettingsCard = 4, kModeCount = 5;

struct Choice {
    int number;                       // see Saved::Setting
    const char* text;
    std::vector<const char*> values;
};
const std::vector<Choice>& choices() {
    static const std::vector<Choice> all{
        {Saved::Transmission, "Transmission", {"Automatic", "Manual"}},
        {Saved::Opponents, "Arcade opponents", {"Rookie", "Normal", "Pro"}},
        {Saved::TwoPlayerOpponents, "Multiplayer opponents", {"Off", "On"}},
        {Saved::GhostCar, "Ghost car in time attack", {"On", "Off"}},
        {Saved::Damages, "Damage", {"Off", "On"}}};
    return all;
}
/// What stands below them on the page of the settings.
enum OtherRow { kMusicRow, kSoundsRow, kNameRow, kScoresRow, kOtherRows };

constexpr int kNoEnd = -1;                       // a distance without a time
constexpr const char* kLevelNames[] = {"Pro", "Normal", "Rookie"};             // by their numbers
constexpr const char* kSetupNames[] = {"Standard", "Custom 1", "Custom 2", "Custom 3", "Custom 4"};
/// What a setup consists of, in the order of the page, with the place of its value.
struct Tile {
    const char* text;
    int place, count;
};
constexpr Tile kTiles[] = {{"Handling", 0, 5}, {"Brakes", 5, 5}, {"Tire type", 2, 3}, {"Tire pressure", 1, 5}, {"Front suspension", 3, 5}, {"Rear suspension", 4, 5}};
constexpr int kTileCount = 6, kSaveTile = 6;       // after it comes the one that leads back

constexpr Kind kKinds[] = {Kind::Arcade, Kind::League, Kind::TimeAttack};    // as the page of the best times has them

MenuHud::Hint hint(std::vector<std::string> keys, const char* text) { return {std::move(keys), say(text)}; }
const std::vector<std::string> kUpDown{"up", "down"}, kLeftRight{"left", "right"}, kEnter{"enter"}, kEscape{"escape"}, kArrows{"arrows"};

Values titled(const char* title, const std::string& over, int track, Light light) {
    Values v;
    v.title = say(title), v.over = over, v.track = track, v.light = int(light);
    return v;
}

int step_of(Key key, Key less, Key more) { return key == less ? -1 : key == more ? 1 : 0; }

}  // namespace

std::string mode_name(Kind kind) {
    switch (kind) {
        case Kind::League: return "Championship";
        case Kind::Arcade: return "Arcade";
        case Kind::TimeAttack: return "Time attack";
        case Kind::Duel: break;
    }
    return "Two players";
}

std::string clock_text(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0 || seconds >= 3599) return "–:––.––";
    const int hundredths = int(seconds * 100 + 1e-6);
    char text[24];
    std::snprintf(text, sizeof text, "%d:%02d.%02d", hundredths / 6000, hundredths / 100 % 60, hundredths % 100);
    return text;
}

// ---- tools ------------------------------------------------------------------
void Menus::move(int& choice, int by, int count, bool round) {
    const int next = round ? (choice + by + count) % count : std::clamp(choice + by, 0, count - 1);
    if (next == choice) return;
    choice = next;
    sound("move");
}

void Menus::choose(int32_t& value, int by, int count) {
    int choice = value;
    move(choice, by, count);
    if (choice == value) return;
    value = choice;
    changed_ = true;
}

TrackInfo Menus::course(int number) const {
    if (number >= Saved::kTracks) return place(number);
    return *std::find_if(kTrackList.begin(), kTrackList.end(), [&](const TrackInfo& t) { return t.number == number; });
}

std::vector<MenuHud::Fact> Menus::best_times(Kind kind, int track, int distance) const {
    const auto fact = [](const std::string& label, const BestTime& time) { return MenuHud::Fact{label, clock_text(time.seconds), time.name, 0, -1}; };
    const auto lap = fact(say("Best lap"), saved_.laps(kind, track).front());
    if (distance == kNoEnd) return {lap};
    return {fact(say("Best time") + ", " + say(kLapWords[distance]), saved_.totals(kind, track, distance).front()), lap};
}

void Menus::turn(Saved::Volume which, int by, bool round) {
    int step = saved_.volume(which);
    move(step, by, Saved::kLoudest + 1, round);
    if (step == saved_.volume(which)) return;
    saved_.volume(which, step);
    changed_ = true;
}

MenuHud::Row Menus::volume_row(Saved::Volume which) const {
    return {say(which == Saved::Music ? "Music" : "Sounds"), "", false, -1, double(saved_.volume(which)) / Saved::kLoudest};
}

std::vector<MenuHud::Fact> Menus::car_facts(int car) const {
    const CarInfo& c = kCarList[size_t(car)];
    return {{say("Top speed"), std::to_string(c.top_speed) + " km/h", "", 0, -1}, {say("Drive"), say(c.drive), "", 0, -1}};
}

std::array<int, 6> Menus::own_setup(int car, int number) const {
    std::array<int, 6> values{};
    for (int place = 0; place < 6; ++place) values[size_t(place)] = saved_.part(car, number, place);
    return values;
}

std::vector<MenuHud::Fact> Menus::parts(const std::array<int, 6>& values) const {
    std::vector<MenuHud::Fact> shown;
    for (const Tile& tile : kTiles) {
        const int value = values[size_t(tile.place)];
        const bool kind = tile.count == 3;              // of tyres: a letter, and no scale
        shown.push_back({say(tile.text), kind ? std::string(1, char('A' + value)) : std::to_string(value + 1), "", 0, kind ? -1 : (value + 1) / 5.0});
    }
    return shown;
}

std::vector<Driver> Menus::drivers() const {
    if (race_ != Kind::Duel) return {{saved_.car(), saved_.name(), saved_.setting(Saved::Transmission) == 0, setup()}};
    std::vector<Driver> both;
    for (int n : {0, 1}) both.push_back({saved_.duel_car(n), saved_.name(n), saved_.by_hand(n) == 0, {}});
    if (both[0].name == both[1].name) both[0].name += " 1", both[1].name += " 2";
    return both;
}

Setup Menus::setup() const {
    Setup s;
    if (setup_ == 0 || setups() == 1) return s;
    const auto v = own_setup(saved_.car(), setup_);
    s.handling = v[0], s.pressure = v[1], s.tyres = v[2], s.front_springs = v[3], s.rear_springs = v[4], s.brakes = v[5];
    return s;
}

// ---- pages ------------------------------------------------------------------
Values Menus::page() const {
    switch (page_) {
        case Page::Name: return name_page();
        case Page::Main: return main_page();
        case Page::Settings: return settings_page();
        case Page::Scores: return scores_page();
        case Page::Trial: return trial_page();
        case Page::Laps: return laps_page();
        case Page::Tuning: return tuning_page();
        case Page::Leagues: return leagues_page();
        case Page::NextRace: return next_race_page();
        case Page::Standings: return standings_page();
        case Page::LeagueEnd: return league_end_page();
        case Page::Duel: return duel_page();
        default: return garage_page();
    }
}

Values Menus::name_page() const {
    Values v = titled(whose_ ? "Name" : "Your name", "", track(), Light::Night);
    if (whose_) v.title += " " + std::to_string(whose_), v.over = say("Two players");
    v.screen = "name";
    MenuHud::Grid grid;
    grid.cursor = cursor_, grid.typed = typed_;
    for (size_t n = 0; n < 3; ++n) grid.letters[n] = std::string(1, letters_[n]);
    v.grid = grid;
    v.hints = {hint(kArrows, "Choose"), hint(kEnter, "Take over"), hint({"letters"}, "Type")};
    return v;
}

Values Menus::main_page() const {
    Values v = titled("Main menu", "", track(), Light::Night);
    v.screen = "main";
    for (const Mode& mode : kModes) v.cards.push_back({mode.icon, say(mode.text), say(mode.note)});
    v.selected = card_;
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Quit")};
    if (asking_) v.dialog = MenuHud::Dialog{say("Exit Screamer Rally?"), {say("Yes"), say("No")}, answer_};
    return v;
}

Values Menus::settings_page() const {
    Values v = titled("Settings", "", track(), Light::Night);
    v.screen = "settings";
    for (const Choice& c : choices()) v.rows.push_back({say(c.text), say(c.values[size_t(saved_.setting(c.number))]), false});
    for (const auto which : {Saved::Music, Saved::Sounds}) v.rows.push_back(volume_row(which));
    v.rows.push_back({say("Name"), saved_.name(), false});
    v.rows.push_back({say("High scores"), say("Show"), false});
    v.selected = row_;
    v.hints = {hint(kUpDown, "Choose"), hint(kEnter, "Change"), hint(kEscape, "Back")};
    return v;
}

Values Menus::scores_page() const {
    const int lap = saved_.shown(0), mode = saved_.shown(1), place = saved_.shown(3);
    const TrackInfo course = this->place(place);
    const int distance = std::clamp(int(saved_.shown(2)), shortest(course), shortest(course) + 2);
    Values v = titled("High scores", "", course.number, Light::Night);
    v.screen = "scores";
    const char* modes[] = {"Arcade", "Championship", "Time attack"};
    v.choices = {{say(lap ? "Lap time" : "Total time"), "", false}, {say(modes[mode]), "", false},
                 {say(lap ? "Every distance" : kLapWords[distance]), "", lap != 0}, {say(course.name), "", false}};
    v.choice = field_;
    MenuHud::Table table;
    const auto times = lap ? saved_.laps(kKinds[mode], course.number) : saved_.totals(kKinds[mode], course.number, distance);
    for (size_t n = 0; n < times.size(); ++n) {
        const bool driven = times[n].seconds > 0;
        const char* car = driven && times[n].car >= 0 && times[n].car < 5 ? kCarList[size_t(times[n].car)].name : "–";
        table.rows.push_back({std::to_string(n + 1), driven ? times[n].name : "–", car, clock_text(times[n].seconds), ""});
    }
    table.selected = row_;
    v.table = std::move(table);
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Change"), hint(kUpDown, "Scroll"), hint(kEscape, "Back")};
    return v;
}

/// From the last open one of ours the way leads to the first guest.
void Menus::go_to(int place) {
    if (place == saved_.course()) return;
    saved_.course() = place;
    changed_ = true;
    sound("move");
}

Values Menus::trial_page() const {
    const int chosen = saved_.course(), open = saved_.courses_open();
    const TrackInfo course = place(chosen);
    Values v = titled("Track", say(mode_name(race_)), course.number, Light::Day);
    v.screen = "trial";
    // Ours and those that a player has brought stand side by side.
    for (int n = 0; n < places(); ++n) v.rows.push_back({say(place(n).name), "", n >= open && n < Saved::kTracks});
    v.selected = chosen, v.course = v.across = true;
    v.facts = {{say("Surface"), say(course.surface), "", 0, -1}, {say("Difficulty"), "", "", course.difficulty, -1}};
    if (course.climb) v.facts.push_back({say("Length"), number_text(course.way / 100, 1) + " km", "", 0, -1}), v.facts.push_back({say("Climb"), number_text(course.climb) + " m", "", 0, -1});
    if (race_ != Kind::Duel)
        for (auto& fact : best_times(race_, course.number, course.is_long() ? 0 : int(saved_.setting(Saved::Laps)))) v.facts.push_back(std::move(fact));
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

/// How far: after the course, and for a championship after its choice.
Values Menus::laps_page() const {
    const bool league = race_ == Kind::League;
    const LeagueRules& rules = leagues()[size_t(saved_.league())];
    const auto races = League::courses_of(saved_.league(), places());
    const TrackInfo course = league ? this->course(races.front()) : place(saved_.course());
    const auto weather = lights();
    Values v = titled(weather.empty() ? "Laps" : "Laps and weather", say(league ? rules.title : mode_name(race_)) + (league ? "" : ", " + say(course.name)),
                      course.number, weather.empty() ? Light::Day : light());
    v.screen = "laps";
    for (const Light one : weather) {
        if (one == light()) v.choice = int(v.choices.size());
        v.choices.push_back({say(name_of(one)), "", false});
    }
    v.upper = above_;
    for (int row = 0; row < distances(); ++row) v.rows.push_back({say(distance_name(row)), "", false});
    v.selected = laps_, v.course = v.across = true;
    if (league) {
        v.facts = {{say("Races"), std::to_string(races.size()), "", 0, -1}, {say("Opponents"), say(kLevelNames[size_t(rules.level)]), "", 0, -1},
                   {say("Rain"), say(std::to_string(rules.wet) + (rules.wet == 1 ? " race" : " races")), "", 0, -1}};
        if (rules.dark) v.facts.push_back({say("Night or fog"), say(std::to_string(rules.dark) + (rules.dark == 1 ? " race" : " races")), "", 0, -1});
    } else if (race_ != Kind::Duel) {
        v.facts = best_times(race_, course.number, free_run() ? kNoEnd : laps_ + shortest());
    }
    v.hints = {hint(weather.empty() ? kLeftRight : kArrows, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

Values Menus::garage_page() const {
    const int car = saved_.car();
    const CarInfo& info = kCarList[size_t(car)];
    Values v = titled("Car", say(mode_name(race_)), track(), light());
    v.screen = "garage", v.stage = car, v.facts = car_facts(car);
    if (page_ == Page::Car) {
        for (int n = 0; n < int(kCarList.size()); ++n) v.rows.push_back({kCarList[size_t(n)].name, "", n >= saved_.cars_open()});
        v.selected = car, v.across = true;
        v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
        return v;
    }
    if (setup_) v.facts = parts(own_setup(car, setup_));
    if (page_ == Page::Setups) {
        v.title = say("Setup"), v.over = info.name;
        for (const char* name : kSetupNames) v.rows.push_back({say(name), "", false});
        v.selected = setup_;
        v.hints = {hint(kUpDown, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
        return v;
    }
    v.title = info.name;
    v.choices = {{say("Start"), "", false}, {say("Change setup"), "", false}};
    v.choice = start_;
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

// ---- two players ------------------------------------------------------------
/// One after the other chooses a car, and how to change gears.
Values Menus::duel_page() const {
    const int player = whose_ - 1, car = saved_.duel_car(player);
    Values v = titled("Car", say("Two players") + ", " + saved_.name(player), track(), light());
    v.screen = "garage", v.stage = car, v.facts = car_facts(car);
    v.facts.push_back({say("Transmission"), say(saved_.by_hand(player) ? "Manual" : "Automatic"), "", 0, -1});
    for (int n = 0; n < int(kCarList.size()); ++n) v.rows.push_back({kCarList[size_t(n)].name, "", n >= saved_.cars_open()});
    v.selected = car, v.across = true;
    v.hints = {hint(kLeftRight, "Car"), hint(kUpDown, "Transmission"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

// ---- the championship ---------------------------------------------------------
std::vector<MenuHud::Fact> Menus::races_of(int league) const {
    std::vector<MenuHud::Fact> races;
    for (const int number : League::courses_of(league, places()))
        races.push_back({say("Race " + std::to_string(races.size() + 1)), say(course(number).name), "", 0, -1});
    return races;
}

Values Menus::leagues_page() const {
    const int chosen = saved_.league();
    Values v = titled("Championship", "", League::courses_of(chosen, places()).front(), Light::Day);
    v.screen = "leagues";
    for (int n = 0; n < Saved::kLeagues; ++n) {
        const bool locked = n >= saved_.leagues_open();
        const auto known = known_league(n);
        const std::string races = std::to_string(League::courses_of(n, places()).size());
        const std::string state = known ? "race " + std::to_string(known->race() + 1) + " of " + races : saved_.league_won(n) ? "Won" : races + " races";
        v.rows.push_back({say(leagues()[size_t(n)].name), locked ? "" : say(state), locked});
    }
    v.selected = chosen;
    v.facts = races_of(chosen);
    if (asking_) v.dialog = MenuHud::Dialog{say("Go on with this championship?"), {say("Continue"), say("Start again")}, answer_};
    v.hints = {hint(kUpDown, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

Values Menus::next_race_page() const {
    const TrackInfo course = this->course(track());
    const Light light = league_->light();
    Values v = titled(course.name, say(league_->rules().title) + ", " + say(race_name()), course.number, light);
    v.screen = "league_race", v.course = true;
    v.facts = {{say("Surface"), say(course.surface), "", 0, -1}, {say("Difficulty"), "", "", course.difficulty, -1},
               {say("Conditions"), say(name_of(light)), "", 0, -1}, {say("Distance"), say(std::to_string(league_laps()) + (league_laps() == 1 ? " lap" : " laps")), "", 0, -1}};
    if (league_->race() > 0) {
        const auto table = league_->table();
        const auto own = std::find_if(table.begin(), table.end(), [](const League::Line& line) { return line.driver == 0; });
        v.facts.push_back({say("Standings"), say(kPlaces[own - table.begin()]), say(std::to_string(own->points) + " pts"), 0, -1});
    }
    v.hints = {hint(kEnter, "Continue"), hint(kEscape, "Back")};
    return v;
}

Values Menus::standings_page() const {
    const int races = league_->races(), driven = league_->race();
    Values v = titled("Standings", say(league_->rules().title) + ", " + say(std::to_string(driven) + " of " + std::to_string(races) + " races"), league_->course(driven - 1), Light::Day);
    v.screen = "league_report";
    MenuHud::Table table;
    for (const League::Line& line : league_->table()) {
        if (line.driver == 0) table.selected = int(table.rows.size());
        table.rows.push_back({std::to_string(table.rows.size() + 1), line.driver ? "CP" + std::to_string(line.driver) : saved_.name(), "", std::to_string(line.points), ""});
    }
    v.table = std::move(table);
    if (!league_->over()) v.facts = {{say("Next race"), say(course(track()).name), "", 0, -1}, {say("Conditions"), say(name_of(league_->light())), "", 0, -1}};
    v.hints = {hint(kEnter, "Continue")};
    return v;
}

/// The car that has won the championship, or lost it, stands on the turntable.
Values Menus::league_end_page() const {
    const bool won = league_->won();
    Values v = titled(won ? "Congratulations" : "Better luck next time", say(league_->rules().title), track(), won ? Light::Day : Light::Night);
    v.screen = "league_report", v.stage = saved_.car();
    if (!prize_.empty()) v.facts = {{say("Open now"), say(prize_), "", 0, -1}};
    v.hints = {hint(kEnter, "Continue")};
    return v;
}

Values Menus::tuning_page() const {
    const int car = saved_.car();
    Values v = titled("Setup", std::string(kCarList[size_t(car)].name) + ", " + say(kSetupNames[setup_]), track(), light());
    v.screen = "tuning", v.stage = car;
    v.tiles = parts(edited_);
    v.tiles.push_back({"", say("Save"), "", 0, -1});
    v.tiles.push_back({"", say("Back"), "", 0, -1});
    v.tile = tile_, v.editing = editing_;
    if (editing_) v.hints = {hint(kLeftRight, "Change"), hint(kEnter, "Done")};
    else v.hints = {hint(kArrows, "Choose"), hint(kEnter, "Change"), hint(kEscape, "Back")};
    return v;
}

// ---- keys -------------------------------------------------------------------
Wish Menus::press(Key key, char letter) {
    switch (page_) {
        case Page::Name: return press_name(key, letter);
        case Page::Main: return press_main(key);
        case Page::Settings: press_settings(key); break;
        case Page::Scores: press_scores(key); break;
        case Page::Trial: press_trial(key); break;
        case Page::Laps: press_laps(key); break;
        case Page::Tuning: press_tuning(key); break;
        case Page::Duel: return press_duel(key);
        case Page::Leagues:
        case Page::NextRace:
        case Page::Standings:
        case Page::LeagueEnd: press_league(key); break;
        default: return press_garage(key);
    }
    return {};
}

void Menus::ask_name(int whose) {
    whose_ = whose;
    const std::string known = saved_.name(std::max(whose - 1, 0));
    // One that is there already only has to be confirmed.
    letters_ = known.size() == 3 ? known : "AAA";
    typed_ = whose && known.size() == 3 ? 3 : 0, cursor_ = typed_ ? kDone : 0;
    open(Page::Name);
}

Wish Menus::press_name(Key key, char letter) {
    constexpr int kColumns = 7, kErase = 26;
    const auto write = [&](char c) {
        if (typed_ < 3) letters_[size_t(typed_++)] = c;
        if (typed_ == 3) cursor_ = kDone;
        sound("choose");
    };
    const auto erase = [&] {
        if (typed_ > 0) --typed_, sound("back");
    };
    switch (key) {
        case Key::Left:
        case Key::Right: move(cursor_, step_of(key, Key::Left, Key::Right), kCells, true); break;
        case Key::Up:
        case Key::Down: move(cursor_, kColumns * step_of(key, Key::Up, Key::Down), kCells, true); break;
        case Key::Letter:
            if (letter >= 'A' && letter <= 'Z') write(letter);
            break;
        case Key::Backspace: erase(); break;
        case Key::Enter:
            if (cursor_ == kErase) {
                erase();
            } else if (cursor_ != kDone) {
                write(char('A' + cursor_));
            } else if (typed_ == 3) {
                saved_.name(letters_, std::max(whose_ - 1, 0));
                changed_ = true;
                sound("choose");
                if (whose_ == 1) ask_name(2);
                else open(whose_ == 2 ? Page::Trial : Page::Main);
            }
            break;
        case Key::Escape:
            if (whose_ == 0 && saved_.name().empty()) break;       // nobody drives without a name
            sound("back");
            if (whose_ == 2) ask_name(1);
            else open(whose_ == 1 ? Page::Main : Page::Settings);
            break;
    }
    return {};
}

// ---- the mouse ----------------------------------------------------------------
bool Menus::select(int item) {
    const auto set = [&](auto& choice, int count) {
        if (item < 0 || item >= count || int(choice) == item) return false;
        choice = item;
        sound("move");
        return true;
    };
    const auto keep = [&](int32_t& value, int count) {
        const bool other = set(value, count);
        changed_ |= other;
        return other;
    };
    if (asking_) return set(answer_, 2);
    switch (page_) {
        case Page::Name: return set(cursor_, kCells);
        case Page::Main: return set(card_, kModeCount);
        case Page::Settings: return set(row_, int(choices().size()) + kOtherRows);
        case Page::Scores: return set(field_, 4);
        case Page::Trial: {
            const int before = saved_.course(), open = saved_.courses_open(), n = item >= 0 && item < places() ? item : before;
            if (n < open || n >= Saved::kTracks) go_to(n);
            return saved_.course() != before;
        }
        case Page::Laps: {
            // Below lie the distances, above them the weather.
            const auto weather = lights();
            const int above = item - distances();
            if (above < 0) return above_ = false, set(laps_, distances());
            if (above >= int(weather.size())) return false;
            above_ = true;
            if (weather[size_t(above)] == light()) return false;
            wished_ = weather[size_t(above)];
            sound("move");
            return true;
        }
        case Page::Car: return keep(saved_.car(), saved_.cars_open());
        case Page::Duel: return keep(saved_.duel_car(whose_ - 1), saved_.cars_open());
        case Page::Leagues: return keep(saved_.league(), saved_.leagues_open());
        case Page::Setups: return set(setup_, Saved::kSetups);
        case Page::Start: return set(start_, 2);
        case Page::Tuning: return set(tile_, kTileCount + 2);
        default: return false;
    }
}

void Menus::point(int item) {
    // On its way to the distances the mouse does not change the weather.
    if (page_ == Page::Laps && item >= distances()) return;
    if (!shows() && !editing_) select(item);
}

Wish Menus::click(int item) {
    if (page_ == Page::Laps && item >= distances()) return select(item), Wish{};
    const bool other = select(item);
    if (other && shows()) return {};
    if (other && editing_) editing_ = false;       // another part of the setup
    return press(Key::Enter);
}

std::optional<int> Menus::answered(Key key) {
    if (key == Key::Left || key == Key::Right || key == Key::Up || key == Key::Down) move(answer_, step_of(key, Key::Left, Key::Right) + step_of(key, Key::Up, Key::Down), 2);
    if (key != Key::Escape && key != Key::Enter) return std::nullopt;
    asking_ = false;
    sound(key == Key::Enter ? "choose" : "back");
    return key == Key::Enter ? std::optional(answer_) : std::nullopt;
}

Wish Menus::press_main(Key key) {
    if (asking_) return answered(key) == 0 ? Wish{Wish::Quit, 0} : Wish{};
    switch (key) {
        case Key::Left:
        case Key::Right: move(card_, step_of(key, Key::Left, Key::Right), kModeCount); break;
        case Key::Escape:
            asking_ = true, answer_ = 1;
            sound("choose");
            break;
        case Key::Enter:
            sound("choose");
            if (card_ == kTimeAttack || card_ == kArcade) race_ = card_ == kArcade ? Kind::Arcade : Kind::TimeAttack, open(Page::Trial);
            else if (card_ == kChampionship) open(Page::Leagues);
            else if (card_ == kDuel) race_ = Kind::Duel, ask_name(1);
            else if (card_ == kSettingsCard) row_ = 0, open(Page::Settings);
            break;
        default: break;
    }
    return {};
}

void Menus::press_settings(Key key) {
    const int count = int(choices().size()), other = row_ - count;
    const int by = key == Key::Enter ? 1 : step_of(key, Key::Left, Key::Right);
    if (key == Key::Up || key == Key::Down) {
        move(row_, step_of(key, Key::Up, Key::Down), count + kOtherRows);
    } else if (key == Key::Escape) {
        sound("back");
        open(Page::Main);
    } else if (by && row_ < count) {
        const Choice& c = choices()[size_t(row_)];
        const int size = int(c.values.size());
        saved_.setting(c.number) = (saved_.setting(c.number) + by + size) % size;
        changed_ = true;
        sound("move");
    } else if (by && (other == kMusicRow || other == kSoundsRow)) {
        turn(other == kMusicRow ? Saved::Music : Saved::Sounds, by, key == Key::Enter);
    } else if (key == Key::Enter && other == kNameRow) {
        sound("choose");
        ask_name(0);
    } else if (key == Key::Enter && other == kScoresRow) {
        row_ = field_ = 0;
        sound("choose");
        open(Page::Scores);
    }
}

void Menus::press_scores(Key key) {
    constexpr int kFields = 4, kDistance = 2;
    const int counts[kFields] = {2, 3, Saved::kDistances, places()};
    if (key == Key::Left || key == Key::Right) {
        const int by = step_of(key, Key::Left, Key::Right);
        move(field_, by, kFields);
        // A lap has no distance.
        if (field_ == kDistance && saved_.shown(0)) move(field_, by, kFields);
    } else if (key == Key::Up || key == Key::Down) {
        move(row_, step_of(key, Key::Up, Key::Down), Saved::kLines);
    } else if (key == Key::Enter) {
        int32_t& value = saved_.shown(field_);
        value = (value + 1) % counts[field_];
        if (field_ == kDistance) {
            // Three of them take turns, those of this course.
            const int first = shortest(place(saved_.shown(3)));
            value = value < first || value > first + 2 ? first : value;
        }
        row_ = 0;
        changed_ = true;
        sound("move");
    } else if (key == Key::Escape) {
        row_ = int(choices().size()) + kScoresRow;
        sound("back");
        open(Page::Settings);
    }
}

void Menus::press_trial(Key key) {
    if (key == Key::Left || key == Key::Right) {
        const int now = saved_.course(), by = step_of(key, Key::Left, Key::Right), open = saved_.courses_open();
        if (now == open - 1 && by > 0) go_to(guests_.empty() ? now : int(Saved::kTracks));
        else if (now == Saved::kTracks && by < 0) go_to(open - 1);
        else go_to(std::clamp(now + by, 0, now < Saved::kTracks ? open - 1 : places() - 1));
    } else if (key == Key::Enter) {
        sound("choose");
        ask_laps();
    } else if (key == Key::Escape) {
        sound("back");
        open(Page::Main);
    }
}

/// The distance of the last race lies below the marker, and on a long course the shortest.
void Menus::ask_laps() {
    laps_ = shortest() == 0 ? 0 : saved_.setting(Saved::Laps) - 1;
    above_ = false;
    open(Page::Laps);
}

std::vector<Light> Menus::lights() const {
    std::vector<Light> all;
    if (race_ == Kind::League) return all;
    for (int n = 0; n < int(Light::Count); ++n)
        if (has(place(saved_.course()).number, Light(n))) all.push_back(Light(n));
    return all.size() > 1 ? all : std::vector<Light>{};
}

void Menus::press_laps(Key key) {
    const bool league = race_ == Kind::League;
    const auto weather = lights();
    if (key == Key::Up || key == Key::Down) {
        const bool above = !weather.empty() && key == Key::Up;
        if (std::exchange(above_, above) != above) sound("move");
    } else if ((key == Key::Left || key == Key::Right) && above_) {
        int one = int(std::find(weather.begin(), weather.end(), light()) - weather.begin());
        move(one, step_of(key, Key::Left, Key::Right), int(weather.size()));
        wished_ = weather[size_t(one)];
    } else if (key == Key::Left || key == Key::Right) {
        move(laps_, step_of(key, Key::Left, Key::Right), distances());
    } else if (key == Key::Escape) {
        sound("back");
        open(league ? Page::Leagues : Page::Trial);
        if (league) race_ = Kind::TimeAttack;
    } else if (key == Key::Enter) {
        sound("choose");
        if (!free_run() && shortest() == 1) saved_.setting(Saved::Laps) = laps_ + 1, changed_ = true;
        whose_ = 1;
        if (!league) return open(race_ == Kind::Duel ? Page::Duel : Page::Car);
        league_.emplace(int(saved_.league()), kLapCounts[laps_ + 1], seed_, places());
        saved_.league_notes(saved_.league()) = league_->notes();
        open(Page::NextRace);
    }
}

Wish Menus::press_garage(Key key) {
    const int sideways = step_of(key, Key::Left, Key::Right);
    switch (page_) {
        case Page::Car:
            if (sideways) choose(saved_.car(), sideways, saved_.cars_open());
            if (saved_.car() >= 4) setup_ = 0;
            if (key == Key::Enter) {
                sound("choose");
                // Against opponents all cars are as they were built.
                if (setups() == 1) return race_wish();
                open(Page::Setups);
            }
            if (key == Key::Escape) sound("back"), open(race_ == Kind::League ? Page::NextRace : Page::Laps);
            break;
        case Page::Setups:
            if (key == Key::Up || key == Key::Down) move(setup_, step_of(key, Key::Up, Key::Down), Saved::kSetups);
            if (key == Key::Enter) {
                sound("choose"), start_ = 0;
                if (setup_ == 0) return race_wish();
                open(Page::Start);               // of his own ones a player may want to change one first
            }
            if (key == Key::Escape) sound("back"), open(Page::Car);
            break;
        default:
            if (sideways) move(start_, sideways, 2);
            if (key == Key::Escape) sound("back"), open(Page::Setups);
            if (key == Key::Enter) {
                sound("choose");
                if (start_ == 0) return race_wish();
                edited_ = own_setup(saved_.car(), setup_);
                tile_ = 0, editing_ = false;
                open(Page::Tuning);
            }
    }
    return {};
}

Wish Menus::press_duel(Key key) {
    const int player = whose_ - 1;
    if (key == Key::Left || key == Key::Right) choose(saved_.duel_car(player), step_of(key, Key::Left, Key::Right), saved_.cars_open());
    if (key == Key::Up || key == Key::Down) choose(saved_.by_hand(player), step_of(key, Key::Up, Key::Down), 2);
    if (key == Key::Escape) {
        sound("back");
        if (whose_ == 2) whose_ = 1;
        else open(Page::Laps);
    } else if (key == Key::Enter) {
        sound("choose");
        whose_ = 3 - whose_;
        if (whose_ == 1) return race_wish();
    }
    return {};
}

void Menus::press_league(Key key) {
    const auto leave = [this] { league_.reset(), race_ = Kind::TimeAttack, open(Page::Leagues); };
    if (page_ == Page::Leagues) {
        const int chosen = saved_.league();
        if (asking_) {
            const auto answer = answered(key);
            if (answer == 0) race_ = Kind::League, league_ = known_league(chosen), open(Page::NextRace);
            if (answer == 1) race_ = Kind::League, ask_laps();
            return;
        }
        if (key == Key::Up || key == Key::Down) choose(saved_.league(), step_of(key, Key::Up, Key::Down), saved_.leagues_open());
        if (key == Key::Escape) sound("back"), open(Page::Main);
        if (key != Key::Enter) return;
        sound("choose");
        if (known_league(chosen)) asking_ = true, answer_ = 0;
        else race_ = Kind::League, ask_laps();
    } else if (page_ == Page::NextRace) {
        // What has been driven so far is safe.
        if (key == Key::Escape) sound("back"), leave();
        if (key == Key::Enter) sound("choose"), open(Page::Car);
    } else if (key == Key::Enter || key == Key::Escape) {
        sound("choose");
        if (page_ == Page::Standings) open(league_->over() ? Page::LeagueEnd : Page::NextRace);
        else leave();
    }
}

void Menus::raced(const std::vector<int>& order) {
    league_->enter(order);
    const int number = league_->number(), leagues_before = saved_.leagues_open(), cars_before = saved_.cars_open();
    prize_.clear();
    if (league_->won()) {
        saved_.win_league(number);
        if (saved_.cars_open() > cars_before) prize_ = kCarList.back().name;
        if (saved_.leagues_open() > leagues_before) saved_.league() = number + 1, prize_ = leagues()[size_t(number) + 1].title;
    }
    saved_.league_notes(number) = league_->over() ? LeagueNotes{} : league_->notes();
    changed_ = true;
    open(Page::Standings);
}

void Menus::press_tuning(Key key) {
    constexpr int kAcross = 2, kAll = kTileCount + 2;
    if (editing_) {
        const Tile& tile = kTiles[tile_];
        const int by = step_of(key, Key::Left, Key::Right) + step_of(key, Key::Down, Key::Up);
        if (by) move(edited_[size_t(tile.place)], by, tile.count);
        if (key == Key::Enter || key == Key::Escape) editing_ = false, sound("choose");
        return;
    }
    if (key == Key::Left || key == Key::Right) {
        move(tile_, step_of(key, Key::Left, Key::Right), kAll);
    } else if (key == Key::Up || key == Key::Down) {
        const int next = tile_ + kAcross * step_of(key, Key::Up, Key::Down);
        if (next >= 0 && next < kAll) move(tile_, next - tile_, kAll);
    } else if (key == Key::Enter && tile_ < kTileCount) {
        editing_ = true;
        sound("choose");
    } else if (key == Key::Enter || key == Key::Escape) {
        const bool keep = key == Key::Enter && tile_ == kSaveTile;
        if (keep) {
            for (int place = 0; place < 6; ++place) saved_.part(saved_.car(), setup_, place) = edited_[size_t(place)];
            changed_ = true;
        }
        sound(keep ? "choose" : "back");
        open(Page::Start);
    }
}

}  // namespace rally
