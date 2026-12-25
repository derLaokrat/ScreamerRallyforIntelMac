// The words of the pages, in English and German.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace rally {

/// A text of the menus in the language of the player. Parts between commas are translated one
/// by one, and what is not known stays as it is: names, times, numbers.
std::string say(const std::string& english);

}  // namespace rally
