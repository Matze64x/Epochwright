#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace app
{
// The directory of the game in or around the one that was chosen, such as the one for the GOG version's two games, or the game's
// Data directory. The error is a message for the user.
std::expected<std::filesystem::path, std::string> find_game_in(const std::filesystem::path& chosen);

// where the game is installed, from the usual places and what installers have registered in Windows; without duplicates
std::vector<std::filesystem::path> find_installations();
} // namespace app
