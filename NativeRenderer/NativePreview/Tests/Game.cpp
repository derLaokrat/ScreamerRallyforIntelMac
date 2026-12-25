// SPDX-License-Identifier: GPL-3.0-only
// The whole game core without a screen: from a name to a record, and once more against the ghost.
// The computer's driver sits at the keys. Game LIBRARY SOUNDS EMPTY-FOLDER
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>
#include "game.hpp"
using namespace rally;

struct Player {
    std::string folder;
    Game game;
    double now = 100;
    Picture last;
    int race = 0;
    double gap = 0, loudest = 0, loud = 0;      // the largest gap to the ghost, and what was heard

    Player(const std::string &library, const std::string &sounds, const std::string &own)
        : folder(own), game({library, own + "/CHOICE.DAT", own + "/Drives", sounds}, 44100) { look(.1); }

    void look(double seconds) {
        for (const double end = now + seconds; now < end; now += 1 / 60.) {
            game.advance(now);
            for (auto &picture : game.take_pictures()) {
                assert(picture.at >= last.at || picture.race != last.race);
                if (picture.race && picture.race != race) game.on_screen(race = picture.race);
                if (picture.hud && picture.hud->gapShown) gap = std::max(gap, std::fabs(double(picture.hud->gap)));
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
        const auto n = size_t(std::max(p.selected, 0)), c = size_t(std::max(p.choice, 0));
        return n < p.cards.size() ? p.cards[n].text : n < p.rows.size() ? p.rows[n].text : c < p.choices.size() ? p.choices[c].text : "";
    }
    void choose(const std::string &text, const char *further = "right") {
        for (int n = 0; n < 8 && chosen() != text; ++n) tap(further);
        if (chosen() != text) printf("%s instead of %s\n", chosen().c_str(), text.c_str());
        assert(chosen() == text);
        tap("enter");
    }
    // The driver of the computer decides, the keys follow.
    void drive(double most) {
        for (const double end = now + most; now < end && game.racing();) {
            look(1 / 60.);
            const Race *r = game.race();
            if (!r || r->finished()) continue;
            Car copy = r->car();
            Car *alone[] = {&copy};
            Step step(r->course(), kMovement, kTick);
            step.started = r->started();
            drive_by_computer(copy, 0, alone, step, r->clock(), false);
            const float turn = copy.steer / copy.data->max_steer;
            game.key("left", turn > .08f);
            game.key("right", turn < -.08f);
            game.key("up", copy.throttle > .3f);
            game.key("down", copy.brake > .5f);
        }
        for (const char *key : {"left", "right", "up", "down"}) game.key(key, false);
    }
    std::string fact(const std::string &label) const {
        for (const auto &f : page().facts) if (f.label == label) return f.value;
        return "";
    }
};

int main(int, char **words) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string total, lap;
    {
        Player p(words[1], words[2], words[3]);
        assert(p.page().screen == "name");
        for (const char *key : {"m", "a", "x", "enter"}) p.tap(key);
        assert(p.page().screen == "main");
        p.choose("Time attack");
        p.choose("China");
        p.choose("Motrail");
        p.choose("Standard");
        p.choose("3 laps", "down");
        p.look(1);
        assert(p.game.racing() && p.last.hud && p.last.hud->laps == 3 && p.last.hud->lapTime == 0);
        p.look(1);
        p.game.key("up", true);
        p.look(5);
        assert(p.last.hud->speed > 60 && p.loud > .02);       // on its way, and to be heard
        const int before = p.last.cuts;
        p.tap("f2");
        assert(p.last.cuts > before && p.last.view == View::Bonnet);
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
        for (const auto &thing : p.last.scene.things) ghost |= thing.car >= 0 && thing.id != kOwnCar;
        assert(ghost);
        p.drive(400);
        p.look(5);
        printf("against the ghost %s, at most %.2f s apart\n", p.fact("Total time").c_str(), p.gap);
        assert(p.fact("Total time") == total && p.gap < .01);
    }
    // Another day.
    Player p(words[1], words[2], words[3]);
    assert(p.page().screen == "main");
    p.choose("Time attack");
    for (const auto &f : p.page().facts) printf("%s: %s\n", f.label.c_str(), f.value.c_str());
    assert(p.page().facts.size() > 2);
    p.tap("escape");
    // Against five others.
    p.choose("Arcade", "left");
    p.choose("China", "left");
    p.choose("Motrail", "left");
    p.look(.5);
    assert(p.game.racing() && p.last.hud && p.last.hud->cars == 6 && p.last.hud->place == 6 && p.last.hud->course.size() == 6);
    int cars = 0;
    for (const auto &thing : p.last.scene.things) cars += thing.car >= 0;
    assert(cars == 6 && !p.last.leader.empty() && !p.game.take_request().what);
    p.loudest = 0;
    p.drive(400);
    p.look(5);
    printf("against five others: %s, %s, loudest %.2f\n", p.fact("Place").c_str(), p.fact("Total time").c_str(), p.loudest);
    assert(p.page().screen == "result" && p.page().table->rows[0][1] == "MAX" && !p.fact("Place").empty());
    p.choose("Exit");
    p.tap("escape");
    p.tap("escape");
    p.choose("Championship");
    const auto request = p.game.take_request();
    assert(request.what == Game::Request::OldMode && request.mode == 1);
    puts("The game from its first page to a record: passed");
}
