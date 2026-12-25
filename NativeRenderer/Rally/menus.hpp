// The pages of the game: what they say, what can be chosen on them, and where it leads.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <string>
#include <vector>

#include "MenuHud.hpp"
#include "garage.hpp"
#include "saved.hpp"

namespace rally {

enum class Key { Up, Down, Left, Right, Enter, Escape, Backspace, Letter };

/// What somebody has decided on a page.
struct Wish {
    enum Kind { None, Quit, Race, Old } kind = None;
    int laps = 0;                      // 0: as many as you like
    int mode = 0;                      // of the old program: which card of the main menu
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

/// "1:23.45", or dashes for a time that was never driven.
std::string clock_text(double seconds);

class Menus {
 public:
    explicit Menus(Saved& saved) : saved_(saved), page_(saved.name().empty() ? Page::Name : Page::Main) {}

    MenuHud::Values page() const;
    /// Every key that goes down, and again while it stays down. Returns what follows from it.
    Wish press(Key key, char letter = 0);
    /// Whether anything in `saved` is new since the last call.
    bool changed() { return std::exchange(changed_, false); }
    /// "move", "choose" or "back": the sound for the last key, or nullptr.
    const char* sound() { return std::exchange(sound_, nullptr); }

    /// The course of the next race, as a number of the game, and the setup of its car.
    int track() const { return kTrackList[size_t(saved_.course())].number; }
    int car() const { return saved_.car(); }
    Setup setup() const;
    /// Against the clock, or against five opponents.
    Kind race() const { return race_; }

 private:
    enum class Page { Name, Main, Settings, Scores, Trial, Car, Setups, Start, Tuning };

    MenuHud::Values name_page() const;
    MenuHud::Values main_page() const;
    MenuHud::Values settings_page() const;
    MenuHud::Values scores_page() const;
    MenuHud::Values trial_page() const;
    MenuHud::Values garage_page() const;
    MenuHud::Values tuning_page() const;
    Wish press_name(Key key, char letter);
    Wish press_main(Key key);
    void press_settings(Key key);
    void press_scores(Key key);
    void press_trial(Key key);
    Wish press_garage(Key key);
    void press_tuning(Key key);

    void open(Page page) { page_ = page; }
    /// Moves a choice, within its limits or round and round.
    void move(int& choice, int by, int count, bool round = false);
    void choose(int32_t& value, int by, int count);
    void sound(const char* name) { sound_ = name; }
    std::vector<MenuHud::Fact> car_facts(int car) const;
    std::vector<MenuHud::Fact> parts(const std::array<int, 6>& values) const;
    std::array<int, 6> own_setup(int car, int number) const;
    int setups() const { return race_ == Kind::TimeAttack && saved_.car() < 4 ? Saved::kSetups : 1; }

    Saved& saved_;
    Page page_;
    Kind race_ = Kind::TimeAttack;
    bool changed_ = false, asking_ = false;      // whether to leave the game
    const char* sound_ = nullptr;
    int card_ = 2, answer_ = 1;
    int row_ = 0;                                // of the settings, or of the best times
    int field_ = 0;
    int cursor_ = 0, typed_ = 0;
    std::string letters_ = "AAA";
    int setup_ = 0, start_ = 0, tile_ = 0;
    bool editing_ = false;
    std::array<int, 6> edited_{};
};

}  // namespace rally
