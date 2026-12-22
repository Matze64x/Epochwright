#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

namespace app
{
struct Options
{
	bool show_help = false;
	bool validation = false;
	std::string gpu_name;
	// where the game is installed, and the model in it to start with
	std::optional<std::string> game_directory;
	std::string model_name;
	// part of the name of a scenario
	std::string map_name;
	// how far the map is away at first, in cells
	std::optional<float> map_distance;
	// the cell of the map to look at first
	std::optional<std::array<float, 2>> map_target;
	// the commands of the map's game are read from and written to these files
	std::optional<std::string> replay_path;
	std::optional<std::string> record_path;
	// only checks that a replay leads to the same game, without a window
	std::optional<std::string> check_replay_path;
	// quits after this many drawn frames, for automated checks
	std::optional<uint32_t> frame_limit;
	// written from the last frame before quitting, so it needs a frame limit
	std::optional<std::string> screenshot_path;
};

extern const char* const usage;

// the arguments without the program's name; the error is a message for the user
std::expected<Options, std::string> parse_options(std::span<const char* const> arguments);
} // namespace app
