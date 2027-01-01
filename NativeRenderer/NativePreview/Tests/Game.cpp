// SPDX-License-Identifier: GPL-3.0-only
// The whole game core without a screen: from a name to a record, and once more against the ghost.
// The computer's driver sits at the keys. Game LIBRARY SOUNDS EMPTY-FOLDER
#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>
#include "RallyDust.hpp"
#include "drive.hpp"
#include "game.hpp"
#include "race.hpp"
using namespace rally;

struct Robot {
    std::string folder;
    Game game;
    double now = 100;
    Picture last;
    int race = 0;
    float foot[2] = {};                         // of the driver for each player, see Car
    double gap = 0, loudest = 0, loud = 0;      // the largest gap to somebody else, and what was heard
    bool replayed = false;
    std::map<long, Vec3> way;                   // where the player's car was after each step

    Robot(const std::string &library, const std::string &sounds, const std::string &own)
        : folder(own), game({library, own + "/CHOICE.DAT", own + "/Drives", sounds}, 44100) { look(.1); }

    void look(double seconds) {
        for (const double end = now + seconds; now < end; now += 1 / 60.) {
            game.advance(now);
            for (auto &picture : game.take_pictures()) {
                assert(picture.at >= last.at || picture.race != last.race);
                if (picture.race && picture.race != race) game.on_screen(race = picture.race);
                for (const auto &hud : picture.huds) if (hud.gapShown) gap = std::max(gap, std::fabs(double(hud.gap)));
                for (const auto &thing : picture.scene.things)
                    if (picture.race && thing.id == car_name(0)) way[std::lround(picture.clock / kTick)] = thing.place;
                replayed |= !picture.huds.empty() && !picture.huds[0].camera.empty();
                last = std::move(picture);
            }
            std::vector<float> left(735), right(735);
            game.mixer().render(left.data(), right.data(), 735);
            loud = 0;
            for (const float v : left) {
                assert(std::isfinite(v) && std::fabs(v) <= 1);
                loud = std::max(loud, std::fabs(double(v)));
            }
            loudest = std::max(loudest, loud);
        }
    }
    void tap(const char *key) { game.key(key, true); look(.05); game.key(key, false); look(.05); }
    const MenuHud::Values &page() const { assert(last.page); return *last.page; }
    std::string chosen() const {
        const auto &p = page();
        if (p.dialog) return p.dialog->options[size_t(p.dialog->selected)];
        const auto n = size_t(std::max(p.selected, 0)), c = size_t(std::max(p.choice, 0));
        return n < p.cards.size() ? p.cards[n].text : n < p.rows.size() ? p.rows[n].text : c < p.choices.size() ? p.choices[c].text : "";
    }
    void choose(const std::string &text, const char *further = "right") {
        for (int n = 0; n < 8 && chosen() != text; ++n) tap(further);
        if (chosen() != text) printf("%s instead of %s\n", chosen().c_str(), text.c_str());
        assert(chosen() == text);
        tap("enter");
    }
    // The driver of the computer decides, the keys follow: the arrows for the first player, letters for the other one.
    void drive(double most) {
        const char *const keys[2][4] = {{"left", "right", "up", "down"}, {"a", "d", "w", "s"}};
        foot[0] = foot[1] = 0;
        double decided = -1;                    // he thinks once in every step of the race, however many pictures there are
        for (const double end = now + most; now < end && game.racing();) {
            look(1 / 60.);
            const Race *r = game.race();
            if (r && r->clock() == decided) continue;
            if (r) decided = r->clock();
            for (size_t n = 0; r && n < r->players().size(); ++n) {
                if (r->finished(n)) continue;
                Car copy = r->car(n);
                Car *alone[] = {&copy};
                Step step(r->course(), kMovement, kTick);
                step.started = r->started();
                copy.foot = foot[n];
                drive_by_computer(copy, 0, alone, step, r->clock(), false);
                foot[n] = copy.foot;
                const float turn = copy.steer / copy.data->max_steer;
                game.key(keys[n][0], turn > .08f);
                game.key(keys[n][1], turn < -.08f);
                game.key(keys[n][2], copy.throttle > .3f);
                game.key(keys[n][3], copy.brake > .2f);
                if (copy.data->automatic) continue;
                const float turns = copy.rpm / copy.data->max_rpm;
                const bool moves = int(now * 5) % 2;          // the lever has to come back in between
                game.key(n ? "2" : "rshift", moves && turns > .9f);
                game.key(n ? "1" : "ctrl", moves && turns < .4f && copy.gear > 1);
            }
        }
        for (const auto &hand : keys)
            for (const char *key : hand) game.key(key, false);
    }
    std::string fact(const std::string &label) const {
        for (const auto &f : page().facts) if (f.label == label) return f.value;
        return "";
    }
};

// Every number of a race of six cars with all their damage, to the last bit. The driving model was
// compared with the original on another computer. The same sum means that this one calculates alike.
// In an arcade race the opponents drive their cars as they were built, in all others they prepare them.
uint64_t sum_of_a_race(const std::string &library, bool arcade) {
    const auto course = Course::load(library + "/course-0/course.rally");
    const Garage garage = Garage::load(library + "/cars/cars.rally");
    Race::Options options;
    options.opponents = {0, 1, 2, 3, 4};
    options.demo = options.damages = true;
    options.arcade = arcade;
    Race race(*course, garage, options, Records{});
    uint64_t sum = 14695981039346656037u;
    for (int step = 0; step < 2000; ++step) {
        race.step({});
        for (const Racer &racer : race.racers()) {
            const Motion &m = racer.car.now;
            for (const float v : {m.place.x, m.place.y, m.place.z, m.heading, m.pitch, m.roll, m.speed, racer.car.rpm, racer.car.steer})
                sum = (sum ^ std::bit_cast<uint32_t>(v)) * 1099511628211u;
        }
    }
    return sum;
}

// Every tyre that carries stands on the road, pressed a little flat, whatever the body does above it.
void wheels(const std::string &library) {
    const auto course = Course::load(library + "/course-0/course.rally");
    const Garage garage = Garage::load(library + "/cars/cars.rally");
    Race::Options options;
    options.opponents = {0, 1, 2, 3, 4};
    options.demo = true;
    Race race(*course, garage, options, Records{});
    size_t standing = 0, hanging = 0;
    while (race.clock() < 40) {
        race.step({});
        for (const Racer &racer : race.racers()) {
            const Model &model = garage.models[size_t(racer.model)];
            const Thing car = car_thing("car", racer.model, model, racer.pose);
            for (int i = 0; i < kCorners; ++i) {
                const auto part = std::find_if(car.parts.begin(), car.parts.end(), [&](const Part &p) { return p.slot == model.wheel_part[i]; });
                assert(part != car.parts.end() && part->wheel);
                const Vec3 at = part->place;
                const auto &t = car.turn;
                const Vec3 hub = car.place + Vec3{t[0] * at.x + t[1] * at.y + t[2] * at.z, t[3] * at.x + t[4] * at.y + t[5] * at.z, t[6] * at.x + t[7] * at.y + t[8] * at.z};
                const auto road = course->footing({int(hub.x), int(hub.z)});
                const float rise = racer.pose.rise[size_t(i)];
                assert(rise >= -racer.data.spring_range[i] && rise <= 50);
                if (!road || !racer.car.now.wheel[i].carries || std::fabs(rise) > 29) { ++hanging; continue; }
                const float under = hub.y - model.hub[i].y - road->height;
                assert(under > -6 && under < -2);
                ++standing;
            }
        }
    }
    printf("tyres: %zu times on the road, %zu times above it\n", standing, hanging);
    assert(standing > 20 * hanging);
}

// A ghost of the first versions still drives. Its wheels did not stand on the road, so they stay in their places.
void first_ghost(const std::string &folder) {
    const std::string path = folder + "/first.drive";
    BestDrive drive;
    drive.lap = 61.5, drive.ghost.model = 3, drive.ghost.total = 190.25, drive.ghost.sectors = {12.5, 25};
    for (int n = 0; n < 3; ++n) {
        Pose pose;
        pose.place = {float(n), 2, 3}, pose.heading = 1.5f, pose.steer = .25f, pose.state = kBraking, pose.way = .125f * float(n);
        pose.rise.fill(9), pose.turn.fill(.5f), pose.spin.fill(-.75f);
        drive.ghost.poses.push_back(pose);
    }
    assert(save_drive(path, drive));
    const auto same = load_drive(path);
    assert(same && same->ghost.poses.size() == 3 && same->ghost.poses[2].rise[3] == 9 && same->ghost.poses[2].place.x == 2);
    // The same in the old order: three numbers for a shadow before the wheels, and another meaning of four.
    std::vector<char> bytes;
    { std::ifstream file(path, std::ios::binary); bytes.assign(std::istreambuf_iterator<char>(file), {}); }
    const size_t head = bytes.size() - 3 * sizeof(Pose), before = offsetof(Pose, turn);
    std::vector<char> old(bytes.begin(), bytes.begin() + long(head));
    old[3] = '1';
    const uint32_t size = sizeof(Pose) + 12;
    std::copy_n(reinterpret_cast<const char *>(&size), 4, old.begin() + 4);
    for (size_t n = 0; n < 3; ++n) {
        const auto pose = bytes.begin() + long(head + n * sizeof(Pose));
        old.insert(old.end(), pose, pose + long(before));
        old.insert(old.end(), 12, 1);
        old.insert(old.end(), pose + long(before), pose + long(sizeof(Pose)));
    }
    { std::ofstream(path, std::ios::binary).write(old.data(), long(old.size())); }
    const auto first = load_drive(path);
    assert(first && first->lap == 61.5 && first->ghost.total == 190.25 && first->ghost.sectors.size() == 2 && first->ghost.poses.size() == 3);
    const Pose &last = first->ghost.poses[2];
    assert(last.place.x == 2 && last.heading == 1.5f && last.steer == .25f && last.turn[1] == .5f && last.spin[2] == -.75f);
    assert(last.rise[0] == 0 && last.state == kBraking && last.way == .25f);
    std::remove(path.c_str());
}

// What the wheels throw up: it moves smoothly between the steps, and whoever draws it gets only what there is to see.
void dust(const std::string &library) {
    const auto course = Course::load(library + "/course-0/course.rally");
    const Garage garage = Garage::load(library + "/cars/cars.rally");
    Race::Options options;
    options.demo = true;
    Race race(*course, garage, options, Records{});
    size_t clouds = 0, clods = 0, smoke = 0, most = 0;
    while (race.clock() < 40) {
        race.step({});
        most = std::max(most, race.grains().size());
        for (const Grain &g : race.grains()) {
            assert(g.born <= race.clock() && race.clock() - g.born <= g.lasts + 2 * kTick && g.lasts > 0 && g.lasts < 2);
            if (g.born <= race.clock() - kTick) continue;
            (g.cloud() ? g.color == 0xd6d8da ? smoke : clouds : clods) += 1;
            assert(g.look == Grain::kDust || g.look == Grain::kEarth);      // there is no snow on this course
            // A clod comes down where it left the ground, a cloud grows and stays in the air.
            const Vec3 end = g.place_at(g.born + g.lasts);
            if (!g.cloud()) assert(std::fabs(end.y - g.place.y) < 1);
            else assert(end.y > g.place.y && g.size_at(g.born + g.lasts) > g.size);
            for (double t = g.born; t < g.born + g.lasts; t += 1 / 60.) {
                const Vec3 way = g.place_at(t + 1 / 60.) - g.place_at(t);
                assert(std::hypot(way.x, way.y, way.z) < std::hypot(g.speed.x, g.speed.y, g.speed.z) / 60 + 30);
            }
        }
        const Eye eye = eye_of(race.camera().pose());
        const Vec3 ahead{-eye.turn[2], -eye.turn[5], -eye.turn[8]};
        const auto air = RallyDust::seen(race.grains(), race.clock() - .4 * kTick, eye.place, ahead);
        assert(air.clouds <= air.grains.size() && air.grains.size() <= race.grains().size());
        float before = 1e9f;
        for (size_t n = 0; n < air.grains.size(); ++n) {
            const auto &one = air.grains[n];
            const float distance = one.place[0] * ahead.x + one.place[1] * ahead.y + one.place[2] * ahead.z;
            if (n == air.clouds) before = 1e9f;
            assert(distance <= before + .1f && distance >= RallyDust::nearest);      // the farthest first
            before = distance;
            for (const float part : one.color) assert(part >= 0 && part <= 1);
            assert(one.look[0] < float(n < air.clouds ? 2 * RallyDust::clouds : 2 * RallyDust::clods));
        }
    }
    printf("dust: %zu clouds, %zu of smoke, %zu clods, at most %zu at once\n", clouds, smoke, clods, most);
    assert(clouds > 100 && clods > 10 && most < Dust::most);
}

// In the rain every road holds less, whoever drives, and water flies instead of dust. A dry road is what it always was.
void rain(const std::string &library) {
    const auto course = Course::load(library + "/course-0/course.rally");
    const Garage garage = Garage::load(library + "/cars/cars.rally");
    std::set<int> roads;
    const auto drive = [&](bool falls, double seconds) {
        Race::Options options;
        options.opponents = {0, 1, 2, 3, 4};
        options.demo = true, options.rain = falls;
        auto race = std::make_unique<Race>(*course, garage, options, Records{});
        size_t spray = 0, dust = 0;
        while (race->clock() < seconds) {
            race->step({});
            for (const Racer &racer : race->racers())
                for (const Wheel &wheel : racer.car.now.wheel) roads.insert(wheel.road);
            for (const Grain &g : race->grains()) spray += g.look == Grain::kSpray, dust += g.look == Grain::kDust;
        }
        assert(race->rains() == falls && race->wet() == float(falls) && (spray > 1000) == falls && (dust > 1000) != falls);
        double way = 0;
        for (const Racer &racer : race->racers()) way += racer.car.progress.distance;
        return std::pair(way, std::move(race));
    };
    const auto [dry, sunny] = drive(false, 60);
    const auto [wet, race] = drive(true, 60);
    printf("six cars in a minute: %.0f m dry, %.0f m in the rain\n", dry / kMetre, wet / kMetre);
    assert(wet != dry && wet > .7 * dry && wet < 1.05 * dry);       // this course has hardly a bend that needs a good road
    Step step(*course, kMovement, kTick);
    assert(!roads.empty());
    // The same share of the grip goes on every ground: a good part of what holds a car sideways, little of what pulls and brakes it.
    // But nothing gets more slippery than the snow in Sweden, which holds 1, and what holds less when it is dry stays as it is.
    for (const int road : roads)
        for (int tyres = 0; tyres < 3; ++tyres) {
            const float dry = course->kind(road).grip[tyres], least = std::min(dry, 1.0f);
            step.wet = 0;
            assert(step.grip(road, tyres) == dry && step.pull(road, tyres) == dry);
            step.wet = 1;
            const float holds = step.grip(road, tyres), pulls = step.pull(road, tyres);
            assert(holds >= least && pulls >= least && holds <= pulls && pulls <= dry);
            assert(holds == least || (holds > .7f * dry && holds < .85f * dry));
            assert(pulls == least || (pulls > .9f * dry && pulls < dry));
        }
    // It stops, and the road dries. Later it gets wet again.
    race->rain(false);
    for (int n = 0; n < 20 / kTick; ++n) race->step({});
    assert(race->wet() > 0 && race->wet() < 1);
    for (int n = 0; n < 25 / kTick; ++n) race->step({});
    assert(race->wet() == 0);
    race->rain(true);
    for (int n = 0; n < 16 / kTick; ++n) race->step({});
    assert(race->wet() == 1);
    for (int number = 0; number < 12; ++number)
        assert(has(number, Light::Day) && has(number, Light::Night) == (number != 6) && has(number, Light::Rain) == (number != 1 && number != 5 && number != 6 && number != 8));
}

// A course with notes that nobody can hear gets some from its line: here both ends of an oval.
void notes(const std::string &library) {
    const auto written = Course::load(library + "/course-0/course.rally"), made = Course::load(library + "/course-6/course.rally");
    assert(written->notes().size() == 2 && written->notes()[0].turn == Turn::Left && written->notes()[1].turn == Turn::HardRight);
    assert(made->notes().size() == 2 && made->notes()[0].turn == made->notes()[1].turn);
    assert(made->notes()[0].turn == Turn::HardLeft || made->notes()[0].turn == Turn::HardRight);
    for (const Note &note : made->notes()) printf("a note at %.0f %.0f: %d\n", note.x, note.z, int(note.turn));
}

// Who wins a championship gets the next one: first all courses, at last the fifth car. Without a race, only the pages.
void championships() {
    Saved saved;
    saved.name("MAX");
    Menus menus(saved);
    assert(saved.leagues_open() == 1 && saved.courses_open() == 3 && saved.cars_open() == 4);
    menus.press(Key::Left);
    menus.press(Key::Enter);
    const std::vector<std::string> prizes{"Medium championship", "Hard championship", "Shield"};
    for (int number = 0; number < 3; ++number) {
        assert(menus.page().screen == "leagues" && menus.page().selected == number && !menus.league());
        // Once it is lost, which opens nothing, then it is won.
        for (const bool wins : {false, true}) {
            menus.press(Key::Enter);
            assert(menus.page().screen == "laps" && menus.page().rows.size() == 3);
            menus.press(Key::Enter);
            while (menus.page().screen == "league_race") {
                assert(menus.league()->laps() == 3 && menus.track() == menus.page().track);
                menus.raced(wins ? std::vector<int>{0, 1, 2, 3, 4, 5} : std::vector<int>{1, 2, 3, 4, 5, 0});
                assert(menus.page().screen == "league_report" && menus.page().table->selected == (wins ? 0 : 4) && !menus.won());
                menus.press(Key::Enter);
            }
            assert(menus.won() == wins && menus.page().stage >= 0 && menus.page().facts.size() == size_t(wins));
            if (wins) assert(menus.page().facts[0].value == prizes[size_t(number)]);
            menus.press(Key::Enter);
            assert(menus.page().rows[size_t(number)].value == (wins ? "Won" : std::to_string(number ? 4 + 3 * (number - 1) : 4) + " races"));
        }
        assert(saved.leagues_open() == std::min(number + 2, 3) && saved.courses_open() == 7 && saved.cars_open() == (number == 2 ? 5 : 4));
    }
}

// On a course of several kilometres one lap is a race. Its page tells how long and how high it is.
void long_courses() {
    std::ofstream(std::filesystem::temp_directory_path() / "guests.txt") << "7\t4\t2\tRing\tAsphalt\tAnother game\n8\t3\t3\tPass\tGravel\tOurs\t5770\t1450\n";
    const auto guests = guests_in(std::filesystem::temp_directory_path());
    assert(guests.size() == 2 && !guests[0].info().is_long() && guests[1].info().is_long() && guests[0].climb == 0 && guests[1].climb == 1450);
    Saved saved;
    saved.name("MAX");
    Menus menus(saved, guests);
    const auto choose = [&](const std::string &text) {
        const auto rows = menus.page().rows;
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto &r) { return r.text == text; });
        assert(row != rows.end());
        for (size_t n = 0; n < rows.size() && menus.page().selected != int(row - rows.begin()); ++n) menus.press(Key::Right);
        assert(menus.page().selected == int(row - rows.begin()));
    };
    const auto distances = [&] {
        std::string all;
        for (const auto &row : menus.page().rows) all += row.text + (row.text == "Free run" ? "" : ", ");
        return all;
    };
    const auto laps_of_the_race = [&] {
        for (int n = 0; n < 9; ++n) if (const Wish wish = menus.press(Key::Enter); wish.kind == Wish::Race) return wish.laps;
        return -1;
    };
    menus.press(Key::Enter);
    const std::string kind = menus.page().screen;
    choose("Ring");
    const size_t plain = menus.page().facts.size();
    menus.press(Key::Enter);
    assert(menus.page().screen == "laps" && distances().starts_with("3 laps, 5 laps, 10 laps"));
    choose("5 laps");
    assert(laps_of_the_race() == 5);
    for (int n = 0; n < 9 && menus.page().screen != kind; ++n) menus.press(Key::Escape);
    choose("Pass");
    const auto facts = menus.page().facts;
    const auto told = [&](const std::string &name, const std::string &value) { return std::any_of(facts.begin(), facts.end(), [&](const auto &f) { return f.label == name && f.value == value; }); };
    assert(facts.size() == plain + 2 && told("Length", "5.7 km") && told("Climb", "1,450 m"));
    menus.press(Key::Enter);
    assert(menus.page().screen == "laps" && distances().starts_with("1 lap, 3 laps, 5 laps") && menus.page().selected == 0);
    assert(laps_of_the_race() == 1 && kLapCounts[saved.setting(Saved::Laps)] == 5);          // the other courses keep their distance
}

int main(int, char **words) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    for (const bool arcade : {true, false}) {
        const uint64_t sum = sum_of_a_race(words[1], arcade);
        printf("six cars, 60 seconds, all numbers together: %016llx\n", (unsigned long long)sum);
        assert(sum == (arcade ? 0x766f8557a2067c16 : 0x2a1ea4714b53121e));
    }
    wheels(words[1]);
    first_ghost(words[3]);
    dust(words[1]);
    rain(words[1]);
    notes(words[1]);
    championships();
    long_courses();
    std::string total, lap;
    {
        Robot p(words[1], words[2], words[3]);
        assert(p.page().screen == "name");
        for (const char *key : {"m", "a", "x", "enter"}) p.tap(key);
        assert(p.page().screen == "main");
        p.choose("Time attack");
        p.choose("China");
        p.choose("3 laps");
        p.choose("Motrail");
        p.choose("Standard");
        p.look(1);
        assert(p.game.racing() && !p.last.huds.empty() && p.last.huds[0].laps == 3 && p.last.huds[0].lapTime == 0);
        p.look(1);
        p.game.key("up", true);
        p.look(5);
        assert(p.last.huds[0].speed > 60 && p.loud > .02);       // on its way, and to be heard
        const int before = p.last.scene.sights[0].cuts;
        p.tap("f2");
        assert(p.last.scene.sights[0].cuts > before && p.last.scene.sights[0].view == View::Bonnet);
        p.tap("f4");
        // A pause stops the clock.
        p.tap("escape");
        const double stopped = p.last.clock;
        p.look(2);
        assert(p.last.clock == stopped && p.page().screen == "pause");
        // It lets the player choose the weather. Only rain matters to the race itself.
        for (int n = 0; n < 4 && p.chosen() != "Time and weather"; ++n) p.tap("down");
        const auto weather = [&] { return p.page().rows[size_t(p.page().selected)].value; };
        assert(p.chosen() == "Time and weather" && weather() == "Day" && p.last.light == Light::Day);
        p.tap("right");
        assert(weather() == "Night" && p.last.light == Light::Night);
        p.tap("right");
        assert(weather() == "Fog" && p.last.light == Light::Fog && p.last.clock == stopped);
        // The music and the sounds become softer step by step, and louder again.
        assert(p.game.music() == 5 && p.game.music_volume() == 1);
        const auto level = [&] { return std::lround(p.page().rows[size_t(p.page().selected)].level * 10); };
        const auto go_on = [&] { p.tap("escape"), p.game.key("up", true), p.look(1), p.game.key("up", false); return p.loud; };
        for (const std::string what : {"Music", "Sounds"}) {
            p.tap("down");
            assert(p.chosen() == what && level() == 10);
            p.tap("right");
            assert(level() == 10);
            p.tap("left");
            assert(level() == 9 && std::fabs(p.game.music_volume() - .81f) < .001f);
            for (int n = 0; n < 12; ++n) p.tap("left");
            assert(level() == 0 && (p.game.music() == 0) == (what == "Music"));
            if (what == "Music") p.tap("enter"), p.tap("enter"), assert(level() == 2 && p.game.music() == 5);
            for (int n = 0; n < 9; ++n) p.tap("enter");       // after the loudest comes silence
            assert(level() == (what == "Music" ? 0 : 9));
            for (int n = 0; n < 9; ++n) p.tap(what == "Music" ? "right" : "left");
        }
        assert(go_on() == 0);
        p.tap("escape");
        for (const char *key : {"down", "down", "down", "left", "left", "left", "left", "down", "right", "right", "right"}) p.tap(key);
        assert(p.page().rows[3].level == .5 && p.page().rows[4].level == .3 && p.game.music_volume() == .25f);
        const double soft = go_on();
        p.tap("escape");
        for (int n = 0; n < 4; ++n) p.tap("down");
        for (int n = 0; n < 8; ++n) p.tap("right");
        assert(level() == 10 && soft > 0 && go_on() > 2 * soft);
        p.tap("escape");
        p.tap("down");
        p.choose("Restart", "up");
        p.look(.5);
        assert(p.game.racing() && p.last.light == Light::Fog);
        p.drive(400);
        p.look(5);
        assert(p.page().screen == "result" && p.page().table && p.page().table->rows[0][1] == "MAX");
        total = p.fact("Total time"), lap = p.fact("Best lap");
        printf("three laps in %s, the best in %s, loudest %.2f\n", total.c_str(), lap.c_str(), p.loudest);
        assert(!total.empty() && !lap.empty());
        // Once more, now with the ghost of the first race, and by day. The same driver has the same time.
        p.gap = 0;
        p.choose("Race again");
        p.tap("escape");
        for (int n = 0; n < 4 && p.chosen() != "Time and weather"; ++n) p.tap("down");
        p.tap("right");
        assert(weather() == "Rain" && p.last.light == Light::Rain && p.game.race()->rains() && p.last.wet == 0);
        p.tap("right");
        assert(p.last.light == Light::Day && !p.game.race()->rains());
        p.tap("escape");
        p.look(.5);
        bool ghost = false;
        for (const auto &thing : p.last.scene.things) ghost |= thing.car >= 0 && thing.id != car_name(0);
        assert(ghost);
        p.drive(400);
        p.look(5);
        printf("against the ghost %s, at most %.2f s apart\n", p.fact("Total time").c_str(), p.gap);
        assert(p.fact("Total time") == total && p.gap < .01);
    }
    // Five laps have a table and a ghost of their own, a free run has neither. The volume is still the one from the pause.
    {
        const auto ghosts = [](const Robot &r) {
            return std::any_of(r.last.scene.things.begin(), r.last.scene.things.end(), [](const Thing &thing) { return thing.car >= 0 && thing.id != car_name(0); });
        };
        Robot p(words[1], words[2], words[3]);
        assert(p.game.music_volume() == .25f);
        p.choose("Time attack");
        p.choose("China");
        assert(p.page().screen == "laps" && p.page().rows.size() == 4 && p.chosen() == "3 laps" && p.fact("Best time, 3 laps") == total && p.fact("Best lap") == lap);
        p.tap("right");
        assert(p.fact("Best time, 5 laps") != total && p.fact("Best lap") == lap);
        for (const char *key : {"enter", "enter", "enter"}) p.tap(key);
        p.look(1);
        assert(p.game.racing() && p.last.huds[0].laps == 5 && !ghosts(p));
        p.drive(600);
        p.look(5);
        assert(p.page().screen == "result" && std::filesystem::exists(std::string(words[3]) + "/Drives/course-2-laps-5.drive"));
        p.choose("Race again");
        p.look(1);
        assert(p.game.racing() && ghosts(p) && p.last.huds[0].bestTotal > 0);
        p.tap("escape");
        p.choose("Exit", "down");
        for (int n = 0; n < 3; ++n) p.tap("escape");
        assert(p.page().title == "Track");
        p.tap("enter");
        assert(p.chosen() == "5 laps");
        p.choose("Free run");
        p.choose("Motrail");
        p.choose("Custom 2", "down");
        assert(p.chosen() == "Start" && p.page().facts.size() == 6);
        p.tap("enter");
        p.look(1);
        assert(p.game.racing() && !p.last.huds[0].sectors.empty() && !ghosts(p));
    }
    // A guest from another game stands beside our own courses, after the last one. It has times of its own.
    {
        Robot p(words[1], words[2], words[3]);
        p.choose("Time attack");
        p.choose("Ring");
        p.tap("escape");                 // from the distance back to the course
        assert(p.page().track == 7 && p.last.like == 4 && p.page().rows.size() == 8 && p.fact("Best lap") != lap);
        p.tap("left");
        // Our last course that is open yet.
        const auto &rows = p.page().rows;
        assert(rows.size() == 8 && !rows[size_t(p.page().selected)].locked && (p.page().selected == 6 || rows[size_t(p.page().selected) + 1].locked) && p.last.like == p.last.track);
        p.game.click(7);
        p.look(.05);
        assert(p.chosen() == "Ring" && p.page().rows[7].text == "Ring");
        for (const char *key : {"enter", "enter", "enter", "enter"}) p.tap(key);
        p.look(1);
        assert(p.game.racing() && p.game.music() == 2);
        p.drive(400);
        p.look(5);
        assert(p.page().screen == "result" && p.page().table->rows[0][1] == "MAX");
    }
    Saved saved(1);
    const std::string file = std::string(words[3]) + "/CHOICE.DAT";
    assert(saved.load(file) && saved.laps(Kind::TimeAttack, 7).front().name == "MAX" && saved.laps(Kind::TimeAttack, 6).front().name != "MAX");
    assert(Saved().load(file) && std::filesystem::file_size(file) == 0x8500);
    saved.course() = 0;
    assert(saved.save(file));
    // Another day.
    Robot p(words[1], words[2], words[3]);
    assert(p.page().screen == "main");
    p.choose("Time attack");
    for (const auto &f : p.page().facts) printf("%s: %s\n", f.label.c_str(), f.value.c_str());
    assert(p.page().facts.size() > 2);
    p.tap("escape");
    // With the mouse a card needs one click, and a course two: one to see it, one to take it.
    const auto click = [&](int item) { p.game.click(item); p.look(.05); };
    p.game.point(4);
    p.look(.05);
    assert(p.chosen() == "Settings");
    click(4);
    const std::string opponents = p.page().rows[1].value;
    click(1);
    assert(p.page().screen == "settings" && p.page().selected == 1 && p.page().rows[1].value != opponents);
    for (int n = 0; n < 2; ++n) click(1);
    assert(p.page().rows[1].value == opponents && p.page().rows[5].level == .5 && p.page().rows[6].level == 1);
    p.tap("escape");
    click(0);
    click(1);
    assert(p.page().title == "Track" && p.chosen() == "Canada");
    click(1);
    assert(p.page().title == "Laps and weather" && p.page().rows.size() == 3 && p.page().choices.size() == 4 && !p.page().upper);
    p.game.point(2);
    p.look(.05);
    assert(p.chosen() == "10 laps");
    // The weather needs a click of its own, and leads nowhere.
    p.game.point(6);
    p.look(.05);
    assert(p.page().choice == 0 && p.chosen() == "10 laps");
    click(6);
    assert(p.page().choice == 3 && p.page().choices[3].text == "Rain" && p.page().upper && p.page().light == int(Light::Rain));
    click(3);
    assert(p.page().choice == 0 && p.chosen() == "10 laps");
    click(0);
    assert(p.page().title == "Car");
    p.tap("escape"), p.tap("escape");
    click(0);
    p.tap("escape");
    // Against five others.
    p.choose("Arcade", "left");
    p.choose("China", "left");
    // In the rain, until the driver has enough of it.
    for (const char *key : {"up", "right", "right", "right", "right", "down"}) p.tap(key);
    assert(p.page().choice == 3 && !p.page().upper);
    p.choose("3 laps", "left");
    p.choose("Motrail", "left");
    p.look(.5);
    assert(p.last.light == Light::Rain && p.last.wet == 1);
    assert(p.game.racing() && !p.last.huds.empty() && p.last.huds[0].cars == 6 && p.last.huds[0].place == 6 && p.last.huds[0].course.size() == 6);
    int cars = 0;
    for (const auto &thing : p.last.scene.things) cars += thing.car >= 0;
    assert(cars == 6 && !p.last.labels[0].empty() && !p.game.take_farewell());
    p.loudest = 0;
    p.way.clear();
    p.drive(20);
    p.tap("escape");
    for (const char *key : {"down", "down", "right", "escape"}) p.tap(key);
    assert(p.last.light == Light::Day && p.game.race()->wet() > .9f);
    p.drive(400);
    p.look(5);
    assert(p.last.wet < .8f);
    const auto way = p.way;
    printf("against five others: %s, %s, loudest %.2f\n", p.fact("Place").c_str(), p.fact("Total time").c_str(), p.loudest);
    assert(p.page().screen == "result" && p.page().table->rows[0][1] == "MAX" && !p.fact("Place").empty());
    // The replay is the same race once more, and leads back to the result.
    const std::string place = p.fact("Place");
    p.choose("Replay");
    p.look(2);
    assert(p.replayed && !p.last.page && p.last.scene.sights[0].view == View::Beside && !p.last.huds[0].instruments);
    p.tap("f4");
    assert(p.last.huds[0].instruments && p.last.huds[0].camera == "Back" && p.last.light == Light::Rain && p.last.wet == 1);
    p.way.clear();
    p.look(200);
    // Step by step, with the end of the rain at the same moment.
    size_t same = 0;
    for (const auto &[step, at] : p.way)
        if (const auto there = way.find(step); there != way.end()) assert(length(there->second - at) == 0), ++same;
    assert(same > 800);
    assert(p.page().screen == "result" && p.fact("Place") == place);
    const auto home = [](Robot &r) { for (int n = 0; n < 6 && r.page().screen != "main"; ++n) r.tap("escape"); };
    p.choose("Exit");
    home(p);

    // A whole championship. The same course each time, and a driver who does not change. The last race is in the stadium.
    p.choose("Championship");
    assert(p.page().rows.size() == 3 && p.page().rows[0].value == "4 races" && p.page().rows[1].locked && p.page().facts.size() == 4 && p.page().facts.back().value == "Stadium");
    p.choose("Easy", "down");
    p.choose("3 laps", "left");
    Robot *r = &p;
    std::optional<Robot> tomorrow;
    int wet = 0;
    for (int race = 1; race <= 4; ++race) {
        assert(r->page().screen == "league_race" && r->page().course && (r->page().track == 6) == (race == 4));
        // After the second race it goes on the next day.
        if (race == 3) {
            const std::string standings = r->fact("Standings");
            assert(!standings.empty());
            tomorrow.emplace(words[1], words[2], words[3]), r = &*tomorrow;
            r->choose("Championship", "left");
            assert(r->page().rows[0].value == "race 3 of 4");
            r->tap("enter");
            assert(r->page().dialog && r->chosen() == "Continue");
            r->tap("escape"), r->tap("enter"), r->tap("enter");
            assert(r->page().screen == "league_race" && r->fact("Standings") == standings);
        }
        r->tap("enter");
        r->choose("Kino");
        r->choose("Standard", "up");
        r->look(.5);
        assert(r->game.racing() && r->last.huds[0].cars == 6 && r->last.huds[0].laps == 3 && !r->game.race()->options().arcade);
        assert(r->last.light == Light::Day || (r->last.light == Light::Rain && race < 4));
        wet += r->last.light == Light::Rain;
        // Once somebody gives up. That is the last place.
        if (race == 3) r->tap("escape"), r->choose("Exit", "down");
        else r->drive(400), r->look(5), assert(r->page().screen == "result" && !r->page().table->rows.empty()), r->choose("Continue");
        int points = 0;
        for (const auto &row : r->page().table->rows) points += std::stoi(row[3]);
        assert(r->page().title == "Standings" && points == 20 * race);
        r->tap("enter");
    }
    printf("a championship: %s\n", r->page().title.c_str());
    assert(wet == 1);
    assert(r->page().stage >= 0);
    r->tap("enter");
    assert(r->page().screen == "leagues" && r->page().rows[0].value == (r->page().rows[1].locked ? "4 races" : "Won"));
    // The lists of all three: only what the library has, the stadium last, and as many dark and wet races as the rules say, if there are courses for them.
    for (int number = 0; number < 3; ++number)
        for (const int known : {7, 12})
            for (uint32_t seed = 1; seed < 40; ++seed) {
                League league(number, 5, seed, known);
                const auto same = League::from(league.notes(), number, known);
                int dark = 0, wet = 0, showers = 0, races = 0;
                std::set<int> courses;
                for (; !league.over(); ++races) {
                    const int course = league.course(league.race());
                    dark += league.light() == Light::Night || league.light() == Light::Fog, wet += league.light() == Light::Rain, showers += has(course, Light::Rain);
                    assert(has(course, league.light()));
                    courses.insert(league.course(league.race()));
                    assert(league.course(league.race()) < known && (league.light() == Light::Day || league.course(league.race()) != 6));
                    if (league.race() + 1 == league.races()) assert(league.course(league.race()) == 6);
                    const auto later = League::from(league.notes(), number, known);
                    assert(later && later->light() == league.light() && later->table().front().points == league.table().front().points && !League::from(league.notes(), number, known == 7 ? 12 : 7) == (number > 0));
                    league.enter({1, 0, 2, 3, 4, 5});
                }
                assert(same && races == int(courses.size()) && races == (number == 0 ? 4 : number == 2 ? known : known == 12 ? 8 : 4));
                assert(wet == std::min(league.rules().wet, showers) && dark == std::min(league.rules().dark, races - 1 - wet) && !league.won() && league.table()[1].driver == 0);
            }
    home(p);

    // Two players, each with half of the screen.
    p.choose("Two players");
    assert(p.page().title == "Name 1" && p.page().grid->typed == 3);
    p.tap("enter");
    for (const char *key : {"backspace", "backspace", "backspace", "e", "v", "a", "enter"}) p.tap(key);
    p.choose("China", "left");
    p.choose("3 laps", "left");
    p.choose("Motrail", "left");
    p.tap("down");
    p.choose("Kino");
    p.look(.5);
    assert(p.game.racing() && p.last.scene.sights.size() == 2 && p.last.huds.size() == 2 && p.last.labels[0] == car_name(1));
    assert(p.last.huds[0].name == "MAX" && p.last.huds[1].name == "EVA" && p.last.huds[1].player == 2 && !p.game.race()->options().arcade);
    p.tap("f1");
    assert(p.last.scene.sights[0].view == View::Inside && p.last.scene.sights[1].view == View::Inside);
    p.gap = 0;
    p.drive(400);
    printf("two players: %s, %.2f s at most, %s\n", p.page().title.c_str(), p.gap, p.fact("Best lap EVA").c_str());
    assert(p.page().screen == "result" && p.page().table->players.size() == 2 && p.page().table->rows[0][4].empty() && p.gap > 0);
    p.choose("Exit");
    home(p);
    p.tap("escape");
    p.choose("Yes", "left");
    assert(p.game.take_farewell());
    puts("The game from its first page to a record: passed");
}
