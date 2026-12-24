#include "formats/archive_helpers.hpp"

#include <format>
#include <fstream>
#include <stdexcept>

namespace formats
{
std::vector<std::byte> read_file_range(const std::filesystem::path& path, uint64_t offset, uint64_t byte_size)
{
	std::ifstream file(path, std::ios::binary);
	std::vector<std::byte> data(byte_size);
	file.seekg(std::streamoff(offset));
	file.read(reinterpret_cast<char*>(data.data()), std::streamsize(byte_size));
	if (!file) throw std::runtime_error(std::format("Failed to read {} bytes at offset {} of {}", byte_size, offset, path.string()));
	return data;
}

std::string normalize_entry_name(std::string_view name)
{
	std::string normalized(name);
	for (char& c : normalized)
	{
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return normalized;
}
} // namespace formats
