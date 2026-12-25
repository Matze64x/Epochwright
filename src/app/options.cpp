#include "app/options.hpp"

#include <charconv>
#include <cmath>
#include <string_view>

namespace app
{
const char* const usage =
	"Without options, the program shows the main menu. Options:\n"
	"  --game <directory>   where the game is installed, instead of the one that the program found or was told\n"
	"  --model <name>       browse the game's models instead, starting with this one\n"
	"  --choose-game        show the start menu, also to scripts\n"
	"  --second-game <directory>  where Empire Earth II is installed, to play it instead; --model and --map show its models and maps, unless\n"
	"                       it is a skirmish on one of them: second:<name of the map>:<numbers of a skirmish>\n"
	"  --third-game <directory>  the same for Empire Earth III, whose skirmishes are third:<name of the map>:<numbers of a skirmish>\n"
	"  --map <name>         start on the map of the scenario whose name contains <name>, or a skirmish as it is called in replays:\n"
	"                       skirmish:<number>,<kind>,<size>,<players>,<resources>,<epoch>,<difficulty>,<1 for a demo>\n"
	"  --simulate <seconds> let the game run that long without a window and tell how it went; needs --map\n"
	"  --host               host a multiplayer game; --map is then a skirmish with places for people\n"
	"  --join <address>     join a multiplayer game\n"
	"  --local              multiplayer games that are hosted can only be joined from this machine\n"
	"  --speed <factor>     how many times faster than usual the game runs; needs --map\n"
	"  --distance <cells>   look at the map from this distance; needs --map\n"
	"  --look-at <x>,<y>    look at this cell instead of the middle of the map; needs --distance\n"
	"  --record <file>      write the commands of the map's game to a file at the end; needs --map\n"
	"  --replay <file>      give the commands from this file at first; needs --map\n"
	"  --continue <file>    go on with a game from the end of this replay; needs --map\n"
	"  --check-replay <file>  check that a recorded game leads to the same state, without a window\n"
	"  --gpu <name>         use the GPU whose name contains <name>\n"
	"  --reveal-map         no fog of war\n"
	"  --mute               no sound\n"
	"  --window <w>,<h>     the size of the window\n"
	"  --input <file>       plays mouse and keyboard input from a file, for automated checks (see input_script.hpp)\n"
	"  --user-data <directory>  where saved games, settings and the log are\n"
	"  --update-url <url>   look for updates there, to try them out\n"
	"  --validation         enable the Vulkan validation layer\n"
	"  --frames <count>     quit after <count> frames\n"
	"  --screenshot <file>  write the last frame as a PPM image; needs --frames\n"
	"  --crash <kind>       crash after a second, to try out the report: error, graphics, memory or abort\n"
	"  --help               show this text\n";

namespace
{
constexpr uint32_t max_count = 1000000;

std::optional<float> parse_float(std::string_view text)
{
	float value = 0.0f;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	if (error != std::errc() || end != text.data() + text.size() || !std::isfinite(value)) return std::nullopt;
	return value;
}
} // namespace

std::expected<Options, std::string> parse_options(std::span<const char* const> arguments)
{
	Options options;
	for (std::size_t i = 0; i < arguments.size(); i++)
	{
		const std::string_view name = arguments[i];
		if (name == "--help") options.show_help = true;
		else if (name == "--validation") options.validation = true;
		else if (name == "--reveal-map") options.reveals_map = true;
		else if (name == "--mute") options.is_muted = true;
		else if (name == "--choose-game") options.chooses_game = true;
		else if (name == "--host") options.hosts = true;
		else if (name == "--local") options.is_local = true;
		else if (name == "--game" || name == "--second-game" || name == "--third-game" || name == "--model" || name == "--map" || name == "--distance" || name == "--look-at" || name == "--record" || name == "--replay" || name == "--continue" || name == "--check-replay" || name == "--gpu" || name == "--join" || name == "--user-data" || name == "--update-url" || name == "--window" || name == "--input" || name == "--simulate" || name == "--speed" || name == "--frames" || name == "--screenshot" || name == "--crash")
		{
			if (++i == arguments.size()) return std::unexpected(std::string(name) + " needs a value");
			const std::string_view value = arguments[i];
			if (name == "--game") options.game_directory = value;
			else if (name == "--second-game") options.second_game_directory = value;
			else if (name == "--third-game") options.third_game_directory = value;
			else if (name == "--model") options.model_name = value;
			else if (name == "--map") options.map_name = value;
			else if (name == "--record") options.record_path = value;
			else if (name == "--replay") options.replay_path = value;
			else if (name == "--continue") options.continue_path = value;
			else if (name == "--check-replay") options.check_replay_path = value;
			else if (name == "--join") options.host_address = value;
			else if (name == "--gpu") options.gpu_name = value;
			else if (name == "--input") options.input_path = value;
			else if (name == "--user-data") options.user_directory = value;
			else if (name == "--update-url") options.update_url = value;
			else if (name == "--screenshot") options.screenshot_path = value;
			else if (name == "--crash")
			{
				constexpr std::array<std::string_view, 4> kinds{"error", "graphics", "memory", "abort"};
				const auto kind = std::ranges::find(kinds, value);
				if (kind == kinds.end()) return std::unexpected("--crash needs error, graphics, memory or abort, not \"" + std::string(value) + "\"");
				options.crash_kind = Options::CrashKind(kind - kinds.begin());
			}
			else if (name == "--distance")
			{
				options.map_distance = parse_float(value);
				if (!options.map_distance || !(*options.map_distance > 0.0f)) return std::unexpected("--distance needs a positive number, not \"" + std::string(value) + "\"");
			}
			else if (name == "--window")
			{
				const std::size_t separator = value.find(',');
				const std::optional<float> width = parse_float(value.substr(0, separator));
				const std::optional<float> height = separator == std::string_view::npos ? std::nullopt : parse_float(value.substr(separator + 1));
				if (!width || !height || *width < 320.0f || *height < 240.0f || *width > 16384.0f || *height > 16384.0f) return std::unexpected("--window needs a size like 1280,720, not \"" + std::string(value) + "\"");
				options.window_size = {uint32_t(*width), uint32_t(*height)};
			}
			else if (name == "--look-at")
			{
				const std::size_t separator = value.find(',');
				const std::optional<float> x = parse_float(value.substr(0, separator));
				const std::optional<float> y = separator == std::string_view::npos ? std::nullopt : parse_float(value.substr(separator + 1));
				if (!x || !y) return std::unexpected("--look-at needs two numbers like 20,30, not \"" + std::string(value) + "\"");
				options.map_target = {*x, *y};
			}
			else
			{
				uint32_t count = 0;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
				if (error != std::errc() || end != value.data() + value.size() || count == 0 || count > max_count) return std::unexpected(std::string(name) + " needs a positive number, not \"" + std::string(value) + "\"");
				if (name == "--frames") options.frame_limit = count;
				else if (name == "--simulate") options.simulated_seconds = count;
				else options.speed = int(count);
			}
		}
		else return std::unexpected("Unknown option \"" + std::string(name) + "\"");
	}
	if (options.screenshot_path && !options.frame_limit) return std::unexpected("--screenshot needs --frames");
	if ((options.hosts && options.map_name.empty()) || (options.host_address && !options.map_name.empty())) return std::unexpected("--host needs --map, which --join gets from the host");
	if (options.simulated_seconds && options.map_name.empty() && !options.host_address) return std::unexpected("--simulate needs --map or --join");
	if (options.speed != 1 && options.map_name.empty()) return std::unexpected("--speed needs --map");
	if (options.map_distance && options.map_name.empty()) return std::unexpected("--distance needs --map");
	if ((options.record_path || options.replay_path) && options.map_name.empty() && !options.host_address) return std::unexpected("--record and --replay need --map or --join");
	if (options.continue_path && options.map_name.empty()) return std::unexpected("--continue needs --map");
	if (options.map_target && !options.map_distance) return std::unexpected("--look-at needs --distance");
	if (!options.map_name.empty() && !options.model_name.empty()) return std::unexpected("--map and --model exclude each other");
	return options;
}
} // namespace app
