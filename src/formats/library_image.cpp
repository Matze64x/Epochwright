#include "formats/library_image.hpp"

#include <algorithm>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr uint32_t max_image_size = 16u << 20u;
constexpr uint32_t max_entry_count = 1u << 16u;
constexpr uint16_t x86_machine = 0x14c;
constexpr uint16_t optional_header_magic = 0x10b;

struct Directory
{
	uint32_t address = 0;
	uint32_t size = 0;
};

ByteReader read_at(std::span<const std::byte> data, std::size_t position)
{
	if (position > data.size()) throw FormatError("A library refers to something outside of it");
	return ByteReader(data.subspan(position));
}

std::string read_name(std::span<const std::byte> image, std::size_t position)
{
	ByteReader reader = read_at(image, position);
	std::string name;
	while (const uint8_t character = reader.read_u8()) name.push_back(char(character));
	return name;
}

void read_exports(std::span<const std::byte> image, Directory directory, LibraryImage& library)
{
	if (directory.size == 0) return;
	ByteReader header = read_at(image, directory.address);
	header.read_bytes(20);
	const uint32_t function_count = header.read_u32();
	const uint32_t name_count = header.read_u32();
	if (function_count > max_entry_count || name_count > max_entry_count) throw FormatError("A library has too many functions");
	const uint32_t functions = header.read_u32();
	const uint32_t names = header.read_u32();
	const uint32_t numbers = header.read_u32();
	ByteReader name_reader = read_at(image, names);
	ByteReader number_reader = read_at(image, numbers);
	for (uint32_t i = 0; i < name_count; i++)
	{
		const std::string name = read_name(image, name_reader.read_u32());
		const uint16_t number = number_reader.read_u16();
		if (number >= function_count) throw FormatError("A library has a name for a function that it doesn't have");
		const uint32_t address = read_at(image, functions + std::size_t(number) * 4).read_u32();
		if (address >= image.size()) throw FormatError("A library has a function outside of it");
		library.exports[name] = library.base + address;
	}
}

void read_imports(std::span<const std::byte> image, Directory directory, LibraryImage& library)
{
	if (directory.size == 0) return;
	ByteReader reader = read_at(image, directory.address);
	while (true)
	{
		const uint32_t names = reader.read_u32();
		reader.read_bytes(8);
		const uint32_t library_name = reader.read_u32();
		const uint32_t pointers = reader.read_u32();
		if (library_name == 0 || pointers == 0) break;
		ByteReader name_reader = read_at(image, names != 0 ? names : pointers);
		for (uint32_t i = 0; const uint32_t name = name_reader.read_u32(); i++)
		{
			if (library.imports.size() >= max_entry_count) throw FormatError("A library needs too many functions");
			// the others only have a number
			constexpr uint32_t number_bit = 1u << 31u;
			// behind a hint of two bytes
			library.imports[library.base + pointers + i * 4] = (name & number_bit) != 0 ? std::string() : read_name(image, std::size_t(name) + 2);
		}
	}
}
} // namespace

LibraryImage read_library_image(std::span<const std::byte> data)
{
	ByteReader start(data);
	if (start.read_u16() != 0x5a4d) throw FormatError("This is not a library");
	start.read_bytes(58);
	const uint32_t header_position = start.read_u32();
	ByteReader reader = read_at(data, header_position);
	if (reader.read_u32() != 0x4550) throw FormatError("This is not a library for Windows");
	if (reader.read_u16() != x86_machine) throw FormatError("This library is not for 32-bit processors");
	const uint16_t section_count = reader.read_u16();
	reader.read_bytes(12);
	const uint16_t optional_header_size = reader.read_u16();
	reader.read_bytes(2);
	ByteReader optional(reader.read_bytes(optional_header_size));
	if (optional.read_u16() != optional_header_magic) throw FormatError("A library has an unknown header");
	optional.read_bytes(26);
	LibraryImage library;
	library.base = optional.read_u32();
	optional.read_bytes(24);
	const uint32_t image_size = optional.read_u32();
	if (image_size > max_image_size || library.base > UINT32_MAX - image_size) throw FormatError("A library is too large");
	optional.read_bytes(32);
	const uint32_t directory_count = optional.read_u32();
	const auto read_directory = [&]
	{
		Directory directory;
		directory.address = optional.read_u32();
		directory.size = optional.read_u32();
		return directory;
	};
	const Directory exports = directory_count > 0 ? read_directory() : Directory();
	const Directory imports = directory_count > 1 ? read_directory() : Directory();
	library.bytes.resize(image_size);
	for (uint16_t i = 0; i < section_count; i++)
	{
		reader.read_bytes(8);
		const uint32_t size_in_memory = reader.read_u32();
		const uint32_t address = reader.read_u32();
		const uint32_t size_in_file = reader.read_u32();
		const uint32_t position = reader.read_u32();
		reader.read_bytes(16);
		const uint32_t size = size_in_memory == 0 ? size_in_file : std::min(size_in_file, size_in_memory);
		if (size == 0) continue;
		if (address > image_size || size > image_size - address) throw FormatError("A library has a section outside of it");
		const std::span<const std::byte> section = read_at(data, position).read_bytes(size);
		std::ranges::copy(section, library.bytes.begin() + address);
	}
	read_exports(library.bytes, exports, library);
	read_imports(library.bytes, imports, library);
	return library;
}
} // namespace formats
