#pragma once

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
	// quits after this many drawn frames, for automated checks
	std::optional<uint32_t> frame_limit;
	// written from the last frame before quitting, so it needs a frame limit
	std::optional<std::string> screenshot_path;
};

extern const char* const usage;

// the arguments without the program's name; the error is a message for the user
std::expected<Options, std::string> parse_options(std::span<const char* const> arguments);
} // namespace app
