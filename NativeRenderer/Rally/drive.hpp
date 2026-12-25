// The best drive on a course, kept for another day.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <string>

#include "race.hpp"

namespace rally {

struct BestDrive {
    double lap = kNoTime;       // the best lap ever,
    Sectors sectors{kNoTime, kNoTime, kNoTime, kNoTime, kNoTime};   // and its parts
    Ghost ghost;                // the fastest race over the usual distance. No poses: none yet
};

std::optional<BestDrive> load_drive(const std::string& path);
bool save_drive(const std::string& path, const BestDrive& drive);

}  // namespace rally
