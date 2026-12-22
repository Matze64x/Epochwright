#include "app/options.hpp"

#include <charconv>
#include <string_view>

namespace app
{
const char* const usage =
	"Usage: engine [options]\n"
	"  --gpu <name>         use the GPU whose name contains <name>\n"
	"  --validation         enable the Vulkan validation layer\n"
	"  --frames <count>     quit after <count> frames\n"
	"  --screenshot <file>  write the last frame as a PPM image; needs --frames\n"
	"  --help               show this text\n";

std::expected<Options, std::string> parse_options(std::span<const char* const> arguments)
{
	Options options;
	for (std::size_t i = 0; i < arguments.size(); i++)
	{
		const std::string_view name = arguments[i];
		if (name == "--help") options.show_help = true;
		else if (name == "--validation") options.validation = true;
		else if (name == "--gpu" || name == "--frames" || name == "--screenshot")
		{
			if (++i == arguments.size()) return std::unexpected(std::string(name) + " needs a value");
			const std::string_view value = arguments[i];
			if (name == "--gpu") options.gpu_name = value;
			else if (name == "--screenshot") options.screenshot_path = value;
			else
			{
				uint32_t count = 0;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
				if (error != std::errc() || end != value.data() + value.size() || count == 0) return std::unexpected("--frames needs a positive number, not \"" + std::string(value) + "\"");
				options.frame_limit = count;
			}
		}
		else return std::unexpected("Unknown option \"" + std::string(name) + "\"");
	}
	if (options.screenshot_path && !options.frame_limit) return std::unexpected("--screenshot needs --frames");
	return options;
}
} // namespace app
