// The words of the pages, in English and German.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

namespace rally {

/// A text of the menus in the language of the player. Parts between commas are translated one
/// by one, and what is not known stays as it is: names, times, numbers.
std::string say(const std::string& english);
/// 1291 as "1,291" or "1.291". `decimals`: so many of the last digits lie behind the point.
std::string number_text(int number, int decimals = 0);

}  // namespace rally
