#include <cstddef>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/string_table.hpp"
#include "formats/table_helpers.hpp"

namespace
{
void append_u16(std::vector<std::byte>& data, uint32_t value)
{
	append_u8(data, value & 0xff);
	append_u8(data, value >> 8);
}

void append_directory(std::vector<std::byte>& data, uint32_t id, uint32_t target)
{
	append_padding(data, data.size() + 12);
	append_u16(data, 0);
	append_u16(data, 1);
	append_u32(data, id);
	append_u32(data, target);
}

// a library with one section, which starts at 256 and has the address 4096
std::vector<std::byte> make_library()
{
	std::vector<std::byte> data;
	append_padding(data, 0x3c);
	append_u32(data, 64);
	append_u32(data, 0x4550);
	append_u16(data, 0);
	append_u16(data, 1);
	append_padding(data, 64 + 20);
	append_u16(data, 128);
	append_padding(data, 64 + 24 + 112);
	append_u32(data, 4096);
	append_padding(data, 64 + 24 + 128);
	append_padding(data, data.size() + 8);
	for (const uint32_t value : {1024u, 4096u, 1024u, 256u}) append_u32(data, value);
	append_padding(data, 256);
	append_directory(data, 6, 0x80000000 | 24);
	append_directory(data, 3, 0x80000000 | 48);
	append_directory(data, 1033, 72);
	append_u32(data, 4096 + 80);
	append_u32(data, 100);
	for (const std::u16string_view text : {u"Food", u"", u"Caf\u00e9 \u2013"})
	{
		append_u16(data, uint32_t(text.size()));
		for (const char16_t c : text) append_u16(data, c);
	}
	for (int i = 0; i < 13; i++) append_u16(data, 0);
	return data;
}
} // namespace

TEST_CASE("a library has strings by number")
{
	const std::map<uint32_t, std::string> strings = formats::read_string_table(make_library());
	CHECK(strings == std::map<uint32_t, std::string>{{32, "Food"}, {34, "Caf\xc3\xa9 \xe2\x80\x93"}});
}

TEST_CASE("a damaged library is read or rejected, but nothing else happens")
{
	const std::vector<std::byte> valid = make_library();
	std::mt19937 random(1);
	const auto read_damaged = [&]
	{
		std::vector<std::byte> damaged = valid;
		damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		if (random() % 4 == 0) damaged.resize(random() % damaged.size());
		try
		{
			formats::read_string_table(damaged);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (int i = 0; i < 5000; i++) CHECK_NOTHROW(read_damaged());
}
