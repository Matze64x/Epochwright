#include "app/settings.hpp"

#include <algorithm>
#include <array>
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
constexpr std::string_view second_game_directory_prefix = "second_game_directory=";
constexpr std::string_view third_game_directory_prefix = "third_game_directory=";
constexpr std::string_view sound_volume_prefix = "sound_volume=";
constexpr std::string_view music_volume_prefix = "music_volume=";
constexpr std::string_view player_name_prefix = "player_name=";
constexpr std::string_view player_key_prefix = "player_key=";
constexpr std::string_view host_address_prefix = "host_address=";
constexpr std::string_view updates_prefix = "updates=";
constexpr std::string_view fullscreen_prefix = "fullscreen=";
constexpr std::string_view window_size_prefix = "window_size=";
constexpr std::string_view fullscreen_size_prefix = "fullscreen_size=";
constexpr std::string_view shadows_prefix = "shadows=";
constexpr std::string_view title_prefix = "title=";
constexpr std::string_view edges_prefix = "move_at_edges=";
constexpr std::string_view antialiasing_prefix = "antialiasing=";
constexpr std::string_view frame_rate_prefix = "frame_rate=";
// spacing, shape and whether they stay together, as numbers
constexpr std::string_view formation_prefix = "formation=";
// followed by KeyActionInfo::id; the value is one key or two of them
constexpr std::string_view key_prefix = "key_";
// by ShadowQuality
constexpr std::array<std::string_view, 3> shadow_names{"off", "low", "high"};
// by render::FrameRate
constexpr std::array<std::string_view, 3> frame_rate_names{"vsync", "display", "unlimited"};

// stays the same if the text isn't a number
void read_volume(std::string_view text, float& volume)
{
	float value = 0.0f;
	const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
	if (result.ec == std::errc() && value >= 0.0f && value <= 1.0f) volume = value;
}

// such as "menu=27" or "move_up=1073741906,119"
void read_keys(std::string_view text, KeyMap& keys)
{
	const std::size_t separator = text.find('=');
	const auto action = std::ranges::find(key_actions, text.substr(0, separator), &KeyActionInfo::id);
	if (separator == std::string_view::npos || action == key_actions.end()) return;
	std::array<KeyCode, 2> values{};
	const char* const end = text.data() + text.size();
	const std::from_chars_result first = std::from_chars(text.data() + separator + 1, end, values[0]);
	if (first.ec != std::errc()) return;
	if (first.ptr != end && std::from_chars(first.ptr + 1, end, values[1]).ec != std::errc()) return;
	// nobody could get to the options in a game without it
	if (action == key_actions.begin() && values == std::array<KeyCode, 2>{}) return;
	keys[std::size_t(action - key_actions.begin())] = values;
}

void read_formation(std::string_view text, sim::Formation& formation)
{
	if (text.size() != 5 || text[1] != ',' || text[3] != ',') return;
	const uint32_t spacing = uint32_t(text[0] - '0');
	const uint32_t shape = uint32_t(text[2] - '0');
	if (spacing >= sim::Formation::spacing_count || shape >= sim::Formation::shape_count) return;
	formation = {.spacing = sim::Formation::Spacing(spacing), .shape = sim::Formation::Shape(shape), .keeps_pace = text[4] != '0'};
}

// such as "1920x1080"
std::optional<ScreenSize> read_size(std::string_view text)
{
	constexpr int min_size = 320;
	constexpr int max_size = 16384;
	const char* const end = text.data() + text.size();
	ScreenSize size;
	const std::from_chars_result width = std::from_chars(text.data(), end, size.width);
	if (width.ec != std::errc() || width.ptr == end || *width.ptr != 'x') return std::nullopt;
	const std::from_chars_result height = std::from_chars(width.ptr + 1, end, size.height);
	if (height.ec != std::errc() || std::min(size.width, size.height) < min_size || std::max(size.width, size.height) > max_size) return std::nullopt;
	return size;
}

std::optional<std::filesystem::path> read_directory(std::string_view text)
{
	try
	{
		return std::filesystem::path(text);
	}
	catch (const std::system_error&)
	{
		// not UTF-8; the player is asked for it again
		return std::nullopt;
	}
}
} // namespace

Settings load_settings(const std::filesystem::path& path)
{
	Settings settings;
	std::ifstream file(path);
	std::string line;
	while (std::getline(file, line))
	{
		if (line.starts_with(game_directory_prefix)) settings.game_directory = read_directory(std::string_view(line).substr(game_directory_prefix.size()));
		else if (line.starts_with(second_game_directory_prefix)) settings.second_game_directory = read_directory(std::string_view(line).substr(second_game_directory_prefix.size()));
		else if (line.starts_with(third_game_directory_prefix)) settings.third_game_directory = read_directory(std::string_view(line).substr(third_game_directory_prefix.size()));
		else if (line.starts_with(sound_volume_prefix)) read_volume(std::string_view(line).substr(sound_volume_prefix.size()), settings.preferences.sound_volume);
		else if (line.starts_with(music_volume_prefix)) read_volume(std::string_view(line).substr(music_volume_prefix.size()), settings.preferences.music_volume);
		else if (line.starts_with(player_name_prefix)) settings.player_name = line.substr(player_name_prefix.size());
		else if (line.starts_with(player_key_prefix)) std::from_chars(line.data() + player_key_prefix.size(), line.data() + line.size(), settings.player_key);
		else if (line.starts_with(host_address_prefix)) settings.host_address = line.substr(host_address_prefix.size());
		else if (line.starts_with(updates_prefix)) settings.updates_automatically = line.substr(updates_prefix.size()) != "off";
		else if (line.starts_with(title_prefix)) settings.preferences.shows_expansion_title = line.substr(title_prefix.size()) != "original";
		else if (line.starts_with(edges_prefix)) settings.preferences.moves_at_edges = line.substr(edges_prefix.size()) != "off";
		else if (line.starts_with(fullscreen_prefix)) settings.graphics.is_fullscreen = line.substr(fullscreen_prefix.size()) == "on";
		else if (line.starts_with(window_size_prefix)) settings.graphics.window_size = read_size(std::string_view(line).substr(window_size_prefix.size())).value_or(settings.graphics.window_size);
		else if (line.starts_with(fullscreen_size_prefix)) settings.graphics.fullscreen_size = read_size(std::string_view(line).substr(fullscreen_size_prefix.size()));
		else if (line.starts_with(frame_rate_prefix))
		{
			const auto name = std::ranges::find(frame_rate_names, std::string_view(line).substr(frame_rate_prefix.size()));
			if (name != frame_rate_names.end()) settings.graphics.frame_rate = render::FrameRate(name - frame_rate_names.begin());
		}
		else if (line.starts_with(antialiasing_prefix))
		{
			constexpr std::array<uint32_t, 4> counts{1, 2, 4, 8};
			uint32_t count = 0;
			std::from_chars(line.data() + antialiasing_prefix.size(), line.data() + line.size(), count);
			if (std::ranges::contains(counts, count)) settings.graphics.sample_count = count;
		}
		else if (line.starts_with(formation_prefix)) read_formation(std::string_view(line).substr(formation_prefix.size()), settings.formation);
		else if (line.starts_with(key_prefix)) read_keys(std::string_view(line).substr(key_prefix.size()), settings.keys);
		else if (line.starts_with(shadows_prefix))
		{
			settings.has_own_graphics = true;
			const auto name = std::ranges::find(shadow_names, std::string_view(line).substr(shadows_prefix.size()));
			if (name != shadow_names.end()) settings.graphics.shadows = ShadowQuality(name - shadow_names.begin());
		}
	}
	return settings;
}

void save_settings(const Settings& settings, const std::filesystem::path& path)
{
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	// the old ones survive if this fails
	std::filesystem::path new_path = path;
	new_path += ".new";
	std::ofstream file(new_path);
	if (settings.game_directory) file << game_directory_prefix << settings.game_directory->string() << '\n';
	if (settings.second_game_directory) file << second_game_directory_prefix << settings.second_game_directory->string() << '\n';
	if (settings.third_game_directory) file << third_game_directory_prefix << settings.third_game_directory->string() << '\n';
	file << sound_volume_prefix << settings.preferences.sound_volume << '\n' << music_volume_prefix << settings.preferences.music_volume << '\n' << updates_prefix << (settings.updates_automatically ? "automatic" : "off") << '\n';
	file << title_prefix << (settings.preferences.shows_expansion_title ? "expansion" : "original") << '\n';
	file << edges_prefix << (settings.preferences.moves_at_edges ? "on" : "off") << '\n';
	file << player_name_prefix << settings.player_name << '\n' << host_address_prefix << settings.host_address << '\n';
	if (settings.player_key != 0) file << player_key_prefix << settings.player_key << '\n';
	const GraphicsSettings& graphics = settings.graphics;
	file << fullscreen_prefix << (graphics.is_fullscreen ? "on" : "off") << '\n' << window_size_prefix << graphics.window_size.width << 'x' << graphics.window_size.height << '\n';
	if (graphics.fullscreen_size) file << fullscreen_size_prefix << graphics.fullscreen_size->width << 'x' << graphics.fullscreen_size->height << '\n';
	if (settings.has_own_graphics) file << shadows_prefix << shadow_names[std::size_t(graphics.shadows)] << '\n';
	file << antialiasing_prefix << graphics.sample_count << '\n' << frame_rate_prefix << frame_rate_names[std::size_t(graphics.frame_rate)] << '\n';
	file << formation_prefix << uint32_t(settings.formation.spacing) << ',' << uint32_t(settings.formation.shape) << ',' << uint32_t(settings.formation.keeps_pace) << '\n';
	// only what the player has changed
	for (std::size_t i = 0; i < key_action_count; i++)
	{
		if (settings.keys[i] != key_actions[i].usual_keys) file << key_prefix << key_actions[i].id << '=' << settings.keys[i][0] << ',' << settings.keys[i][1] << '\n';
	}
	file.close();
	if (!file) throw std::runtime_error("The settings can't be saved in " + path.string());
	std::filesystem::rename(new_path, path);
}
} // namespace app
