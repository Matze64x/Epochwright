#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace formats
{
// The game's archives (see docs/formats/ssa.md). Reading is const and opens the file anew, so threads can share one.
class SsaArchive
{
public:
	struct Entry
	{
		// among the files of the archive
		std::size_t file;
		// as stored, but with forward slashes
		std::string name;
		uint64_t offset;
		// as stored, so before unpacking
		uint32_t byte_size;
	};

	struct Property
	{
		std::string name;
		std::string value;
	};

	// an empty one
	SsaArchive() = default;
	// throws a FormatError if the file isn't a valid archive, a std::runtime_error if it can't be read
	explicit SsaArchive(const std::filesystem::path& path);
	// Adds what another file has, as the expansion does: its entries take the place of those with the same name.
	void add(const std::filesystem::path& path);

	std::span<const Entry> get_entries() const { return entries; }
	std::span<const Property> get_properties() const { return properties; }
	// ignores the case of ASCII letters and the kind of slashes, like the game; nullptr if there is none
	const Entry* find(std::string_view name) const;
	// the entry's contents, unpacked if necessary
	std::vector<std::byte> read(const Entry& entry) const;

private:
	std::vector<std::filesystem::path> paths;
	std::vector<Entry> entries;
	std::vector<Property> properties;
	std::unordered_map<std::string, std::size_t> indices;
};
} // namespace formats
