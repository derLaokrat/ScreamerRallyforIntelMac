// The pages of the game: what they say, what can be chosen on them, and where it leads.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "MenuHud.hpp"
#include "garage.hpp"
#include "league.hpp"
#include "saved.hpp"
#include "tracks.hpp"

namespace rally {

enum class Key { Up, Down, Left, Right, Enter, Escape, Backspace, Letter };

/// What somebody has decided on a page.
struct Wish {
    enum Kind { None, Quit, Race } kind = None;
    int laps = 0;                      // 0: as many as you like
};

struct CarInfo {
    const char* name;
    int top_speed;                     // km/h, as the brochure has it
    const char* drive;
};
inline constexpr std::array<CarInfo, 5> kCarList{{{"Motrail", 180, "Four-wheel drive"}, {"Skendell", 177, "Four-wheel drive"},
                                                  {"Kino", 182, "Front-wheel drive"}, {"Sonell", 185, "Front-wheel drive"},
                                                  {"Shield", 193, "Four-wheel drive"}}};
/// The distances. A race over a single lap is for long courses, and for tests.
inline constexpr const char* kLapWords[] = {"1 lap", "3 laps", "5 laps", "10 laps"};
inline constexpr int kLapCounts[] = {1, 3, 5, 10};

inline constexpr const char* kPlaces[] = {"1st", "2nd", "3rd", "4th", "5th", "6th"};

/// How a kind of race is called.
std::string mode_name(Kind kind);
/// "1:23.45", or dashes for a time that was never driven.
std::string clock_text(double seconds);

class Menus {
 public:
    explicit Menus(Saved& saved, std::vector<Guest> guests = {})
        : saved_(saved), guests_(std::move(guests)), page_(saved.name().empty() ? Page::Name : Page::Main) {}

    MenuHud::Values page() const;
    /// Every key that goes down, and again while it stays down. Returns what follows from it.
    Wish press(Key key, char letter = 0);
    /// The mouse is over an item of the page, or has clicked on it. They count from 0 in the order of the page.
    void point(int item);
    Wish click(int item);
    /// Whether anything in `saved` is new since the last call.
    bool changed() { return std::exchange(changed_, false); }
    /// "move", "choose" or "back": the sound for the last key, or nullptr.
    const char* sound() { return std::exchange(sound_, nullptr); }

    /// The course of the next race, as a number of the game.
    int track() const { return league_ ? league_->course(std::min(league_->race(), league_->races() - 1)) : place(saved_.course()).number; }
    /// Who drives it, and what.
    std::vector<Driver> drivers() const;
    /// Against the clock, against five opponents, as a part of a league, or against each other.
    Kind race() const { return race_; }
    const League* league() const { return league_ ? &*league_ : nullptr; }
    /// Day, night, fog or rain. A league draws them, elsewhere it is what the player wished for, if there is such a thing on this course.
    Light light() const { return league_ ? league_->light() : has(track(), wished_) ? wished_ : Light::Day; }
    void wish(Light light) { wished_ = light; }
    /// A race of the league is over: who came first, second ... The player is 0.
    void raced(const std::vector<int>& order);
    /// Whether the player has just won a league.
    bool won() const { return page_ == Page::LeagueEnd && league_ && league_->won(); }
    /// Music or sounds, a step louder or softer. `round`: silence follows after the loudest.
    void turn(Saved::Volume which, int by, bool round);
    MenuHud::Row volume_row(Saved::Volume which) const;
    /// What is left to chance follows from this.
    void seed(uint32_t number) { seed_ = number; }

 private:
    enum class Page { Name, Main, Settings, Scores, Trial, Laps, Car, Setups, Start, Tuning, Leagues, NextRace, Standings, LeagueEnd, Duel };

    MenuHud::Values name_page() const;
    MenuHud::Values main_page() const;
    MenuHud::Values settings_page() const;
    MenuHud::Values scores_page() const;
    MenuHud::Values trial_page() const;
    MenuHud::Values laps_page() const;
    MenuHud::Values garage_page() const;
    MenuHud::Values tuning_page() const;
    MenuHud::Values leagues_page() const;
    MenuHud::Values next_race_page() const;
    MenuHud::Values standings_page() const;
    MenuHud::Values league_end_page() const;
    MenuHud::Values duel_page() const;
    Wish press_name(Key key, char letter);
    Wish press_main(Key key);
    void press_settings(Key key);
    void press_scores(Key key);
    void press_trial(Key key);
    void ask_laps();
    void press_laps(Key key);
    /// What there is to choose from on this course. In the stadium, and in a league, there is no choice.
    std::vector<Light> lights() const;
    Wish press_garage(Key key);
    void press_tuning(Key key);
    void press_league(Key key);
    Wish press_duel(Key key);
    /// Asks for a name: 0 for the usual one, 1 and 2 before a duel.
    void ask_name(int whose);
    Wish race_wish() const { return {Wish::Race, league_ ? league_laps() : free_run() ? 0 : kLapCounts[laps_ + shortest()]}; }
    Setup setup() const;
    /// What somebody has chosen in the dialog, once he has. Escape closes it.
    std::optional<int> answered(Key key);

    void open(Page page) { page_ = page; }
    /// Chooses this item. False if it was the chosen one already.
    bool select(int item);
    /// Here the chosen one can be seen in full. One looks first, and takes it with a second click.
    bool shows() const { return !asking_ && (page_ == Page::Trial || page_ == Page::Car || page_ == Page::Duel || page_ == Page::Leagues); }
    /// Moves a choice, within its limits or round and round.
    void move(int& choice, int by, int count, bool round = false);
    void choose(int32_t& value, int by, int count);
    void sound(const char* name) { sound_ = name; }
    std::vector<MenuHud::Fact> car_facts(int car) const;
    std::vector<MenuHud::Fact> parts(const std::array<int, 6>& values) const;
    std::array<int, 6> own_setup(int car, int number) const;
    /// The page of the distances: three, and against the clock there may be no end at all.
    int distances() const { return race_ == Kind::TimeAttack ? 4 : 3; }
    bool free_run() const { return race_ == Kind::TimeAttack && laps_ == 3; }
    /// The first of them.
    static int shortest(const TrackInfo& course) { return course.is_long() ? 0 : 1; }
    int shortest() const { return race_ == Kind::League ? 1 : shortest(place(saved_.course())); }
    /// What a race over this distance is called.
    std::string distance_name(int row) const { return row == 3 ? "Free run" : kLapWords[row + shortest()]; }
    /// Of the next race of the league.
    int league_laps() const {
        const int laps = league_->laps();
        return !course(track()).is_long() ? laps : laps > 5 ? 5 : laps > 3 ? 3 : 1;          // the next shorter distance
    }
    std::vector<MenuHud::Fact> best_times(Kind kind, int track, int distance) const;
    int setups() const { return race_ != Kind::Arcade && saved_.car() < 4 ? Saved::kSetups : 1; }
    /// Which race of the championship this is, or how many it has.
    std::string race_name() const { return "race " + std::to_string(league_->race() + 1) + " of " + std::to_string(league_->races()); }
    std::optional<League> known_league(int number) const { return League::from(saved_.league_notes(number), number, places()); }
    std::vector<MenuHud::Fact> races_of(int league) const;

    /// A course by its place in the menus: first ours, then the guests.
    TrackInfo place(int n) const { return n < Saved::kTracks ? kTrackList[size_t(n)] : guests_[size_t(n - Saved::kTracks)].info(); }
    /// The same by its number in the game.
    TrackInfo course(int number) const;
    int places() const { return Saved::kTracks + int(guests_.size()); }
    void go_to(int place);

    Saved& saved_;
    std::vector<Guest> guests_;
    Page page_;
    Kind race_ = Kind::TimeAttack;
    std::optional<League> league_;
    uint32_t seed_ = 1;
    bool changed_ = false, asking_ = false;      // whether to leave the game, or to go on with a championship
    const char* sound_ = nullptr;
    int card_ = 2, answer_ = 1;
    int row_ = 0;                                // of the settings, or of the best times
    int field_ = 0;
    int whose_ = 0;                              // name is asked for, or which player chooses a car
    int cursor_ = 0, typed_ = 0;
    std::string letters_ = "AAA";
    int laps_ = 0;                               // the row on the page of the distances
    Light wished_ = Light::Day;
    bool above_ = false;                         // on that page: the keys choose the weather, not the distance
    int setup_ = 0, start_ = 0, tile_ = 0;
    std::string prize_;                          // what the last championship has opened
    bool editing_ = false;
    std::array<int, 6> edited_{};
};

}  // namespace rally
