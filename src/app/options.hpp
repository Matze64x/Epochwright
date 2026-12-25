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
	// where the game is installed
	std::optional<std::string> game_directory;
	// where Empire Earth II is installed, whose models or maps are shown then
	std::optional<std::string> second_game_directory;
	std::optional<std::string> third_game_directory;
	// starts with the choice between the games, which automated input doesn't get otherwise
	bool chooses_game = false;
	// the model to start with
	std::string model_name;
	// part of the name of a scenario
	std::string map_name;
	// how far the map is away at first, in cells
	std::optional<float> map_distance;
	// the cell of the map to look at first
	std::optional<std::array<float, 2>> map_target;
	// the commands of the map's game are read from and written to these files
	std::optional<std::string> replay_path;
	// is run again to its end, from where the game goes on
	std::optional<std::string> continue_path;
	std::optional<std::string> record_path;
	// only checks that a replay leads to the same game, without a window
	std::optional<std::string> check_replay_path;
	// starts with a multiplayer game: one that others join, with the settings of the map, or the one at this address
	bool hosts = false;
	std::optional<std::string> host_address;
	// others can only join from this machine
	bool is_local = false;
	// for saved games, settings and the log, instead of the usual one
	std::optional<std::string> user_directory;
	// Where updates come from instead of the usual address, for trying them out. The program looks for them there even if it isn't
	// installed, but only an installed one can be replaced.
	std::optional<std::string> update_url;
	// how many times faster than usual the game runs
	int speed = 1;
	// shows the whole map without a fog of war
	bool reveals_map = false;
	bool is_muted = false;
	// runs the match without a window for this many seconds of the game and prints how it went
	std::optional<uint32_t> simulated_seconds;
	// input that is given automatically, see InputScript
	std::optional<std::string> input_path;
	// in window coordinates
	std::optional<std::array<uint32_t, 2>> window_size;
	// quits after this many drawn frames, for automated checks
	std::optional<uint32_t> frame_limit;
	// written from the last frame before quitting, so it needs a frame limit
	std::optional<std::string> screenshot_path;
	// to try out how a crash is reported
	enum class CrashKind
	{
		Error,
		Graphics,
		Memory,
		Abort
	};
	std::optional<CrashKind> crash_kind;
};

extern const char* const usage;

// the arguments without the program's name; the error is a message for the user
std::expected<Options, std::string> parse_options(std::span<const char* const> arguments);
} // namespace app
