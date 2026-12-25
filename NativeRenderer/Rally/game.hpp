// Screamer Rally from its first page to the end: the pages, the races against the clock, the
// player's best times, and all that is to be heard. Whoever shows it hands in keys and the time,
// and gets pictures: what there is to see, step by step.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "RaceHud.hpp"
#include "menus.hpp"
#include "scene.hpp"
#include "sound.hpp"

namespace rally {

/// What there is to see at one moment.
struct Picture {
    double at = 0;                                  // when, on the clock of the display
    std::optional<MenuHud::Values> page;
    int track = 2;
    bool night = false;                             // behind the pages
    int race = 0;                                   // which drive. 0: there is none
    Scene scene;
    View view = View::Behind;
    int cuts = 0;                                   // nothing is blended across a cut
    std::optional<RaceHud::Values> hud;
    std::string leader;                             // who is first, if it is not the player
    double clock = 0;                               // of the race
    uint16_t moving = 0;                            // where things are that move by themselves
};

class Game {
 public:
    struct Files {
        std::string library;                        // courses and cars, made from the player's own copy
        std::string saved;                          // CHOICE.DAT
        std::string drives;                         // a folder for the best drives
        std::string sounds;
    };
    /// What the game cannot do itself.
    struct Request {
        enum { None, Quit, OldMode } what = None;
        int mode = 0;                               // the card of the main menu
    };

    Game(const Files& files, double sound_rate);
    ~Game();

    /// Keys by the names that the app gives them: "up", "enter", "f1", "a" ...
    void key(std::string_view name, bool down);
    /// The window has lost the keyboard: nothing is held any more, and a race waits.
    void let_go();
    /// Does everything that is due until `time`, in seconds on the clock of the display.
    void advance(double time);
    /// This race can be seen now. It does not begin before.
    void on_screen(int race);

    /// The pictures since the last call. The last one of all stays valid until there is another.
    std::vector<Picture> take_pictures() { return std::exchange(pictures_, {}); }
    Request take_request() { return std::exchange(request_, {}); }
    /// The old program is done: names, times and settings may be others.
    void come_back();
    /// The words are others now.
    void refresh() { fresh_ = true; }

    Mixer& mixer() { return mixer_; }
    /// The track of the CD that belongs to this moment, 0 for silence.
    int music() const;
    bool racing() const { return phase_ == Phase::Driving; }
    const Race* race() const { return race_.get(); }

 private:
    enum class Phase { Pages, Loading, Driving, Pause, Finish, Result };

    void press(Key key, char letter = 0);
    void press_pause(Key key);
    void press_result(Key key);
    void begin(int laps);
    std::vector<int> opponents(int car) const;
    void leave();
    void step();
    void finish();
    void look(View view);
    void show(double at);
    MenuHud::Values pause_page() const;
    MenuHud::Values finish_page() const;
    MenuHud::Values result_page() const;
    MenuHud::Values loading_page() const;
    std::vector<MenuHud::Fact> result_facts() const;
    RaceHud::Values instruments() const;
    Controls controls();
    bool held(std::string_view name) const { return held_.count(std::string(name)) > 0; }
    std::string drive_file(int track) const;
    void save();

    Files files_;
    Saved saved_;
    Menus menus_;
    Garage garage_;
    Sounds sounds_;
    Mixer mixer_;
    std::shared_ptr<const Course> course_;
    int course_number_ = -1;

    Phase phase_ = Phase::Pages;
    std::unique_ptr<Race> race_;
    Ghost ghost_;
    int race_number_ = 0, laps_ = 3, distance_ = 1, reached_ = -1;
    Kind kind_ = Kind::TimeAttack;

    bool record_ = false, mirror_ = false;
    View view_ = View::Behind;
    int choice_ = 0;                                // on the pages over a race

    // What the instruments still say.
    double gap_left_ = 0, gap_ = 0, best_left_ = 0, turn_left_ = 0;
    int turn_ = 0;

    std::set<std::string> held_;
    int shift_ = 0;
    std::optional<Key> repeated_;
    double repeat_in_ = 0;

    double time_ = -1, step_at_ = 0;
    bool fresh_ = true;                             // the page has changed
    std::vector<Picture> pictures_;
    Request request_;
};

}  // namespace rally
