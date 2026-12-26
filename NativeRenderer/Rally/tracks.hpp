// The courses that one can choose: those of the game, and guests from other games.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <string>
#include <vector>

namespace rally {

struct TrackInfo {
    const char* name;
    int number;                        // in the game
    const char* surface;
    int difficulty;                    // 1 ... 3
};
/// Ours, in the order of the menus.
inline constexpr std::array<TrackInfo, 7> kTrackList{{{"China", 2, "Dirt, gravel, stone", 1}, {"Canada", 3, "Dirt, asphalt, grass", 3},
                                                      {"Italy", 4, "Dirt, stone, asphalt, grass", 2}, {"Arizona", 5, "Sand, dirt", 3},
                                                      {"Sweden", 1, "Snow, ice", 3}, {"Wales", 0, "Asphalt, gravel, stone", 1},
                                                      {"Stadium", 6, "Asphalt, dirt", 3}}};

/// A course of another game, that the private pack of a player can bring. It is made like one of
/// ours, and always open. Its number goes on after ours.
struct Guest {
    int number = 0;
    int like = 0;                      // the one of ours that has the same sky, music and tyres
    int difficulty = 1;
    std::string name, surface, origin;
    TrackInfo info() const { return {name.c_str(), number, surface.c_str(), difficulty}; }
};
/// Those that the library lists in guests.txt: a line for each, with tabs between number, like, difficulty,
/// name, surface and origin. Without that file there are none.
std::vector<Guest> guests_in(const std::string& library);

}  // namespace rally
