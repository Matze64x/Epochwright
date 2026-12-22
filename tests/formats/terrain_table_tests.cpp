#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"
#include "formats/terrain_table.hpp"

namespace
{
void append_entry(std::vector<std::byte>& data, std::string_view name, uint32_t id, std::string_view texture_path)
{
	append_u32(data, texture_path.size());
	append(data, std::as_bytes(std::span(texture_path)));
	const std::size_t start = data.size();
	append_padded_text(data, name);
	append_u32(data, id);
	append_padding(data, start + 112);
	append_u32(data, id + 21000);
	append_padding(data, start + 124);
	append_u32(data, 4);
	append_u32(data, 2);
	append_padding(data, start + 204);
}
} // namespace

TEST_CASE("a terrain table has the textures of every entry")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append_entry(data, "", 0, "");
	append_entry(data, "Grass", 4, "textures\\grass");
	const std::vector<formats::TerrainEntry> entries = formats::read_terrain_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name.empty());
	CHECK(entries[0].texture_path.empty());
	CHECK(entries[1].name == "Grass");
	CHECK(entries[1].id == 4);
	CHECK(entries[1].texture_path == "textures\\grass");
	CHECK(entries[1].name_string_id == 21004);
	CHECK(entries[1].texture_column_count == 4);
	CHECK(entries[1].texture_row_count == 2);
}

TEST_CASE("a damaged terrain table is rejected")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	append_entry(data, "Grass", 4, "textures\\grass");
	for (std::size_t size = 0; size < data.size(); size++) CHECK_THROWS_AS(formats::read_terrain_table(std::span(data).first(size)), formats::FormatError);
	append_u8(data, 0);
	CHECK_THROWS_AS(formats::read_terrain_table(data), formats::FormatError);
}
