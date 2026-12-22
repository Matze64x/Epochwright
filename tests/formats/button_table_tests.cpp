#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/button_table.hpp"
#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"

TEST_CASE("a button table has icons and positions")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	for (const uint32_t position : {9u, 0xffffffffu})
	{
		std::vector<std::byte> record;
		append_padded_text(record, "Stable");
		append_padded_text(record, "textures\\but_stable");
		append_u32(record, 1);
		append_u32(record, 387);
		append_padding(record, 216);
		append_u32(record, position);
		append_padding(record, 224);
		append(data, record);
	}
	const std::vector<formats::ButtonEntry> entries = formats::read_button_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name == "Stable");
	CHECK(entries[0].texture_path == "textures\\but_stable");
	CHECK(entries[0].id == 387);
	CHECK(entries[0].position == 9);
	CHECK(!entries[1].position);
	data.pop_back();
	CHECK_THROWS_AS(formats::read_button_table(data), formats::FormatError);
}
