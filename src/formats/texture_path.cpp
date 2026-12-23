#include "formats/texture_path.hpp"

#include <algorithm>
#include <string_view>

namespace formats
{
std::string remove_texture_extension(std::string path)
{
	constexpr std::string_view extension = ".sst";
	const auto is_equal = [](char a, char b) { return (a >= 'A' && a <= 'Z' ? char(a - 'A' + 'a') : a) == b; };
	if (path.size() >= extension.size() && std::ranges::equal(std::string_view(path).substr(path.size() - extension.size()), extension, is_equal)) path.resize(path.size() - extension.size());
	return path;
}
} // namespace formats
