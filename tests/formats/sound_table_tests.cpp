#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/sound_table.hpp"
#include "formats/table_helpers.hpp"

namespace
{
std::vector<std::byte> make_table()
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append_u32(data, 0);
	append_padded_text(data, "");
	for (int i = 0; i < 8; i++) append_u32(data, 0);
	constexpr std::string_view path = "sounds\\chop.wav";
	append_u32(data, path.size());
	append(data, std::as_bytes(std::span(path)));
	append_padded_text(data, "Chopping wood");
	for (const uint32_t value : {40u, 34u, 3u, 2u, 40u, 1u, 35u, 0u}) append_u32(data, value);
	return data;
}
} // namespace

TEST_CASE("a sound table has files and volumes")
{
	const std::vector<formats::SoundEntry> entries = formats::read_sound_table(make_table());
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].path.empty());
	CHECK(entries[1].name == "Chopping wood");
	CHECK(entries[1].path == "sounds\\chop.wav");
	CHECK(entries[1].number == 34);
	CHECK(entries[1].is_repeated);
	CHECK(entries[1].volume == 35);
}

TEST_CASE("a damaged sound table is rejected")
{
	std::vector<std::byte> data = make_table();
	for (std::size_t size = 0; size < data.size(); size++) CHECK_THROWS_AS(formats::read_sound_table(std::span(data).first(size)), formats::FormatError);
	append_u8(data, 0);
	CHECK_THROWS_AS(formats::read_sound_table(data), formats::FormatError);
}
