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
    int way = 0, climb = 0;            // metres of a lap, and from its lowest point to its highest one, where that is worth telling
    /// On a course like this a single lap is a race.
    bool is_long() const { return way > 5000; }
};
/// Ours, in the order of the menus.
inline constexpr std::array<TrackInfo, 7> kTrackList{{{"China", 2, "Dirt, gravel, stone", 1}, {"Canada", 3, "Dirt, asphalt, grass", 3},
                                                      {"Rally Toscana", 4, "Asphalt, gravel, stone", 2}, {"Arizona", 5, "Sand, dirt", 3},
                                                      {"Sweden", 1, "Snow, ice", 3}, {"Wales", 0, "Asphalt, gravel, stone", 1},
                                                      {"Stadium", 6, "Asphalt, dirt", 3}}};

/// Of a race. In the rain the road gets slippery, all others are driven the same.
enum class Light { Day, Night, Fog, Rain, Count };
/// In the words of the game, for say().
constexpr const char* name_of(Light light) {
    return light == Light::Night ? "Night" : light == Light::Fog ? "Fog" : light == Light::Rain ? "Rain" : "Day";
}
/// The stadium has lamps and a roof. In Sweden it snows, and Arizona and Kenya are dry.
constexpr bool has(int course, Light light) {
    if (course == 6) return light == Light::Day;
    return light != Light::Rain || (course != 1 && course != 5 && course != 8);
}

/// A course of another game, that the private pack of a player can bring. It is made like one of
/// ours, and always open. Its number goes on after ours.
struct Guest {
    int number = 0;
    int like = 0;                      // the one of ours that has the same sky, music and tyres
    int difficulty = 1;
    std::string name, surface, origin;
    int way = 0, climb = 0;            // see TrackInfo
    TrackInfo info() const { return {name.c_str(), number, surface.c_str(), difficulty, way, climb}; }
};
/// Those that the library lists in guests.txt: a line for each, with tabs between number, like, difficulty,
/// name, surface, origin, and if one likes the way and the climb. Without that file there are none.
std::vector<Guest> guests_in(const std::string& library);

}  // namespace rally
