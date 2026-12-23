#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/graphics_table.hpp"
#include "formats/texture_path.hpp"

namespace
{
void append_text(std::vector<std::byte>& data, std::string_view text)
{
	append_u32(data, text.size());
	append(data, std::as_bytes(std::span(text)));
}

// the 33 texts are the entry's name followed by their positions, except for those that are always empty
void append_entry(std::vector<std::byte>& data, const std::string& name, uint32_t id, std::string_view unknown_text = "")
{
	append_text(data, name);
	for (int i = 1; i < 31; i++) append_text(data, name + std::to_string(i));
	append_text(data, unknown_text);
	append_text(data, name + "32");
	for (int i = 0; i < 100; i++) append_u8(data, 0);
	append_u32(data, id);
	for (int i = 0; i < 16; i++) append_u8(data, 0xff);
	// an attack from frame 31 to 45 that hits at 42, 90 ms each, with a pause of a second
	for (const uint32_t value : {0u, 31u, 45u, 90u, 1u, 1000u, 42u, 0u}) append_u32(data, value);
	append_u32(data, id == 7 ? 70 : 0xffffffff);
	for (int i = 0; i < 560; i++) append_u8(data, 0xff);
}
} // namespace

TEST_CASE("a graphics table has the looks of every entry")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append_entry(data, "a", 5);
	append_entry(data, "b", 7);
	const std::vector<formats::GraphicsEntry> entries = formats::read_graphics_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name == "a");
	CHECK(entries[0].id == 5);
	CHECK(entries[1].id == 7);
	CHECK(entries[1].look.model_path == "b1");
	CHECK(entries[1].look.texture_path == "b2");
	CHECK(entries[1].alternative_looks.front().texture_path == "b3");
	CHECK(entries[1].alternative_looks.front().model_path == "b4");
	CHECK(entries[1].alternative_looks.back().model_path == "b30");
	CHECK(entries[1].shadow_texture_path == "b32");
	CHECK_FALSE(entries[0].attack_sound);
	CHECK(entries[1].attack_sound == 70);
	const formats::GraphicsEntry::Animation& attack = entries[1].animations[std::size_t(formats::GraphicsEntry::Action::Attack)];
	CHECK(attack.first_frame == 31);
	CHECK(attack.last_frame == 45);
	CHECK(attack.action_frame == 42);
	CHECK(attack.seconds_per_frame == 0.09f);
	CHECK(attack.pause_seconds == 1.0f);
	CHECK(entries[1].animations[std::size_t(formats::GraphicsEntry::Action::Walk)].seconds_per_frame == 0.0f);
}

TEST_CASE("textures of a graphics table lose their extension")
{
	CHECK(formats::remove_texture_extension("textures\\houseT.sst") == "textures\\houseT");
	CHECK(formats::remove_texture_extension("house.SST") == "house");
	CHECK(formats::remove_texture_extension("sst") == "sst");
	CHECK(formats::remove_texture_extension("").empty());
}

TEST_CASE("a damaged graphics table is rejected")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	SECTION("every truncation")
	{
		append_entry(data, "a", 5);
		for (std::size_t size = 0; size < data.size(); size++) CHECK_THROWS_AS(formats::read_graphics_table(std::span(data).first(size)), formats::FormatError);
	}
	SECTION("bytes at the end")
	{
		append_entry(data, "a", 5);
		append_u8(data, 0);
		CHECK_THROWS_AS(formats::read_graphics_table(data), formats::FormatError);
	}
	SECTION("a use of the unknown text")
	{
		append_entry(data, "a", 5, "x");
		CHECK_THROWS_AS(formats::read_graphics_table(data), formats::FormatError);
	}
}
