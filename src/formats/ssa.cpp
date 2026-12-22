#include "formats/ssa.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <stdexcept>

#include "formats/byte_reader.hpp"
#include "formats/dcl.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t header_byte_size = 16;
constexpr std::string_view archive_magic = "rass";
constexpr std::string_view packed_magic = "PK01";
constexpr std::size_t packed_header_byte_size = 12;
// far above what the game has, but keeps a damaged size from taking all memory
constexpr uint64_t max_properties_byte_size = 1 << 20;

bool has_magic(std::span<const std::byte> data, std::string_view magic)
{
	return data.size() >= magic.size() && std::ranges::equal(data.first(magic.size()), std::as_bytes(std::span(magic)));
}

std::vector<std::byte> read_file_range(const std::filesystem::path& path, uint64_t offset, uint64_t byte_size)
{
	std::ifstream file(path, std::ios::binary);
	std::vector<std::byte> data(byte_size);
	file.seekg(std::streamoff(offset));
	file.read(reinterpret_cast<char*>(data.data()), std::streamsize(byte_size));
	if (!file) throw std::runtime_error(std::format("Failed to read {} bytes at offset {} of {}", byte_size, offset, path.string()));
	return data;
}

std::string normalize_name(std::string_view name)
{
	std::string normalized(name);
	for (char& c : normalized)
	{
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return normalized;
}
} // namespace

SsaArchive::SsaArchive(const std::filesystem::path& path) : path(path)
{
	const uint64_t file_byte_size = std::filesystem::file_size(path);
	if (file_byte_size < header_byte_size) throw FormatError("The file is too short for an archive");
	const std::vector<std::byte> header = read_file_range(path, 0, header_byte_size);
	if (!has_magic(header, archive_magic)) throw FormatError("The file is not an SSA archive");
	ByteReader header_reader{std::span(header).subspan(archive_magic.size())};
	const uint32_t major_version = header_reader.read_u32();
	const uint32_t minor_version = header_reader.read_u32();
	if (major_version != 1 || minor_version != 0) throw FormatError(std::format("Unknown archive version {}.{}", major_version, minor_version));
	const uint64_t directory_byte_size = header_reader.read_u32();
	if (directory_byte_size > file_byte_size - header_byte_size) throw FormatError("The archive's directory reaches past its end");

	const std::vector<std::byte> directory = read_file_range(path, header_byte_size, directory_byte_size);
	ByteReader reader(directory);
	const uint64_t directory_end = header_byte_size + directory_byte_size;
	// the properties fill the space between the directory and the first entry
	uint64_t properties_end = file_byte_size;
	while (reader.get_position() < directory.size())
	{
		Entry entry;
		entry.name = reader.read_string();
		std::ranges::replace(entry.name, '\\', '/');
		entry.offset = reader.read_u32();
		const uint64_t last_offset = reader.read_u32();
		entry.byte_size = reader.read_u32();
		if (entry.offset < directory_end || last_offset >= file_byte_size || last_offset + 1 != entry.offset + entry.byte_size) throw FormatError(std::format("The archive's entry \"{}\" has an invalid position", entry.name));
		properties_end = std::min(properties_end, entry.offset);
		if (!indices.emplace(normalize_name(entry.name), entries.size()).second) throw FormatError(std::format("The archive has several entries named \"{}\"", entry.name));
		entries.push_back(std::move(entry));
	}

	const uint64_t properties_byte_size = properties_end - directory_end;
	if (properties_byte_size > max_properties_byte_size) throw FormatError("The archive's properties are too large");
	const std::vector<std::byte> property_data = read_file_range(path, directory_end, properties_byte_size);
	ByteReader property_reader(property_data);
	const uint32_t property_count = property_reader.read_u32();
	for (uint32_t i = 0; i < property_count; i++)
	{
		std::string name = property_reader.read_string();
		properties.push_back(Property{std::move(name), property_reader.read_string()});
	}
}

const SsaArchive::Entry* SsaArchive::find(std::string_view name) const
{
	const auto it = indices.find(normalize_name(name));
	return it == indices.end() ? nullptr : &entries[it->second];
}

std::vector<std::byte> SsaArchive::read(const Entry& entry) const
{
	std::vector<std::byte> data = read_file_range(path, entry.offset, entry.byte_size);
	if (!has_magic(data, packed_magic)) return data;
	const std::span<const std::byte> packed(data);
	ByteReader reader(packed.subspan(packed_magic.size()));
	const uint32_t unpacked_byte_size = reader.read_u32();
	if (reader.read_u32() != 0) throw FormatError(std::format("The packed entry \"{}\" has an unknown header", entry.name));
	return explode(packed.subspan(packed_header_byte_size), unpacked_byte_size);
}
} // namespace formats
