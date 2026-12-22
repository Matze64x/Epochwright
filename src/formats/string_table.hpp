#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>

namespace formats
{
// The texts for the player in the language of the game, from the string resources of its Language.dll, as UTF-8. The tables refer
// to them by number.
std::map<uint32_t, std::string> read_string_table(std::span<const std::byte> library);
} // namespace formats
