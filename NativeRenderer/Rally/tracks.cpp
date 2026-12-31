// SPDX-License-Identifier: GPL-3.0-only
#include "tracks.hpp"

#include <fstream>
#include <sstream>

namespace rally {

std::vector<Guest> guests_in(const std::string& library) {
    std::vector<Guest> guests;
    std::ifstream file(library + "/guests.txt");
    for (std::string line; std::getline(file, line);) {
        std::istringstream words(line);
        Guest g;
        if (!(words >> g.number >> g.like >> g.difficulty)) continue;
        words.ignore();
        std::getline(words, g.name, '\t'), std::getline(words, g.surface, '\t'), std::getline(words, g.origin, '\t');
        if (!(words >> g.way >> g.climb)) g.way = g.climb = 0;
        const bool known = g.number == int(kTrackList.size() + guests.size()) && g.like >= 0 && g.like < int(kTrackList.size()) &&
                           g.difficulty >= 1 && g.difficulty <= 3 && !g.name.empty() && !g.origin.empty();
        if (!known) break;             // the numbers must not have a gap
        guests.push_back(std::move(g));
    }
    return guests;
}

}  // namespace rally
