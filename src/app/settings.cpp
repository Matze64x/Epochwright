#include "app/settings.hpp"

#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace app
{
namespace
{
constexpr std::string_view game_directory_prefix = "game_directory=";
constexpr std::string_view sound_volume_prefix = "sound_volume=";
constexpr std::string_view music_volume_prefix = "music_volume=";
constexpr std::string_view updates_prefix = "updates=";

// stays the same if the text isn't a number
void read_volume(std::string_view text, float& volume)
{
	float value = 0.0f;
	const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
	if (result.ec == std::errc() && value >= 0.0f && value <= 1.0f) volume = value;
}
} // namespace

Settings load_settings(const std::filesystem::path& path)
{
	Settings settings;
	std::ifstream file(path);
	std::string line;
	while (std::getline(file, line))
	{
		if (line.starts_with(game_directory_prefix)) settings.game_directory = line.substr(game_directory_prefix.size());
		else if (line.starts_with(sound_volume_prefix)) read_volume(std::string_view(line).substr(sound_volume_prefix.size()), settings.sound_volume);
		else if (line.starts_with(music_volume_prefix)) read_volume(std::string_view(line).substr(music_volume_prefix.size()), settings.music_volume);
		else if (line.starts_with(updates_prefix)) settings.updates_automatically = line.substr(updates_prefix.size()) != "off";
	}
	return settings;
}

void save_settings(const Settings& settings, const std::filesystem::path& path)
{
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	std::ofstream file(path);
	if (settings.game_directory) file << game_directory_prefix << settings.game_directory->string() << '\n';
	file << sound_volume_prefix << settings.sound_volume << '\n' << music_volume_prefix << settings.music_volume << '\n' << updates_prefix << (settings.updates_automatically ? "automatic" : "off") << '\n';
	file.close();
	if (!file) throw std::runtime_error("The settings can't be saved in " + path.string());
}
} // namespace app
