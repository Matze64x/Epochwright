#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace update
{
// something is wrong with an update, or it can't be loaded
class UpdateError : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
};

struct Version
{
	std::array<uint32_t, 3> numbers{};

	auto operator<=>(const Version&) const = default;
};

// "1.2.3" and nothing else
std::optional<Version> parse_version(std::string_view text);
std::string to_string(const Version& version);

// What the newest release says about itself. It is a text with a "name=value" per line, of which the first one is the signature of
// everything after that line.
struct Manifest
{
	Version version;
	// sim::replay_version of the release, which tells whether it can continue the saved games
	uint64_t replay_version = 0;
	// the installer, next to the manifest
	std::string file_name;
	uint64_t byte_size = 0;
	// in lower case hexadecimal digits
	std::string sha256;
};

// Throws an UpdateError unless it is for this product and signed with the private part of the key, given in hexadecimal digits.
Manifest parse_manifest(std::string_view text, std::string_view product, std::string_view public_key);
} // namespace update
