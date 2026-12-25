// SPDX-License-Identifier: GPL-3.0-only
#include "menus.hpp"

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
                           {"cup", "Championship", "Four leagues, race after race"},
                           {"clock", "Time attack", "Alone against the clock"},
                           {"players", "Two players", "Two cars on a split screen"},
                           {"gear", "Settings", "Gearbox, laps, opponents, sound and high scores"}};
constexpr int kArcade = 0, kTimeAttack = 2, kSettingsCard = 4, kModeCount = 5;

struct Choice {
    int number;                       // see Saved::Setting
    const char* text;
    std::vector<const char*> values;
};
const std::vector<Choice>& choices() {
    static const std::vector<Choice> all{
        {Saved::Transmission, "Transmission", {"Automatic", "Manual"}},
        {Saved::Laps, "Laps", {"1", "3", "5", "10"}},
        {Saved::Opponents, "Arcade opponents", {"Rookie", "Normal", "Pro"}},
        {Saved::TwoPlayerOpponents, "Multiplayer opponents", {"Off", "On"}},
        {Saved::GhostCar, "Ghost car in time attack", {"On", "Off"}},
        {Saved::Damages, "Damage", {"Off", "On"}},
        {Saved::Music, "Music", {"On", "Off"}}};
    return all;
}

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

Values titled(const char* title, const std::string& over, int track, bool night) {
    Values v;
    v.title = say(title), v.over = over, v.track = track, v.night = night;
    return v;
}

int step_of(Key key, Key less, Key more) { return key == less ? -1 : key == more ? 1 : 0; }

}  // namespace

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
        case Page::Tuning: return tuning_page();
        default: return garage_page();
    }
}

Values Menus::name_page() const {
    Values v = titled("Your name", "", track(), true);
    v.screen = "name";
    MenuHud::Grid grid;
    grid.cursor = cursor_, grid.typed = typed_;
    for (size_t n = 0; n < 3; ++n) grid.letters[n] = std::string(1, letters_[n]);
    v.grid = grid;
    v.hints = {hint(kArrows, "Choose"), hint(kEnter, "Take over"), hint({"letters"}, "Type")};
    return v;
}

Values Menus::main_page() const {
    Values v = titled("Main menu", "", track(), true);
    v.screen = "main";
    for (const Mode& mode : kModes) v.cards.push_back({mode.icon, say(mode.text), say(mode.note)});
    v.selected = card_;
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Quit")};
    if (asking_) v.dialog = MenuHud::Dialog{say("Exit Screamer Rally?"), {say("Yes"), say("No")}, answer_};
    return v;
}

Values Menus::settings_page() const {
    Values v = titled("Settings", "", track(), true);
    v.screen = "settings";
    for (const Choice& c : choices()) v.rows.push_back({say(c.text), say(c.values[size_t(saved_.setting(c.number))]), false});
    v.rows.push_back({say("Name"), saved_.name(), false});
    v.rows.push_back({say("High scores"), say("Show"), false});
    v.selected = row_;
    v.hints = {hint(kUpDown, "Choose"), hint(kEnter, "Change"), hint(kEscape, "Back")};
    return v;
}

Values Menus::scores_page() const {
    const int lap = saved_.shown(0), mode = saved_.shown(1), distance = saved_.shown(2), place = saved_.shown(3);
    const TrackInfo& course = kTrackList[size_t(place)];
    Values v = titled("High scores", "", course.number, true);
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

Values Menus::trial_page() const {
    const int chosen = saved_.course(), open = saved_.courses_open();
    const TrackInfo& course = kTrackList[size_t(chosen)];
    const bool clock = race_ == Kind::TimeAttack;
    const int distance = clock ? 1 : saved_.setting(Saved::Laps);
    Values v = titled("Track", say(clock ? "Time attack" : "Arcade"), course.number, false);
    v.screen = "trial";
    for (int n = 0; n < int(kTrackList.size()); ++n) v.rows.push_back({say(kTrackList[size_t(n)].name), "", n >= open});
    v.selected = chosen, v.course = v.across = true;
    v.facts = {{say("Surface"), say(course.surface), "", 0, -1}, {say("Difficulty"), "", "", course.difficulty, -1}};
    const auto best = [&](const std::string& label, const BestTime& time) {
        v.facts.push_back({label, clock_text(time.seconds), time.name, 0, -1});
    };
    best(say("Best time") + ", " + say(kLapWords[distance]), saved_.totals(race_, course.number, distance).front());
    best(say("Best lap"), saved_.laps(race_, course.number).front());
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

Values Menus::garage_page() const {
    const int car = saved_.car();
    const CarInfo& info = kCarList[size_t(car)];
    Values v = titled("Car", say(race_ == Kind::TimeAttack ? "Time attack" : "Arcade"), track(), false);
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
    v.choices = {{say("3 laps"), "", false}, {say("Free run"), "", false}};
    if (setup_) v.choices.push_back({say("Change setup"), "", false});
    v.choice = start_;
    v.hints = {hint(kLeftRight, "Choose"), hint(kEnter, "Select"), hint(kEscape, "Back")};
    return v;
}

Values Menus::tuning_page() const {
    const int car = saved_.car();
    Values v = titled("Setup", std::string(kCarList[size_t(car)].name) + ", " + say(kSetupNames[setup_]), track(), false);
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
        case Page::Tuning: press_tuning(key); break;
        default: return press_garage(key);
    }
    return {};
}

Wish Menus::press_name(Key key, char letter) {
    constexpr int kColumns = 7, kErase = 26, kDone = 27, kCells = 28;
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
                saved_.name(letters_);
                changed_ = true;
                sound("choose");
                open(Page::Main);
            }
            break;
        case Key::Escape:
            if (!saved_.name().empty()) sound("back"), open(Page::Settings);
            break;
    }
    return {};
}

Wish Menus::press_main(Key key) {
    if (asking_) {
        if (key == Key::Left || key == Key::Right || key == Key::Up || key == Key::Down) move(answer_, step_of(key, Key::Left, Key::Right) + step_of(key, Key::Up, Key::Down), 2);
        if (key == Key::Escape || key == Key::Enter) {
            asking_ = false;
            sound(key == Key::Enter && answer_ == 0 ? "choose" : "back");
            if (key == Key::Enter && answer_ == 0) return {Wish::Quit, 0, 0};
        }
        return {};
    }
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
            else if (card_ == kSettingsCard) row_ = 0, open(Page::Settings);
            else return {Wish::Old, 0, card_};
            break;
        default: break;
    }
    return {};
}

void Menus::press_settings(Key key) {
    const int count = int(choices().size()), name = count, scores = count + 1;
    const int by = key == Key::Enter ? 1 : step_of(key, Key::Left, Key::Right);
    if (key == Key::Up || key == Key::Down) {
        move(row_, step_of(key, Key::Up, Key::Down), count + 2);
    } else if (key == Key::Escape) {
        sound("back");
        open(Page::Main);
    } else if (by && row_ < count) {
        const Choice& c = choices()[size_t(row_)];
        const int size = int(c.values.size());
        saved_.setting(c.number) = (saved_.setting(c.number) + by + size) % size;
        changed_ = true;
        sound("move");
    } else if (key == Key::Enter && row_ == name) {
        letters_ = saved_.name() + std::string(3 - std::min<size_t>(saved_.name().size(), 3), 'A');
        typed_ = cursor_ = 0;
        sound("choose");
        open(Page::Name);
    } else if (key == Key::Enter && row_ == scores) {
        row_ = field_ = 0;
        sound("choose");
        open(Page::Scores);
    }
}

void Menus::press_scores(Key key) {
    constexpr int kFields = 4, kCounts[kFields] = {2, 3, 4, 7}, kDistance = 2;
    if (key == Key::Left || key == Key::Right) {
        const int by = step_of(key, Key::Left, Key::Right);
        move(field_, by, kFields);
        // A lap has no distance.
        if (field_ == kDistance && saved_.shown(0)) move(field_, by, kFields);
    } else if (key == Key::Up || key == Key::Down) {
        move(row_, step_of(key, Key::Up, Key::Down), Saved::kLines);
    } else if (key == Key::Enter) {
        int32_t& value = saved_.shown(field_);
        value = (value + 1) % kCounts[field_];
        row_ = 0;
        changed_ = true;
        sound("move");
    } else if (key == Key::Escape) {
        row_ = int(choices().size()) + 1;
        sound("back");
        open(Page::Settings);
    }
}

void Menus::press_trial(Key key) {
    if (key == Key::Left || key == Key::Right) {
        choose(saved_.course(), step_of(key, Key::Left, Key::Right), saved_.courses_open());
    } else if (key == Key::Enter) {
        sound("choose");
        open(Page::Car);
    } else if (key == Key::Escape) {
        sound("back");
        open(Page::Main);
    }
}

Wish Menus::press_garage(Key key) {
    const int sideways = step_of(key, Key::Left, Key::Right);
    switch (page_) {
        case Page::Car:
            if (sideways) choose(saved_.car(), sideways, saved_.cars_open());
            if (saved_.car() >= 4) setup_ = 0;
            if (key == Key::Enter) {
                sound("choose"), start_ = 0;
                // Against opponents all cars are as they were built.
                if (race_ == Kind::Arcade) return {Wish::Race, kLapCounts[saved_.setting(Saved::Laps)], 0};
                open(setups() > 1 ? Page::Setups : Page::Start);
            }
            if (key == Key::Escape) sound("back"), open(Page::Trial);
            break;
        case Page::Setups:
            if (key == Key::Up || key == Key::Down) move(setup_, step_of(key, Key::Up, Key::Down), Saved::kSetups);
            if (key == Key::Enter) sound("choose"), start_ = 0, open(Page::Start);
            if (key == Key::Escape) sound("back"), open(Page::Car);
            break;
        default:
            if (sideways) move(start_, sideways, setup_ ? 3 : 2);
            if (key == Key::Escape) sound("back"), open(setups() > 1 ? Page::Setups : Page::Car);
            if (key == Key::Enter) {
                sound("choose");
                if (start_ < 2) return {Wish::Race, start_ == 0 ? 3 : 0, 0};
                edited_ = own_setup(saved_.car(), setup_);
                tile_ = 0, editing_ = false;
                open(Page::Tuning);
            }
    }
    return {};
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
