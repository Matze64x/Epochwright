#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"
#include "formats/scenario.hpp"

namespace
{
struct TestMap
{
	uint32_t width = 2;
	uint32_t height = 1;
	uint32_t repeated_width = 2;
	float corner_height_step = 1.0f;
	uint8_t first_terrain = 0;
};

// the terrain indices and the corner heights count up in the order in which they are stored
std::vector<std::byte> make_map(const TestMap& settings)
{
	const uint32_t cell_count = 2 * settings.width * settings.height + settings.width + settings.height;
	const uint32_t corner_count = cell_count + 2 * (settings.width + settings.height) + 1;
	std::vector<std::byte> data;
	append_u32(data, settings.width);
	append_u32(data, settings.height);
	append_u32(data, 17);
	for (uint32_t i = 0; i < cell_count * 44; i++) append_u8(data, 0);
	append_u32(data, settings.repeated_width);
	append_u32(data, settings.height);
	for (uint32_t i = 0; i < cell_count; i++)
	{
		append_u8(data, settings.first_terrain + i);
		append_u8(data, 0);
	}
	for (uint32_t i = 0; i < corner_count; i++)
	{
		append_f32(data, {settings.corner_height_step * float(i)});
		append_u8(data, 40);
	}
	for (uint32_t i = 0; i < 16; i++) append_u8(data, 0);
	return data;
}

void append_chunk(std::vector<std::byte>& data, uint32_t type, std::span<const std::byte> contents, uint32_t version = 231)
{
	for (const std::size_t value : {std::size_t(0), std::size_t(version), std::size_t(type), contents.size()}) append_u32(data, value);
	append(data, contents);
}

std::vector<std::byte> pack(std::span<const std::byte> contents)
{
	std::vector<std::byte> packed = to_bytes("PK01");
	append_u32(packed, contents.size());
	append_u32(packed, 0);
	append(packed, implode_literals(contents));
	return packed;
}

std::vector<std::byte> make_scenario(const TestMap& settings, uint32_t version = 231)
{
	std::vector<std::byte> data = to_bytes("a briefing");
	// looks like the start of the chunks, but isn't
	append_chunk(data, 1, to_bytes("fake"));
	append(data, to_bytes("more"));
	append_chunk(data, 1, to_bytes("first"), version);
	append_chunk(data, 4, pack(make_map(settings)), version);
	append_chunk(data, 3, {}, version);
	return data;
}
} // namespace

TEST_CASE("a scenario has a rotated map")
{
	const formats::TerrainMap map = formats::read_scenario(make_scenario({})).terrain;
	CHECK(map.width == 2);
	CHECK(map.height == 1);
	REQUIRE(map.size == 3);
	const uint8_t none = formats::TerrainMap::no_terrain;
	// the cells, one line per second coordinate
	CHECK(map.terrain_indices == std::vector<uint8_t>{
		0, 2, none,
		1, 3, 5,
		none, 4, 6
	});
	CHECK(map.corner_heights == std::vector<float>{
		0.0f, 3.0f, 7.0f, 0.0f,
		1.0f, 4.0f, 8.0f, 11.0f,
		2.0f, 5.0f, 9.0f, 12.0f,
		0.0f, 6.0f, 10.0f, 13.0f
	});
	CHECK(map.get_terrain_index(1, 0) == 2);
	CHECK(map.get_corner_height(3, 1) == 11.0f);
}

TEST_CASE("the sides of a map can have any ratio")
{
	for (const auto& [width, height] : {std::pair(1u, 1u), std::pair(1u, 4u), std::pair(5u, 2u), std::pair(3u, 3u)})
	{
		const formats::TerrainMap map = formats::read_scenario(make_scenario({.width = width, .height = height, .repeated_width = width})).terrain;
		CHECK(map.size == width + height);
		const auto cell_count = std::ranges::count_if(map.terrain_indices, [](uint8_t index) { return index != formats::TerrainMap::no_terrain; });
		CHECK(uint32_t(cell_count) == 2 * width * height + width + height);
	}
}

TEST_CASE("an invalid map is rejected")
{
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({.width = 0, .repeated_width = 0})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({.repeated_width = 3})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({.corner_height_step = std::numeric_limits<float>::infinity()})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({.first_terrain = 0xfa})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({}, 230)), formats::FormatError);
}

TEST_CASE("a map larger than its data is rejected")
{
	std::vector<std::byte> map;
	for (const uint32_t value : {1024u, 1024u, 17u}) append_u32(map, value);
	std::vector<std::byte> data;
	append_chunk(data, 1, {});
	append_chunk(data, 4, pack(map));
	CHECK_THROWS_AS(formats::read_scenario(data), formats::FormatError);
}

TEST_CASE("a scenario without terrain is rejected")
{
	std::vector<std::byte> data;
	CHECK_THROWS_AS(formats::read_scenario(data), formats::FormatError);
	append_chunk(data, 1, {});
	CHECK_THROWS_AS(formats::read_scenario(data), formats::FormatError);
}

TEST_CASE("a damaged scenario is read or rejected, but nothing else happens")
{
	const std::vector<std::byte> valid = make_scenario({});
	for (std::size_t size = 0; size < valid.size(); size++)
	{
		try
		{
			formats::read_scenario(std::span(valid).first(size));
		}
		catch (const formats::FormatError&)
		{
		}
	}
	std::mt19937 random(1);
	const auto read_damaged = [&]
	{
		std::vector<std::byte> damaged = valid;
		for (uint32_t i = 0; i <= random() % 3; i++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		try
		{
			formats::read_scenario(damaged);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (int i = 0; i < 5000; i++) CHECK_NOTHROW(read_damaged());
}
