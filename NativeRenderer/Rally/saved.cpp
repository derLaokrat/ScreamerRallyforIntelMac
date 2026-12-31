// SPDX-License-Identifier: GPL-3.0-only
#include "saved.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <unistd.h>
#include <utility>

namespace rally {

namespace {
constexpr float kNobody = 3599.999f;            // stands for a time that was never driven
constexpr uint32_t kKey = 0x1B + 0x104F1;
constexpr const char* kFirstName = "MIL";       // in all tables at the beginning

float as_time(int32_t number) {
    float value;
    std::memcpy(&value, &number, 4);
    return value;
}
int32_t as_number(float value) {
    int32_t number;
    std::memcpy(&number, &value, 4);
    return number;
}
/// Where the times of the guests are, and the championships.
std::string beside(const std::string& path, const char* name) { return (std::filesystem::path(path).parent_path() / name).string(); }
constexpr const char *kGuestFile = "GUESTS.DAT", *kLeagueFile = "LEAGUES.DAT";

/// The numbers of a file, or none if it has not as many as wanted. 0: however many there are.
std::vector<int32_t> read(const std::string& path, size_t wanted) {
    std::vector<int32_t> numbers;
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return numbers;
    for (uint32_t number, n = 0; numbers.size() <= std::max(wanted, size_t(1) << 20) && std::fread(&number, 1, 4, file) == 4; ++n)
        numbers.push_back(int32_t((number ^ n) - n * kKey));
    std::fclose(file);
    if (wanted && numbers.size() != wanted) numbers.clear();
    return numbers;
}

bool write(const std::string& path, const std::vector<int32_t>& numbers) {
    std::vector<uint32_t> data(numbers.size());
    for (uint32_t n = 0; n < data.size(); ++n) data[n] = (uint32_t(numbers[n]) + n * kKey) ^ n;
    std::error_code failed;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), failed);
    const std::string fresh = path + ".new";
    std::FILE* file = std::fopen(fresh.c_str(), "wb");
    if (!file) return false;
    const size_t size = data.size() * 4;
    bool good = std::fwrite(data.data(), 1, size, file) == size && std::fflush(file) == 0 && ::fsync(fileno(file)) == 0;
    good = std::fclose(file) == 0 && good;
    return good && std::rename(fresh.c_str(), path.c_str()) == 0;
}

}  // namespace

Saved::Saved(int guests) : block_(size_t(kSize + guests * kGuestSize) / 4) {
    // The highest detail, three laps, normal opponents, and the volumes.
    for (const auto& [address, value] : {std::pair{0x13B078, 2}, {0x13B07C, 1}, {0x13B080, 1}, {0x13B09C, 1}, {0x13B0A4, 1},
                                        {0x13B0A8, kFull}, {0x13B0AC, kFull}, {0x13B0B0, 0x5fff}, {0x13B0B4, 2}})
        number(address) = value;
    for (int profile = 0; profile < 4; ++profile)
        for (int car = 0; car < 4; ++car)
            for (int setup = 0; setup < 4; ++setup)
                for (int place = 0; place < 6; ++place)
                    number(0x13B100 + profile * 0x188 + 8 + car * 0x60 + setup * 24 + 4 * place) = place == 2 ? 0 : 2;
    const auto fresh = [this](int address) {
        for (int line = 0; line < kLines; ++line) {
            number(address + 4 * line) = as_number(kNobody);
            write_text(address + 0x3C + 4 * line, kFirstName);
            number(address + 0xF0 + 4 * line) = line % 4;
        }
    };
    for (int kind = 0; kind < 3; ++kind)
        for (int track = 0; track < kTracks + guests; ++track) {
            fresh(lap_at(Kind(kind), track));
            for (int distance = 0; distance < kDistances; ++distance) fresh(total_at(Kind(kind), track, distance));
        }
}

bool Saved::load(const std::string& path) {
    const auto numbers = read(path, kSize / 4);
    if (numbers.empty()) return false;
    std::copy(numbers.begin(), numbers.end(), block_.begin());
    // Fewer guests than now, or more: everybody keeps his place.
    const auto times = read(beside(path, kGuestFile), 0);
    const size_t count = std::min(times.size(), block_.size() - kSize / 4) / (kGuestSize / 4) * (kGuestSize / 4);
    std::copy_n(times.begin(), count, block_.begin() + kSize / 4);
    leagues_ = {};
    if (const auto notes = read(beside(path, kLeagueFile), sizeof leagues_ / 4); !notes.empty()) std::memcpy(&leagues_, notes.data(), sizeof leagues_);
    repair();
    return true;
}

/// What another program, or a disk, may have made of the choices.
void Saved::repair() {
    const auto within = [](int32_t& value, int count) { value = value >= 0 && value < count ? value : 0; };
    within(number(kStart), 4);
    if (course() < kTracks || course() >= kTracks + guests()) within(course(), courses_open());
    within(league(), leagues_open());
    for (int player : {0, 1}) within(duel_car(player), cars_open()), within(by_hand(player), 2);
    constexpr int options[kSettings] = {2, 3, 4, 3, 2, 2, 2, 2};
    for (int n = 0; n < kSettings; ++n) within(setting(n), options[n]);
    // Nobody can choose a single lap any more. The last setting was whether there is music at all: now that is a volume.
    if (setting(Laps) == 0) setting(Laps) = 1;
    for (int which : {Music, Sounds})
        if (number(0x13B0A8 + 4 * which) < 0 || number(0x13B0A8 + 4 * which) > kFull) number(0x13B0A8 + 4 * which) = kFull;
    if (int32_t& no_music = setting(kSettings - 1); std::exchange(no_music, 0)) volume(Music, 0);
    const int fields[4] = {2, 3, 4, kTracks + guests()};
    for (int n = 0; n < 4; ++n) within(shown(n), fields[n]);
    within(car(), cars_open());
    for (int c = 0; c < 4; ++c)
        for (int setup = 1; setup < kSetups; ++setup)
            for (int place = 0; place < 6; ++place) within(part(c, setup, place), place == 2 ? 3 : 5);
}

void Saved::win_league(int league) {
    const auto at_least = [this](int address, int value) { number(address) = std::max(number(address), int32_t(value)); };
    at_least(0x13B064, std::min(league + 1, kLeagues - 1));
    at_least(0x13B060, kTracks - 3);
    if (league == kLeagues - 1) number(profile() + 4) = 1;
    leagues_[size_t(league)].won = 1;
}

bool Saved::save(const std::string& path) const {
    const auto own = block_.begin() + kSize / 4;
    std::vector<int32_t> notes(sizeof leagues_ / 4);
    std::memcpy(notes.data(), &leagues_, sizeof leagues_);
    return write(path, {block_.begin(), own}) && (own == block_.end() || write(beside(path, kGuestFile), {own, block_.end()})) &&
           write(beside(path, kLeagueFile), notes);
}

void Saved::name(const std::string& letters, int player) { write_text(kName + 4 * player, letters); }

std::string Saved::text(int address) const {
    char letters[5] = {};
    std::memcpy(letters, &number(address), 4);
    for (char& c : letters)
        if (c && (c < 0x20 || c > 0x7e)) return "";
    return letters;
}

void Saved::write_text(int address, const std::string& text) {
    char letters[4] = {};
    std::memcpy(letters, text.data(), std::min<size_t>(text.size(), 3));
    std::memcpy(&number(address), letters, 4);
}

std::vector<BestTime> Saved::table(int address) const {
    std::vector<BestTime> lines;
    for (int n = 0; n < kLines; ++n) {
        const float seconds = as_time(number(address + 4 * n));
        const bool driven = std::isfinite(seconds) && seconds > 0 && seconds < 3599;
        lines.push_back({driven ? double(seconds) : 0, driven ? text(address + 0x3C + 4 * n) : "", int(number(address + 0xF0 + 4 * n))});
    }
    return lines;
}

int Saved::enter(int address, const BestTime& time) {
    int line = 0;
    while (line < kLines && as_time(number(address + 4 * line)) < float(time.seconds)) ++line;
    if (line == kLines) return -1;
    for (const int column : {0, 0x3C, 0x78, 0xB4, 0xF0})        // time, name, replay, colour, car
        for (int n = kLines - 1; n > line; --n) number(address + column + 4 * n) = number(address + column + 4 * (n - 1));
    number(address + 4 * line) = as_number(float(time.seconds));
    write_text(address + 0x3C + 4 * line, time.name);
    number(address + 0x78 + 4 * line) = number(address + 0xB4 + 4 * line) = 0;
    number(address + 0xF0 + 4 * line) = time.car;
    return line;
}

}  // namespace rally
