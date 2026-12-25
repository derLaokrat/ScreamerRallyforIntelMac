// SPDX-License-Identifier: GPL-3.0-only
// The whole game core without a screen: from a name to a record, and once more against the ghost.
// The computer's driver sits at the keys. Game LIBRARY SOUNDS EMPTY-FOLDER
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>
#include "game.hpp"
#include "race.hpp"
using namespace rally;

struct Robot {
    std::string folder;
    Game game;
    double now = 100;
    Picture last;
    int race = 0;
    double gap = 0, loudest = 0, loud = 0;      // the largest gap to somebody else, and what was heard
    bool replayed = false;

    Robot(const std::string &library, const std::string &sounds, const std::string &own)
        : folder(own), game({library, own + "/CHOICE.DAT", own + "/Drives", sounds}, 44100) { look(.1); }

    void look(double seconds) {
        for (const double end = now + seconds; now < end; now += 1 / 60.) {
            game.advance(now);
            for (auto &picture : game.take_pictures()) {
                assert(picture.at >= last.at || picture.race != last.race);
                if (picture.race && picture.race != race) game.on_screen(race = picture.race);
                for (const auto &hud : picture.huds) if (hud.gapShown) gap = std::max(gap, std::fabs(double(hud.gap)));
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
        for (const double end = now + most; now < end && game.racing();) {
            look(1 / 60.);
            const Race *r = game.race();
            for (size_t n = 0; r && n < r->players().size(); ++n) {
                if (r->finished(n)) continue;
                Car copy = r->car(n);
                Car *alone[] = {&copy};
                Step step(r->course(), kMovement, kTick);
                step.started = r->started();
                drive_by_computer(copy, 0, alone, step, r->clock(), false);
                const float turn = copy.steer / copy.data->max_steer;
                game.key(keys[n][0], turn > .08f);
                game.key(keys[n][1], turn < -.08f);
                game.key(keys[n][2], copy.throttle > .3f);
                game.key(keys[n][3], copy.brake > .5f);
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
uint64_t sum_of_a_race(const std::string &library) {
    const auto course = Course::load(library + "/course-0/course.rally");
    const Garage garage = Garage::load(library + "/cars/cars.rally");
    Race::Options options;
    options.opponents = {0, 1, 2, 3, 4};
    options.demo = options.damages = true;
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

int main(int, char **words) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const uint64_t sum = sum_of_a_race(words[1]);
    printf("six cars, 60 seconds, all numbers together: %016llx\n", (unsigned long long)sum);
    assert(sum == 0x59390d55966f5156);
    std::string total, lap;
    {
        Robot p(words[1], words[2], words[3]);
        assert(p.page().screen == "name");
        for (const char *key : {"m", "a", "x", "enter"}) p.tap(key);
        assert(p.page().screen == "main");
        p.choose("Time attack");
        p.choose("China");
        p.choose("Motrail");
        p.choose("Standard");
        p.choose("3 laps", "down");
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
        p.choose("Restart", "down");
        p.look(.5);
        assert(p.game.racing());
        p.drive(400);
        p.look(5);
        assert(p.page().screen == "result" && p.page().table && p.page().table->rows[0][1] == "MAX");
        total = p.fact("Total time"), lap = p.fact("Best lap");
        printf("three laps in %s, the best in %s, loudest %.2f\n", total.c_str(), lap.c_str(), p.loudest);
        assert(!total.empty() && !lap.empty());
        // Once more, now with the ghost of the first race. The same driver has the same time.
        p.gap = 0;
        p.choose("Race again");
        p.look(.5);
        bool ghost = false;
        for (const auto &thing : p.last.scene.things) ghost |= thing.car >= 0 && thing.id != car_name(0);
        assert(ghost);
        p.drive(400);
        p.look(5);
        printf("against the ghost %s, at most %.2f s apart\n", p.fact("Total time").c_str(), p.gap);
        assert(p.fact("Total time") == total && p.gap < .01);
    }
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
    const std::string laps = p.page().rows[1].value;
    click(1);
    assert(p.page().screen == "settings" && p.page().selected == 1 && p.page().rows[1].value != laps);
    for (int n = 0; n < 3; ++n) click(1);
    assert(p.page().rows[1].value == laps);
    p.tap("escape");
    click(0);
    click(1);
    assert(p.page().title == "Track" && p.chosen() == "Canada");
    click(1);
    assert(p.page().title == "Car");
    p.tap("escape");
    click(0);
    p.tap("escape");
    // Against five others.
    p.choose("Arcade", "left");
    p.choose("China", "left");
    p.choose("Motrail", "left");
    p.look(.5);
    assert(p.game.racing() && !p.last.huds.empty() && p.last.huds[0].cars == 6 && p.last.huds[0].place == 6 && p.last.huds[0].course.size() == 6);
    int cars = 0;
    for (const auto &thing : p.last.scene.things) cars += thing.car >= 0;
    assert(cars == 6 && !p.last.labels[0].empty() && !p.game.take_farewell());
    p.loudest = 0;
    p.drive(400);
    p.look(5);
    printf("against five others: %s, %s, loudest %.2f\n", p.fact("Place").c_str(), p.fact("Total time").c_str(), p.loudest);
    assert(p.page().screen == "result" && p.page().table->rows[0][1] == "MAX" && !p.fact("Place").empty());
    // The replay is the same race once more, and leads back to the result.
    const std::string place = p.fact("Place");
    p.choose("Replay");
    p.look(2);
    assert(p.replayed && !p.last.page && p.last.scene.sights[0].view == View::Beside && !p.last.huds[0].instruments);
    p.tap("f4");
    assert(p.last.huds[0].instruments && p.last.huds[0].camera == "Back");
    p.look(200);
    assert(p.page().screen == "result" && p.fact("Place") == place);
    p.choose("Exit");
    p.tap("escape");
    p.tap("escape");

    // A whole league. The same course each time, and a driver who does not change.
    p.choose("Championship");
    p.choose("League 1", "down");
    for (int race = 1; race <= 4; ++race) {
        assert(p.page().screen == "league_race");
        p.tap("enter");
        p.choose("Kino");
        p.choose("Standard", "down");
        p.choose("Race");
        p.look(.5);
        assert(p.game.racing() && p.last.huds[0].cars == 6 && p.last.light == Light::Day);
        // Once somebody gives up. That is the last place.
        if (race == 3) p.tap("escape"), p.choose("Exit", "down");
        else p.drive(400), p.look(5), assert(p.page().screen == "result" && !p.page().table->rows.empty()), p.choose("Continue");
        int points = 0;
        for (const auto &row : p.page().table->rows) points += std::stoi(row[3]);
        assert(p.page().title == "Standings" && points == 20 * race);
        p.tap("enter");
    }
    printf("a league: %s\n", p.page().title.c_str());
    assert(p.page().stage >= 0);
    p.tap("enter");
    assert(p.page().screen == "leagues");
    p.tap("escape");

    // Two players, each with half of the screen.
    p.choose("Two players");
    assert(p.page().title == "Name 1" && p.page().grid->typed == 3);
    p.tap("enter");
    for (const char *key : {"backspace", "backspace", "backspace", "e", "v", "a", "enter"}) p.tap(key);
    p.choose("China", "left");
    p.choose("Motrail", "left");
    p.tap("down");
    p.choose("Kino");
    p.look(.5);
    assert(p.game.racing() && p.last.scene.sights.size() == 2 && p.last.huds.size() == 2 && p.last.labels[0] == car_name(1));
    assert(p.last.huds[0].name == "MAX" && p.last.huds[1].name == "EVA" && p.last.huds[1].player == 2);
    p.tap("f1");
    assert(p.last.scene.sights[0].view == View::Inside && p.last.scene.sights[1].view == View::Inside);
    p.gap = 0;
    p.drive(400);
    printf("two players: %s, %.2f s at most, %s\n", p.page().title.c_str(), p.gap, p.fact("Best lap EVA").c_str());
    assert(p.page().screen == "result" && p.page().table->players.size() == 2 && p.page().table->rows[0][4].empty() && p.gap > 0);
    p.choose("Exit");
    for (int n = 0; n < 4 && p.page().screen != "main"; ++n) p.tap("escape");
    p.tap("escape");
    p.choose("Yes", "left");
    assert(p.game.take_farewell());
    puts("The game from its first page to a record: passed");
}
