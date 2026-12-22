#include "app/settings.hpp"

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
} // namespace

Settings load_settings(const std::filesystem::path& path)
{
	Settings settings;
	std::ifstream file(path);
	std::string line;
	while (std::getline(file, line))
	{
		if (line.starts_with(game_directory_prefix)) settings.game_directory = line.substr(game_directory_prefix.size());
	}
	return settings;
}

void save_settings(const Settings& settings, const std::filesystem::path& path)
{
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	std::ofstream file(path);
	if (settings.game_directory) file << game_directory_prefix << settings.game_directory->string() << '\n';
	file.close();
	if (!file) throw std::runtime_error("The settings can't be saved in " + path.string());
}
} // namespace app
