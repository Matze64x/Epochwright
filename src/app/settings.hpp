#pragma once

#include <filesystem>
#include <optional>

namespace app
{
// What the program remembers for the user, in a text file with a "name=value" per line.
struct Settings
{
	std::optional<std::filesystem::path> game_directory;
	// from 0 to 1
	float sound_volume = 0.7f;
	float music_volume = 0.6f;
	// whether an installed program looks for newer versions and installs them
	bool updates_automatically = true;

	bool operator==(const Settings&) const = default;
};

// the usual settings if there is no file yet; unknown lines are ignored
Settings load_settings(const std::filesystem::path& path);
// throws a std::runtime_error if it can't be written
void save_settings(const Settings& settings, const std::filesystem::path& path);
} // namespace app
