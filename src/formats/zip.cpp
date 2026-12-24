#include "formats/zip.hpp"

#include <algorithm>
#include <array>
#include <format>

#include "formats/archive_helpers.hpp"
#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/inflate.hpp"

namespace formats
{
namespace
{
constexpr uint32_t local_header_magic = 0x04034b50;
constexpr uint32_t directory_entry_magic = 0x02014b50;
constexpr uint32_t directory_end_magic = 0x06054b50;
constexpr std::size_t local_header_byte_size = 30;
constexpr std::size_t directory_end_byte_size = 22;
constexpr std::size_t max_comment_byte_size = 0xffff;
constexpr uint16_t encrypted_flag = 1;
constexpr uint16_t stored_method = 0;
constexpr uint16_t deflated_method = 8;

constexpr std::array<uint32_t, 256> checksum_table = []
{
	std::array<uint32_t, 256> table{};
	for (uint32_t i = 0; i < table.size(); i++)
	{
		uint32_t value = i;
		for (int bit = 0; bit < 8; bit++) value = (value >> 1) ^ ((value & 1) != 0 ? 0xedb88320u : 0u);
		table[i] = value;
	}
	return table;
}();

uint32_t get_checksum(std::span<const std::byte> data)
{
	uint32_t value = 0xffffffff;
	for (const std::byte byte : data) value = (value >> 8) ^ checksum_table[(value ^ std::to_integer<uint32_t>(byte)) & 0xff];
	return ~value;
}

struct Directory
{
	uint64_t offset;
	uint32_t byte_size;
	uint32_t entry_count;
};

// it is described at the end of the file, where only a comment may follow
Directory find_directory(const std::filesystem::path& path)
{
	const uint64_t file_byte_size = std::filesystem::file_size(path);
	const uint64_t tail_byte_size = std::min<uint64_t>(file_byte_size, directory_end_byte_size + max_comment_byte_size);
	const std::vector<std::byte> tail = read_file_range(path, file_byte_size - tail_byte_size, tail_byte_size);
	for (std::size_t start = tail.size() < directory_end_byte_size ? 0 : tail.size() - directory_end_byte_size + 1; start > 0; start--)
	{
		ByteReader reader(std::span(tail).subspan(start - 1));
		if (reader.read_u32() != directory_end_magic) continue;
		// which part of the archive this is, and how many entries this part has
		reader.read_bytes(6);
		Directory directory{};
		directory.entry_count = reader.read_u16();
		directory.byte_size = reader.read_u32();
		directory.offset = reader.read_u32();
		const std::size_t comment_byte_size = reader.read_u16();
		if (comment_byte_size != reader.get_remaining()) continue;
		if (directory.offset + directory.byte_size > file_byte_size) throw FormatError("The archive's directory reaches past its end");
		return directory;
	}
	throw FormatError("The file is not a ZIP archive");
}
} // namespace

ZipArchive::ZipArchive(const std::filesystem::path& path)
{
	add(path);
}

void ZipArchive::add(const std::filesystem::path& path)
{
	const Directory directory = find_directory(path);
	const std::vector<std::byte> data = read_file_range(path, directory.offset, directory.byte_size);
	const std::size_t file = paths.size();
	paths.push_back(path);
	ByteReader reader(data);
	for (uint32_t i = 0; i < directory.entry_count; i++)
	{
		if (reader.read_u32() != directory_entry_magic) throw FormatError("The archive's directory is damaged");
		// the versions that are needed
		reader.read_bytes(4);
		const uint16_t flags = reader.read_u16();
		const uint16_t method = reader.read_u16();
		// the time
		reader.read_bytes(4);
		Entry entry{.file = file, .name = {}, .offset = 0, .packed_byte_size = 0, .byte_size = 0, .checksum = reader.read_u32(), .is_deflated = method == deflated_method};
		entry.packed_byte_size = reader.read_u32();
		entry.byte_size = reader.read_u32();
		const std::size_t name_byte_size = reader.read_u16();
		const std::size_t extra_byte_size = std::size_t(reader.read_u16());
		const std::size_t comment_byte_size = reader.read_u16();
		// in which part it is, and its attributes
		reader.read_bytes(8);
		entry.offset = reader.read_u32();
		entry.name = to_utf8(reader.read_bytes(name_byte_size));
		reader.read_bytes(extra_byte_size + comment_byte_size);
		std::ranges::replace(entry.name, '\\', '/');
		if (entry.name.ends_with('/')) continue;
		if ((flags & encrypted_flag) != 0) throw FormatError(std::format("The archive's entry \"{}\" is encrypted", entry.name));
		if (method != stored_method && method != deflated_method) throw FormatError(std::format("The archive's entry \"{}\" is packed in an unknown way", entry.name));
		if (method == stored_method && entry.packed_byte_size != entry.byte_size) throw FormatError(std::format("The archive's entry \"{}\" has an invalid size", entry.name));
		// the first data byte is only known from the entry's own header
		if (entry.offset + local_header_byte_size + entry.packed_byte_size > directory.offset) throw FormatError(std::format("The archive's entry \"{}\" has an invalid position", entry.name));
		const auto [index, is_new] = indices.emplace(normalize_entry_name(entry.name), entries.size());
		if (is_new) entries.push_back(std::move(entry));
		// a later entry counts, also within a file
		else entries[index->second] = std::move(entry);
	}
}

const ZipArchive::Entry* ZipArchive::find(std::string_view name) const
{
	const auto it = indices.find(normalize_entry_name(name));
	return it == indices.end() ? nullptr : &entries[it->second];
}

std::vector<std::byte> ZipArchive::read(const Entry& entry) const
{
	const std::filesystem::path& path = paths.at(entry.file);
	const std::vector<std::byte> header = read_file_range(path, entry.offset, local_header_byte_size);
	ByteReader reader(header);
	if (reader.read_u32() != local_header_magic) throw FormatError(std::format("The archive's entry \"{}\" has a damaged header", entry.name));
	// what the directory has as well
	reader.read_bytes(22);
	const uint64_t name_byte_size = reader.read_u16();
	const uint64_t extra_byte_size = reader.read_u16();
	const uint64_t offset = entry.offset + local_header_byte_size + name_byte_size + extra_byte_size;
	if (offset + entry.packed_byte_size > std::filesystem::file_size(path)) throw FormatError(std::format("The archive's entry \"{}\" reaches past its end", entry.name));
	std::vector<std::byte> data = read_file_range(path, offset, entry.packed_byte_size);
	if (entry.is_deflated) data = inflate(data, entry.byte_size);
	if (get_checksum(data) != entry.checksum) throw FormatError(std::format("The archive's entry \"{}\" is damaged", entry.name));
	return data;
}
} // namespace formats
