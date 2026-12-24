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
// ZIP archives, in which the second and third game keep their files. Reading is const and opens the file anew, so threads can share one.
class ZipArchive
{
public:
	struct Entry
	{
		// among the files of the archive
		std::size_t file;
		// as stored, but with forward slashes
		std::string name;
		// of the entry's own header, which the data follows
		uint64_t offset;
		uint32_t packed_byte_size;
		uint32_t byte_size;
		uint32_t checksum;
		bool is_deflated;
	};

	// throws a FormatError if the file isn't a valid archive, a std::runtime_error if it can't be read
	explicit ZipArchive(const std::filesystem::path& path);
	// Adds what another file has, as patches and the expansion do: its entries take the place of those with the same name.
	void add(const std::filesystem::path& path);

	// without directories
	std::span<const Entry> get_entries() const { return entries; }
	// ignores the case of ASCII letters and the kind of slashes; nullptr if there is none
	const Entry* find(std::string_view name) const;
	// the entry's contents, whose checksum has to be right
	std::vector<std::byte> read(const Entry& entry) const;

private:
	std::vector<std::filesystem::path> paths;
	std::vector<Entry> entries;
	std::unordered_map<std::string, std::size_t> indices;
};
} // namespace formats
