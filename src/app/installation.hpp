#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace app
{
// which part of the series
enum class Game : uint8_t
{
	// with or without its expansion
	First,
	Second,
	Third
};

// The directory of the game in or around the one that was chosen, such as the one for the GOG version's two games, or the game's
// Data directory. The error is a message for the user.
std::expected<std::filesystem::path, std::string> find_game_in(const std::filesystem::path& chosen, Game game = Game::First);

// where the game is installed, from the usual places and what installers have registered in Windows, or what Wine has on Linux; without duplicates
std::vector<std::filesystem::path> find_installations(Game game = Game::First);
// The Art of Conquest that belongs to the game in this directory, which is installed next to it; none if there isn't any.
std::optional<std::filesystem::path> find_expansion(const std::filesystem::path& game_directory);
} // namespace app
