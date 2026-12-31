// Screamer Rally from its first page to the end: the pages, the races against the clock, the
// player's best times, and all that is to be heard. Whoever shows it hands in keys and the time,
// and gets pictures: what there is to see, step by step.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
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
    int like = 2;                                   // the same, or for a guest the one of ours that it resembles
    Light light = Light::Day;                       // in the race
    float wet = 0;                                  // its road, 0 ... 1
    int race = 0;                                   // which drive. 0: there is none
    Scene scene;
    std::vector<RaceHud::Values> huds;              // of each player, or none
    std::vector<std::string> labels;                // for each of them: the car that gets a label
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
    Game(const Files& files, double sound_rate);
    ~Game();

    /// Keys by the names that the app gives them: "up", "enter", "f1", "a" ...
    void key(std::string_view name, bool down);
    /// The mouse is over an item of the page, or has clicked on it.
    void point(int item);
    void click(int item);
    /// The window has lost the keyboard: nothing is held any more, and a race waits.
    void let_go();
    /// Does everything that is due until `time`, in seconds on the clock of the display.
    void advance(double time);
    /// This race can be seen now. It does not begin before.
    void on_screen(int race);

    /// The pictures since the last call. The last one of all stays valid until there is another.
    std::vector<Picture> take_pictures() { return std::exchange(pictures_, {}); }
    /// Whether somebody has had enough since the last call.
    bool take_farewell() { return std::exchange(farewell_, false); }
    /// For tests and pictures: the computer drives for the players, a single lap, from the next race on.
    void autopilot(bool on) { autopilot_ = on; }
    /// The light of all races that nobody else decides on.
    void wish(Light light) { menus_.wish(light); }
    /// The words are others now.
    void refresh() { fresh_ = true; }

    Mixer& mixer() { return mixer_; }
    /// The track of the CD that belongs to this moment, 0 for silence, and how loud it is: 0 ... 1.
    int music() const;
    float music_volume() const;
    bool racing() const { return phase_ == Phase::Driving; }
    const std::vector<Guest>& guests() const { return guests_; }
    const Race* race() const { return race_.get(); }

 private:
    static constexpr int kUsualLaps = 3;            // of a race against the clock
    enum class Phase { Pages, Loading, Driving, Pause, Finish, Result, Replay };
    enum class Choice { Resume, Restart, Again, Continue, Replay, Exit, Weather, Music, Sounds };

    void press(Key key, char letter = 0);
    void follow(const Wish& wish);
    void press_pause(Key key);
    void press_result(Key key);
    void begin(int laps);
    std::vector<int> opponents(int own) const;
    void leave();
    void end_race();
    void start_engines();
    void replay();
    void end_replay();
    /// What there is to choose from on this page over a race.
    std::vector<Choice> choices() const;
    std::vector<MenuHud::Row> choice_rows() const;
    void choose(int way);
    /// The next light that there is here. In the rain the road gets wet.
    void change_light(int way);
    /// What there is to see: a race that is shown again gets the rain at the same moments.
    Light light() const;
    /// The race on the screen.
    const Race& seen() const { return replay_ ? *replay_ : *race_; }
    std::vector<int> order(bool given_up) const;
    void step();
    void finish();
    void keep_lap();
    void keep_drive();
    void remember(const Race& race);
    void look(View view);
    void show(double at);
    MenuHud::Values pause_page() const;
    MenuHud::Values finish_page() const;
    MenuHud::Values result_page() const;
    MenuHud::Values loading_page() const;
    MenuHud::Table arrived() const;
    MenuHud::Table best_times() const;
    std::vector<MenuHud::Fact> result_facts() const;
    MenuHud::Values duel_result_page() const;
    RaceHud::Values instruments(size_t player) const;
    /// What stays of them behind a pause of two: its page needs the middle and the lower edge.
    static void calm(RaceHud::Values& values);
    Controls controls(size_t player);
    bool held(std::string_view name) const { return held_.count(std::string(name)) > 0; }
    std::string drive_file(int track, int laps = kUsualLaps) const;
    int like(int track) const;
    std::string course_name(int track) const;
    void save();

    Files files_;
    std::vector<Guest> guests_;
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
    Records before_;                                // the best times before this race
    /// The keys of every step. The same keys make the same race.
    std::vector<Controls> driven_;
    std::vector<size_t> showers_;                   // before these steps the pause has made it rain, or stop
    std::unique_ptr<Race> replay_;
    size_t replayed_ = 0;
    int race_number_ = 0, laps_ = kUsualLaps, distance_ = 1, reached_ = -1;
    Kind kind_ = Kind::TimeAttack;

    Light light_ = Light::Day;
    bool mirror_ = false;
    View view_ = View::Behind;
    int choice_ = 0;                                // on the pages over a race

    struct Messages {                               // what the instruments still say, and for how long
        double gap = 0, gap_left = 0, best_left = 0, turn_left = 0;
        int turn = 0;
    };
    std::array<Messages, 2> messages_;
    double measured_ = 0;                           // seconds until the next look at the lead of a duel

    std::set<std::string> held_;
    std::array<int, 2> shift_{};                    // the gear lever of each player
    std::optional<Key> repeated_;
    double repeat_in_ = 0;

    double time_ = -1, step_at_ = 0;
    bool fresh_ = true;                             // the page has changed
    std::vector<Picture> pictures_;
    bool farewell_ = false, autopilot_ = false;
};

}  // namespace rally
