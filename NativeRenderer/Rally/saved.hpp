// Names, settings, best times and championships: the file CONFIG/CHOICE.DAT of the original, and what
// the original did not know in files of their own beside it.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rally {

enum class Kind { League = 0, Arcade = 1, TimeAttack = 2, Duel = 3 };     // as the tables count them. A duel has none

/// One line of a table of best times.
struct BestTime {
    double seconds = 0;
    std::string name;
    int car = 0;
};

/// A championship that is not over yet, as numbers. All zeros: there is none.
using LeagueNotes = std::array<int32_t, 10>;

class Saved {
 public:
    static constexpr int kLines = 15, kTracks = 7, kDistances = 4, kSetups = 5, kSettings = 8, kLeagues = 3, kLoudest = 10;
    enum Setting { Transmission, Detail, Laps, Opponents, TwoPlayerOpponents, GhostCar, Damages };
    enum Volume { Music, Sounds };

    /// Everything as it is before anybody has played. The times of guests and the championships have files of
    /// their own beside the one of the original, whose shape never changes.
    explicit Saved(int guests = 0);
    /// False if there is no such file, or another one. Then nothing changes.
    bool load(const std::string& path);
    /// All or nothing: a power cut must not leave half of it.
    bool save(const std::string& path) const;

    /// `player`: 0 is the usual one, 1 the other one in a duel.
    std::string name(int player = 0) const { return text(kName + 4 * player); }
    void name(const std::string& letters, int player = 0);
    /// Only for duels: the cars, and whether somebody changes gears by hand.
    int32_t& duel_car(int player) { return number(0x13B050 + 4 * player); }
    int32_t duel_car(int player) const { return number(0x13B050 + 4 * player); }
    int32_t& by_hand(int player) { return number(0x13B048 + 4 * player); }
    int32_t by_hand(int player) const { return number(0x13B048 + 4 * player); }
    /// The chosen course, as a place in the menu.
    int32_t& course() { return number(0x13B058); }
    int32_t& league() { return number(0x13B05C); }
    int leagues_open() const { return std::clamp(int(number(0x13B064)), 0, kLeagues - 1) + 1; }
    /// Who wins a championship gets the next one. The first one opens all courses, the last one the fifth car.
    void win_league(int league);
    bool league_won(int league) const { return leagues_[size_t(league)].won != 0; }
    /// The one that is still going on.
    LeagueNotes& league_notes(int league) { return leagues_[size_t(league)].notes; }
    const LeagueNotes& league_notes(int league) const { return leagues_[size_t(league)].notes; }
    int courses_open() const { return std::clamp(int(number(0x13B060)), 0, kTracks - 3) + 3; }
    int32_t& setting(int which) { return number(0x13B074 + 4 * which); }
    int32_t setting(int which) const { return number(0x13B074 + 4 * which); }
    /// 0: silence ... kLoudest.
    int volume(Volume which) const { return (number(0x13B0A8 + 4 * which) * kLoudest + kFull / 2) / kFull; }
    void volume(Volume which, int step) { number(0x13B0A8 + 4 * which) = (std::clamp(step, 0, int(kLoudest)) * kFull + kLoudest / 2) / kLoudest; }
    /// What the page of the best times shows: total or lap, the mode, the distance, the course.
    int32_t& shown(int field) { return number(0x13B094 + 4 * field); }

    int32_t& car() { return number(profile()); }
    int cars_open() const { return number(profile() + 4) != 0 ? 5 : 4; }
    /// One of the six values of a setup that the player has made: car 0 ... 3, setup 1 ... 4.
    int32_t& part(int car, int setup, int place) { return number(profile() + 8 + car * 0x60 + (setup - 1) * 24 + 4 * place); }

    std::vector<BestTime> totals(Kind kind, int track, int distance) const { return table(total_at(kind, track, distance)); }
    std::vector<BestTime> laps(Kind kind, int track) const { return table(lap_at(kind, track)); }
    /// Takes a time into its table if it is good enough. Returns its line there, or -1.
    int enter_total(Kind kind, int track, int distance, const BestTime& time) { return enter(total_at(kind, track, distance), time); }
    int enter_lap(Kind kind, int track, const BestTime& time) { return enter(lap_at(kind, track), time); }

 private:
    // Addresses of the original's memory: the file is a copy of it, number by number.
    static constexpr int kStart = 0x13B03C, kSize = 0x8500, kName = 0x13B040, kFull = 0x7fff;
    static int total_at(Kind kind, int track, int distance) {
        return track < kTracks ? 0x13BA30 + int(kind) * 0x20D0 + track * 0x4B0 + distance * kTable : guest_at(kind, track, distance);
    }
    static int lap_at(Kind kind, int track) { return track < kTracks ? 0x141CA0 + int(kind) * 0x834 + track * kTable : guest_at(kind, track, kDistances); }
    // Behind it, in the other file: for each guest and each mode the tables of all distances and that of the laps.
    static constexpr int kTable = 0x12C, kGuests = kStart + kSize, kGuestSize = 3 * (kDistances + 1) * kTable;
    static int guest_at(Kind kind, int track, int table) {
        return kGuests + (track - kTracks) * kGuestSize + (int(kind) * (kDistances + 1) + table) * kTable;
    }
    int guests() const { return (int(block_.size()) - kSize / 4) / (kGuestSize / 4); }
    int profile() const { return 0x13B100 + std::clamp(int(number(kStart)), 0, 3) * 0x188; }
    int32_t& number(int address) { return block_[size_t(address - kStart) / 4]; }
    const int32_t& number(int address) const { return block_[size_t(address - kStart) / 4]; }
    std::string text(int address) const;
    void write_text(int address, const std::string& text);
    std::vector<BestTime> table(int address) const;
    int enter(int address, const BestTime& time);
    void repair();

    struct OneLeague {
        int32_t won;
        LeagueNotes notes;
    };
    std::vector<int32_t> block_;
    std::array<OneLeague, kLeagues> leagues_{};
};

}  // namespace rally
