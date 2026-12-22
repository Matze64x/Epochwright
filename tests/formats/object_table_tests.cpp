#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/object_table.hpp"

namespace
{
void append_padding(std::vector<std::byte>& data, std::size_t end)
{
	while (data.size() < end) append_u8(data, 0xff);
}

void append_padded_text(std::vector<std::byte>& data, std::string_view text)
{
	const std::size_t end = data.size() + 100;
	append(data, std::as_bytes(std::span(text)));
	append_u8(data, 0);
	// the game's tables have leftovers after the terminator
	append_padding(data, end);
}

std::vector<std::byte> make_record(std::string_view name, uint32_t id)
{
	std::vector<std::byte> record;
	append_padded_text(record, name);
	append_padding(record, 116);
	append_u32(record, id);
	append_padding(record, 236);
	append_padded_text(record, "Land");
	append_padding(record, 404);
	append_u32(record, 3);
	append_padding(record, 516);
	append_f32(record, {0.75f});
	append_padding(record, 888);
	append_u32(record, id + 1000);
	append_padding(record, 1948);
	return record;
}
} // namespace

TEST_CASE("an object table has the confirmed columns")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append(data, make_record("", 0));
	append(data, make_record("Somebody", 7));
	const std::vector<formats::ObjectEntry> entries = formats::read_object_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name.empty());
	CHECK(entries[1].name == "Somebody");
	CHECK(entries[1].id == 7);
	CHECK(entries[1].ai_script_name == "Land");
	CHECK(entries[1].tile_count == 3);
	CHECK(entries[1].collision_radius == 0.75f);
	CHECK(entries[1].tech_id == 1007);
}

TEST_CASE("an object table of the wrong size is rejected")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	append(data, make_record("Somebody", 7));
	CHECK_THROWS_AS(formats::read_object_table(std::span(data).first(data.size() - 1)), formats::FormatError);
	CHECK_THROWS_AS(formats::read_object_table(std::span(data).first(3)), formats::FormatError);
	append_u8(data, 0);
	CHECK_THROWS_AS(formats::read_object_table(data), formats::FormatError);
}
