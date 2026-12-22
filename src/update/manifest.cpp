#include "update/manifest.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <system_error>

#include "update/system.hpp"

namespace update
{
namespace
{
constexpr std::string_view signature_prefix = "signature=";
// far more than an installer needs
constexpr uint64_t max_byte_size = uint64_t(1) << 30;

template <typename T>
std::optional<T> parse_number(std::string_view text)
{
	T value = 0;
	const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
	if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size()) return std::nullopt;
	return value;
}

std::string_view take_line(std::string_view& text)
{
	const std::size_t end = text.find('\n');
	std::string_view line = text.substr(0, end);
	text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
	if (line.ends_with('\r')) line.remove_suffix(1);
	return line;
}

// it becomes a part of a path and of a URL
bool is_file_name(std::string_view name)
{
	constexpr std::string_view others = "-_.";
	return !name.empty() && name.size() < 128 && name[0] != '.' && name.ends_with(".exe") && std::ranges::all_of(name, [&](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || others.contains(c); });
}
} // namespace

std::optional<Version> parse_version(std::string_view text)
{
	Version version;
	for (std::size_t i = 0; i < version.numbers.size(); i++)
	{
		const bool is_last = i + 1 == version.numbers.size();
		const std::size_t end = is_last ? text.size() : text.find('.');
		if (end == std::string_view::npos) return std::nullopt;
		const std::optional<uint32_t> number = parse_number<uint32_t>(text.substr(0, end));
		if (!number) return std::nullopt;
		version.numbers[i] = *number;
		text.remove_prefix(is_last ? end : end + 1);
	}
	return version;
}

std::string to_string(const Version& version)
{
	return std::to_string(version.numbers[0]) + "." + std::to_string(version.numbers[1]) + "." + std::to_string(version.numbers[2]);
}

Manifest parse_manifest(std::string_view text, std::string_view product, std::string_view public_key)
{
	const std::string_view first_line = take_line(text);
	if (!first_line.starts_with(signature_prefix)) throw UpdateError("The release's manifest has no signature");
	if (!is_signed(text, first_line.substr(signature_prefix.size()), public_key)) throw UpdateError("The release's manifest has a wrong signature");

	std::map<std::string_view, std::string_view> values;
	while (!text.empty())
	{
		const std::string_view line = take_line(text);
		if (const std::size_t separator = line.find('='); separator != std::string_view::npos) values[line.substr(0, separator)] = line.substr(separator + 1);
	}
	// the same key may sign the releases of other programs
	if (values["product"] != product) throw UpdateError("The release's manifest is for another program");
	const std::optional<Version> version = parse_version(values["version"]);
	const std::optional<uint64_t> replay_version = parse_number<uint64_t>(values["replay_version"]);
	const std::optional<uint64_t> byte_size = parse_number<uint64_t>(values["size"]);
	const std::string_view sha256 = values["sha256"];
	const bool is_hash = sha256.size() == 64 && sha256.find_first_not_of("0123456789abcdef") == std::string_view::npos;
	if (!version || !replay_version || !byte_size || *byte_size == 0 || *byte_size > max_byte_size || !is_hash || !is_file_name(values["file"])) throw UpdateError("The release's manifest is invalid");
	return {
		.version = *version,
		.replay_version = *replay_version,
		.file_name = std::string(values["file"]),
		.byte_size = *byte_size,
		.sha256 = std::string(sha256)
	};
}
} // namespace update
