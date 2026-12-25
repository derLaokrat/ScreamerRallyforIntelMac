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

namespace rally {

enum class Key { Up, Down, Left, Right, Enter, Escape, Backspace, Letter };

/// What somebody has decided on a page.
struct Wish {
    enum Kind { None, Quit, Race } kind = None;
    int laps = 0;                      // 0: as many as you like
};

/// The courses in the order of the menus.
struct TrackInfo {
    const char* name;
    int number;                        // in the game
    const char* surface;
    int difficulty;                    // 1 ... 3
};
inline constexpr std::array<TrackInfo, 7> kTrackList{{{"China", 2, "Dirt, gravel, stone", 1}, {"Canada", 3, "Dirt, asphalt, grass", 3},
                                                      {"Italy", 4, "Dirt, stone, asphalt, grass", 2}, {"Arizona", 5, "Sand, dirt", 3},
                                                      {"Sweden", 1, "Snow, ice", 3}, {"Wales", 0, "Asphalt, gravel, stone", 1},
                                                      {"Stadium", 6, "Asphalt, dirt", 3}}};
struct CarInfo {
    const char* name;
    int top_speed;                     // km/h, as the brochure has it
    const char* drive;
};
inline constexpr std::array<CarInfo, 5> kCarList{{{"Motrail", 180, "Four-wheel drive"}, {"Skendell", 177, "Four-wheel drive"},
                                                  {"Kino", 182, "Front-wheel drive"}, {"Sonell", 185, "Front-wheel drive"},
                                                  {"Shield", 193, "Four-wheel drive"}}};
inline constexpr const char* kLapWords[] = {"1 lap", "3 laps", "5 laps", "10 laps"};
inline constexpr int kLapCounts[] = {1, 3, 5, 10};

/// How a kind of race is called.
std::string mode_name(Kind kind);
/// "1:23.45", or dashes for a time that was never driven.
std::string clock_text(double seconds);

class Menus {
 public:
    explicit Menus(Saved& saved) : saved_(saved), page_(saved.name().empty() ? Page::Name : Page::Main) {}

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
    int track() const { return kTrackList[size_t(league_ ? std::min(league_->race(), league_->rules().races - 1) : int(saved_.course()))].number; }
    /// Who drives it, and what.
    std::vector<Driver> drivers() const;
    /// Against the clock, against five opponents, as a part of a league, or against each other.
    Kind race() const { return race_; }
    const League* league() const { return league_ ? &*league_ : nullptr; }
    /// A race of the league is over: who came first, second ... The player is 0.
    void raced(const std::vector<int>& order);
    /// Whether the player has just won a league.
    bool won() const { return page_ == Page::LeagueEnd && league_ && league_->won(); }
    /// What is left to chance follows from this.
    void seed(uint32_t number) { seed_ = number; }

 private:
    enum class Page { Name, Main, Settings, Scores, Trial, Car, Setups, Start, Tuning, Leagues, NextRace, Standings, LeagueEnd, Duel };

    MenuHud::Values name_page() const;
    MenuHud::Values main_page() const;
    MenuHud::Values settings_page() const;
    MenuHud::Values scores_page() const;
    MenuHud::Values trial_page() const;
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
    Wish press_garage(Key key);
    void press_tuning(Key key);
    void press_league(Key key);
    Wish press_duel(Key key);
    /// Asks for a name: 0 for the usual one, 1 and 2 before a duel.
    void ask_name(int whose);
    Wish race_wish() const { return {Wish::Race, kLapCounts[saved_.setting(Saved::Laps)]}; }
    Setup setup() const;
    /// Yes or no. True once somebody has said yes.
    bool answered(Key key);

    void open(Page page) { page_ = page; }
    /// Chooses this item. False if it was the chosen one already.
    bool select(int item);
    /// Here the chosen one can be seen in full. One looks first, and takes it with a second click.
    bool shows() const { return page_ == Page::Trial || page_ == Page::Car || page_ == Page::Duel || page_ == Page::Leagues; }
    /// Moves a choice, within its limits or round and round.
    void move(int& choice, int by, int count, bool round = false);
    void choose(int32_t& value, int by, int count);
    void sound(const char* name) { sound_ = name; }
    std::vector<MenuHud::Fact> car_facts(int car) const;
    std::vector<MenuHud::Fact> parts(const std::array<int, 6>& values) const;
    std::array<int, 6> own_setup(int car, int number) const;
    /// How many things there are to do on the last page before a race.
    int starts() const { return (race_ == Kind::TimeAttack ? 2 : 1) + (setup_ ? 1 : 0); }
    int setups() const { return race_ != Kind::Arcade && saved_.car() < 4 ? Saved::kSetups : 1; }
    std::string league_name() const { return "League " + std::to_string(league_->number() + 1); }

    Saved& saved_;
    Page page_;
    Kind race_ = Kind::TimeAttack;
    std::optional<League> league_;
    uint32_t seed_ = 1;
    bool changed_ = false, asking_ = false;      // whether to leave the game or the league
    const char* sound_ = nullptr;
    int card_ = 2, answer_ = 1;
    int row_ = 0;                                // of the settings, or of the best times
    int field_ = 0;
    int whose_ = 0;                              // name is asked for, or which player chooses a car
    int cursor_ = 0, typed_ = 0;
    std::string letters_ = "AAA";
    int setup_ = 0, start_ = 0, tile_ = 0;
    bool editing_ = false;
    std::array<int, 6> edited_{};
};

}  // namespace rally
