#include "formats/string_table.hpp"

#include <functional>
#include <vector>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t header_offset_offset = 0x3c;
constexpr uint32_t signature = 0x00004550; // "PE"
constexpr std::size_t file_header_byte_size = 24;
constexpr std::size_t section_byte_size = 40;
// in the optional header of a 32 bit library
constexpr std::size_t resource_directory_offset = 112;
constexpr uint32_t string_resource_type = 6;
constexpr uint32_t strings_per_block = 16;
constexpr uint32_t is_directory = 0x80000000;

ByteReader read_at(std::span<const std::byte> data, std::size_t offset)
{
	if (offset > data.size()) throw FormatError("The library refers to something behind its end");
	return ByteReader(data.subspan(offset));
}

void append_utf8(std::string& text, uint32_t code_point)
{
	if (code_point < 0x80) text.push_back(char(code_point));
	else if (code_point < 0x800)
	{
		text.push_back(char(0xc0 | code_point >> 6));
		text.push_back(char(0x80 | (code_point & 0x3f)));
	}
	else
	{
		text.push_back(char(0xe0 | code_point >> 12));
		text.push_back(char(0x80 | (code_point >> 6 & 0x3f)));
		text.push_back(char(0x80 | (code_point & 0x3f)));
	}
}

class Library
{
public:
	explicit Library(std::span<const std::byte> data) : data(data)
	{
		const std::size_t header = read_at(data, header_offset_offset).read_u32();
		if (read_at(data, header).read_u32() != signature) throw FormatError("The data is not a library");
		const uint16_t section_count = read_at(data, header + 6).read_u16();
		const std::size_t section_table = header + file_header_byte_size + read_at(data, header + 20).read_u16();
		for (std::size_t i = 0; i < section_count; i++)
		{
			ByteReader reader = read_at(data, section_table + i * section_byte_size + 8);
			Section section;
			section.size = reader.read_u32();
			section.address = reader.read_u32();
			reader.read_u32(); // how much of it is in the file
			section.offset = reader.read_u32();
			sections.push_back(section);
		}
		resources = to_offset(read_at(data, header + file_header_byte_size + resource_directory_offset).read_u32());
	}

	// calls the function with the id of each block of strings and where it is
	void visit_string_blocks(const std::function<void(uint32_t, std::size_t)>& visit) const
	{
		std::size_t count = 0;
		visit_entries(0, count, [&](uint32_t type, uint32_t blocks)
		{
			if (type != string_resource_type) return;
			visit_entries(blocks, count, [&](uint32_t block, uint32_t languages)
			{
				// there is only one
				visit_entries(languages, count, [&](uint32_t, uint32_t entry) { visit(block, to_offset(read_at(data, resources + entry).read_u32())); });
			});
		});
	}

private:
	struct Section
	{
		uint32_t address;
		uint32_t size;
		uint32_t offset;
	};

	std::span<const std::byte> data;
	std::vector<Section> sections;
	std::size_t resources = 0;
	// so that directories that refer to each other come to an end
	static constexpr std::size_t max_entry_count = 100000;

	std::size_t to_offset(uint32_t address) const
	{
		for (const Section& section : sections)
		{
			if (address >= section.address && address - section.address < section.size) return std::size_t(address - section.address) + section.offset;
		}
		throw FormatError("The library has an invalid address");
	}

	void visit_entries(uint32_t directory, std::size_t& count, const std::function<void(uint32_t, uint32_t)>& visit) const
	{
		ByteReader reader = read_at(data, resources + (directory & ~is_directory) + 12);
		const uint32_t entry_count = uint32_t(reader.read_u16()) + reader.read_u16();
		for (uint32_t i = 0; i < entry_count; i++)
		{
			if (++count > max_entry_count) throw FormatError("The library has too many entries");
			const uint32_t id = reader.read_u32();
			const uint32_t target = reader.read_u32();
			visit(id, target);
		}
	}
};
} // namespace

std::map<uint32_t, std::string> read_string_table(std::span<const std::byte> data)
{
	std::map<uint32_t, std::string> strings;
	const Library library(data);
	library.visit_string_blocks([&](uint32_t block, std::size_t offset)
	{
		ByteReader reader = read_at(data, offset);
		if (block == 0) throw FormatError("The library has an invalid block of strings");
		for (uint32_t i = 0; i < strings_per_block; i++)
		{
			std::string text;
			const uint16_t length = reader.read_u16();
			// characters beyond the basic ones, which take up two of them, don't occur
			for (uint16_t j = 0; j < length; j++) append_utf8(text, reader.read_u16());
			if (!text.empty()) strings.emplace((block - 1) * strings_per_block + i, std::move(text));
		}
	});
	return strings;
}
} // namespace formats
