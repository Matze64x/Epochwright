#include <array>
#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/color_table.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"

TEST_CASE("a color table has names and colors")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	std::vector<std::byte> record;
	append_padded_text(record, "Player 5 (Burnt Orange)");
	append_u32(record, 5);
	append_u32(record, 4);
	append_f32(record, {1.0f, 0.5f, 0.25f});
	append_padding(record, 168);
	append(data, record);
	const std::vector<formats::ColorEntry> entries = formats::read_color_table(data);
	REQUIRE(entries.size() == 1);
	CHECK(entries[0].name == "Player 5 (Burnt Orange)");
	CHECK(entries[0].id == 5);
	CHECK(entries[0].color == std::array<float, 3>{1.0f, 0.5f, 0.25f});
	data.pop_back();
	CHECK_THROWS_AS(formats::read_color_table(data), formats::FormatError);
}
