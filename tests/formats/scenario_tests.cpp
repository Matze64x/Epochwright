#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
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

struct TestObject
{
	uint32_t object_id = 340;
	uint32_t x = 1;
	uint32_t y = 1;
	uint32_t owner = 0;
	std::optional<std::array<float, 12>> transform;
	uint32_t waypoint_count = 0;
	uint32_t look_index = 0;
	uint32_t number = 0x1234;
	std::vector<uint32_t> passengers{};
};

constexpr std::array<float, 12> test_transform{0.0f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 0.0f, 1.25f, 0.0f, 0.0f, 1.0f, 3.0f};

void append_object(std::vector<std::byte>& data, const TestObject& object)
{
	append_u32(data, object.object_id);
	append_u8(data, 1);
	append_u8(data, 0);
	append_u32(data, object.x);
	append_u32(data, object.y);
	append_u32(data, object.owner << 24 | object.number);
	for (const uint32_t value : {0, 0, 1}) append_u8(data, value);
	append_u32(data, 3);
	append_f32(data, {1.0f});
	append_u32(data, 400);
	append_u32(data, 0);
	if (!object.transform) return;
	append_u32(data, 0);
	append_u32(data, 0);
	append_u32(data, uint32_t(object.passengers.size()));
	for (const uint32_t passenger : object.passengers) append_u32(data, passenger);
	append_u32(data, object.waypoint_count);
	for (uint32_t i = 0; i < object.waypoint_count * 20 + 12; i++) append_u8(data, 0);
	for (const float value : *object.transform) append_f32(data, {value});
	append_f32(data, {0.0f, 0.0f, 0.0f, 1.0f});
	for (uint32_t i = 0; i < 93; i++) append_u8(data, 0xff);
	append_u32(data, object.look_index);
	for (uint32_t i = 0; i < 100; i++) append_u8(data, 0xff);
}

std::vector<std::byte> make_objects(uint32_t nature_count, const std::vector<TestObject>& objects)
{
	std::vector<std::byte> data = to_bytes("something before it");
	append_u32(data, 6);
	append(data, to_bytes("World"));
	append_u8(data, 0);
	append_u32(data, nature_count);
	append_u32(data, 40);
	for (const TestObject& object : objects) append_object(data, object);
	return data;
}

std::vector<std::byte> make_scenario(const TestMap& settings, uint32_t version = 231, std::span<const std::byte> objects = make_objects(0, {}))
{
	std::vector<std::byte> data = to_bytes("a briefing");
	// looks like the start of the chunks, but isn't
	append_chunk(data, 1, to_bytes("fake"));
	append(data, to_bytes("more"));
	append_chunk(data, 1, to_bytes("first"), version);
	append_chunk(data, 4, pack(make_map(settings)), version);
	append_chunk(data, 3, {}, version);
	append_chunk(data, 5, pack(objects), version);
	return data;
}

// the part of a player who is an enemy of the one after it; the technologies are its epoch and one that it can't have
std::vector<std::byte> make_player(uint32_t number, std::string_view name)
{
	std::vector<std::byte> data;
	append_u32(data, number);
	append_f32(data, {1.0f, 0.5f, 0.0f});
	append_string(data, name);
	append_u32(data, 0);
	append_u32(data, 0);
	for (int i = 0; i < 40; i++) append_u8(data, 0);
	append_u8(data, 1);
	for (const uint32_t value : {14, 2, 2}) append_u32(data, value);
	append_u32(data, 6008);
	for (const uint32_t flag : {1, 0, 0}) append_u8(data, flag);
	append_u32(data, 1036);
	for (const uint32_t flag : {0, 0, 1}) append_u8(data, flag);
	for (int i = 0; i < 72; i++) append_u8(data, 0);
	for (const uint32_t value : {7, 0, 0, 400, 300, 200, 100, 50}) append_u32(data, value);
	for (int i = 0; i < 100; i++) append_u8(data, 0xff);
	for (uint32_t i = 0; i < 17; i++)
	{
		append_u32(data, i == number + 1 ? 1 : 0);
		append_u8(data, 1);
	}
	for (int i = 0; i < 100; i++) append_u8(data, 0xff);
	return data;
}

std::vector<formats::MapObject> read_objects(uint32_t nature_count, const std::vector<TestObject>& objects)
{
	return formats::read_scenario(make_scenario({}, 231, make_objects(nature_count, objects))).objects;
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
		0, 1, none,
		2, 3, 4,
		none, 5, 6
	});
	CHECK(map.corner_heights == std::vector<float>{
		0.0f, 1.0f, 2.0f, 0.0f,
		3.0f, 4.0f, 5.0f, 6.0f,
		7.0f, 8.0f, 9.0f, 10.0f,
		0.0f, 11.0f, 12.0f, 13.0f
	});
	CHECK(map.get_terrain_index(1, 0) == 1);
	CHECK(map.get_corner_height(3, 1) == 6.0f);
}

TEST_CASE("scenarios of the expansion are the same but for their version")
{
	for (const uint32_t version : {248u, 249u, 250u})
	{
		const formats::Scenario scenario = formats::read_scenario(make_scenario({}, version, make_objects(1, {{}})));
		CHECK(scenario.objects.size() == 1);
		CHECK(scenario.terrain.size == formats::read_scenario(make_scenario({})).terrain.size);
	}
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({}, 240)), formats::FormatError);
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

TEST_CASE("a flat map has the same cells as one that is read")
{
	const formats::TerrainMap flat = formats::make_flat_terrain(5, 2, 7);
	const formats::TerrainMap map = formats::read_scenario(make_scenario({.width = 5, .height = 2, .repeated_width = 5})).terrain;
	REQUIRE(flat.size == map.size);
	for (std::size_t i = 0; i < map.terrain_indices.size(); i++) CHECK((flat.terrain_indices[i] == 7) == (map.terrain_indices[i] != formats::TerrainMap::no_terrain));
	CHECK(flat.corner_heights.size() == map.corner_heights.size());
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

TEST_CASE("a scenario has the objects of nature and of the players")
{
	const std::vector<formats::MapObject> objects = read_objects(2, {
		{.object_id = 340, .x = 1, .y = 1},
		{.object_id = 326, .x = 0, .y = 1, .transform = test_transform},
		{.object_id = 467, .x = 2, .y = 1, .owner = 3, .transform = test_transform, .look_index = 9},
		{.object_id = 136, .x = 1, .y = 2, .owner = 5, .transform = test_transform, .waypoint_count = 2, .look_index = 7}
	});
	REQUIRE(objects.size() == 4);
	CHECK(objects[0].object_id == 340);
	CHECK(objects[0].owner == 0);
	CHECK(objects[0].cell_x == 1);
	CHECK(objects[0].cell_y == 1);
	CHECK(!objects[0].transform);
	CHECK(objects[0].look_index == 0);
	CHECK(objects[1].cell_x == 0);
	CHECK(objects[1].transform == test_transform);
	CHECK(objects[2].object_id == 467);
	CHECK(objects[2].owner == 3);
	CHECK(objects[2].look_index == 9);
	CHECK(objects[3].owner == 5);
	CHECK(objects[3].cell_y == 2);
	CHECK(objects[3].transform == test_transform);
	CHECK(objects[3].look_index == 7);
}

TEST_CASE("what only looks like an object is ignored")
{
	std::array<float, 12> scaled = test_transform;
	scaled[1] = 2.0f;
	// the corners of the square that the map is stored in are empty
	const TestObject outside{.x = 2, .y = 0, .owner = 1, .transform = test_transform};
	const TestObject far_outside{.x = 3, .y = 1, .owner = 1, .transform = test_transform};
	const TestObject no_object{.object_id = 0, .owner = 1, .transform = test_transform};
	const TestObject without_transform{.owner = 1};
	const TestObject wrong_transform{.owner = 1, .transform = scaled};
	CHECK(read_objects(0, {outside, far_outside, no_object, without_transform, wrong_transform}).empty());
}

TEST_CASE("an object that isn't on the map is left out, but counts")
{
	constexpr uint32_t nowhere = uint32_t(-10000);
	const std::vector<formats::MapObject> objects = read_objects(2, {{.x = nowhere, .y = nowhere}, {}, {.object_id = 467, .owner = 3, .transform = test_transform}});
	REQUIRE(objects.size() == 2);
	CHECK(objects[0].owner == 0);
	CHECK(objects[1].object_id == 467);
}

TEST_CASE("those inside a transport are where it is")
{
	constexpr uint32_t nowhere = uint32_t(-10000);
	const std::vector<formats::MapObject> objects = read_objects(0, {
		{.object_id = 31, .x = nowhere, .y = nowhere, .owner = 3, .transform = test_transform, .number = 5},
		{.object_id = 31, .x = nowhere, .y = nowhere, .owner = 3, .transform = test_transform, .number = 6},
		{.object_id = 739, .x = 2, .y = 1, .owner = 3, .transform = test_transform, .waypoint_count = 1, .number = 7, .passengers = {3 << 24 | 5, 3 << 24 | 9}}
	});
	REQUIRE(objects.size() == 2);
	CHECK(objects[0].instance_id == (3 << 24 | 5));
	CHECK(objects[0].carrier_id == (3 << 24 | 7));
	CHECK(objects[0].cell_x == 2);
	CHECK(objects[0].cell_y == 1);
	CHECK(!objects[1].carrier_id);
}

TEST_CASE("a scenario with too few natural objects is rejected")
{
	CHECK_THROWS_AS(read_objects(2, {{}}), formats::FormatError);
	CHECK_THROWS_AS(read_objects(1, {{.owner = 1}}), formats::FormatError);
	CHECK_THROWS_AS(formats::read_scenario(make_scenario({}, 231, to_bytes("nothing"))), formats::FormatError);
	std::vector<std::byte> data;
	append_chunk(data, 1, {});
	append_chunk(data, 4, pack(make_map({})));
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
	const std::vector<std::byte> valid = make_scenario({}, 231, make_objects(1, {{}, {.owner = 1, .transform = test_transform, .waypoint_count = 1}}));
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

TEST_CASE("a scenario tells what its players start with")
{
	std::vector<std::byte> data;
	append_u32(data, 0);
	append_f32(data, {1.0f, 1.0f, 1.0f});
	append(data, make_objects(0, {}));
	// the helper has something before the name of nature
	data.erase(data.begin() + 16, data.begin() + 16 + 19);
	append(data, make_player(1, "Anatolians"));
	append(data, make_player(2, "Troas"));
	const std::vector<formats::ScenarioPlayer> players = formats::read_scenario(make_scenario({}, 231, data)).players;
	REQUIRE(players.size() == 3);
	CHECK(players[0].name == "World");
	CHECK(players[1].name == "Anatolians");
	CHECK(players[2].name == "Troas");
	CHECK(players[1].color == std::array<float, 3>{1.0f, 0.5f, 0.0f});
	CHECK(players[1].food == 400);
	CHECK(players[1].wood == 300);
	CHECK(players[1].stone == 200);
	CHECK(players[1].gold == 100);
	CHECK(players[1].iron == 50);
	REQUIRE(players[1].techs.size() == 2);
	CHECK(players[1].techs[0].number == 6008);
	CHECK(players[1].techs[0].is_done);
	CHECK(!players[1].techs[0].is_forbidden);
	CHECK(!players[1].techs[1].is_done);
	CHECK(players[1].techs[1].is_forbidden);
	REQUIRE(players[2].enemies.size() == 17);
	CHECK(players[2].enemies[3]);
	CHECK(!players[2].enemies[1]);
}
