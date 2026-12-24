#include <cstdint>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/implode.hpp"
#include "formats/second_map.hpp"

namespace
{
// one of player 3
constexpr uint32_t unit_id = (3u << 27) | 77;

struct TestChunk
{
	std::string_view name;
	std::vector<std::byte> data;
	std::vector<TestChunk> children;
	// between the children
	std::vector<std::vector<std::byte>> gaps{};
};

void append_text(std::vector<std::byte>& data, std::string_view text)
{
	append_u16(data, text.size());
	append(data, to_bytes(text));
}

void write_u32(std::vector<std::byte>& data, std::size_t offset, std::size_t value)
{
	for (std::size_t i = 0; i < 4; i++) data[offset + i] = std::byte((value >> (8 * i)) & 0xff);
}

void append_chunks(std::vector<std::byte>& file, const std::vector<TestChunk>& chunks, const std::vector<std::vector<std::byte>>& gaps = {})
{
	for (std::size_t i = 0; i < chunks.size(); i++)
	{
		const std::size_t start = file.size();
		append(file, to_bytes(chunks[i].name));
		append_u32(file, 0);
		append_u32(file, 1);
		append_u32(file, 0xffffffff);
		append_u32(file, 0xffffffff);
		append(file, chunks[i].data);
		if (!chunks[i].children.empty())
		{
			write_u32(file, start + 16, file.size());
			append_chunks(file, chunks[i].children, chunks[i].gaps);
		}
		write_u32(file, start + 4, file.size());
		if (i + 1 >= chunks.size()) continue;
		if (i < gaps.size()) append(file, gaps[i]);
		write_u32(file, start + 12, file.size());
	}
}

struct TestMap
{
	std::size_t terrain_index = 1;
	std::size_t territory = 1;
	std::size_t cliff_x = 1;
};

// two cells next to each other
std::vector<std::byte> make_map(const TestMap& settings = {}, std::vector<TestChunk> more_chunks = {}, std::vector<std::byte> player = {})
{
	std::vector<std::byte> ground;
	append_u32(ground, 3);
	append_u32(ground, 2);
	append_f32(ground, {0.0f, 1.0f, 2.0f, 3.0f, -4.0f, 5.0f});
	for (const std::size_t index : {std::size_t(0), std::size_t(0), std::size_t(0), std::size_t(0), std::size_t(0), settings.terrain_index}) append_u16(ground, index);
	for (int i = 0; i < 6; i++) append_u32(ground, 0xff808080);
	append_text(ground, "Arid");
	append_u32(ground, 1);
	append_u16(ground, settings.cliff_x);
	append_u16(ground, 0);
	append_u8(ground, 0xf1);
	append_u8(ground, 0x01);
	append_u16(ground, 0);
	append_u32(ground, 1);
	append_u32(ground, 0);
	append_u32(ground, 2);
	append_text(ground, "Grass");
	append_text(ground, "Sand");

	std::vector<std::byte> territories;
	append_u8(territories, 1);
	append_u32(territories, 1);
	append_u8(territories, 1);
	append_u32(territories, 0xffffffff);
	append_u32(territories, settings.territory);

	std::vector<std::byte> start_position;
	append_f32(start_position, {1.5f, 0.5f});
	append_u32(start_position, 2);

	std::vector<std::byte> nature = player;
	if (nature.empty()) append_u32(nature, 0);
	else write_u32(nature, 0, 0);
	if (player.empty()) append_u32(player, 3);
	std::vector<std::byte> unit;
	append_u32(unit, unit_id);
	// partly outside
	append_f32(unit, {0.25f, 7.0f, 1.0f, 0.5f, 1.0f});
	append_text(unit, "Stable");
	append_u32(unit, 8);

	std::vector<std::byte> trees;
	append_u32(trees, 2);
	append_u32(trees, 1);
	append_u32(trees, 3);
	for (const std::string_view name : {"TRE_OAK", "TRE_FIR", "TRE_OAK"})
	{
		append_u16(trees, 192);
		append_u16(trees, 64);
		append_text(trees, name);
		append_u16(trees, 416);
		append_u8(trees, 0);
	}

	std::vector<std::byte> file = to_bytes("LChunkFile");
	append_u32(file, 0);
	const std::vector<TestChunk> objects{{"Plyr", nature, {}}, {"UtFt", trees, {}}, {"Plyr", player, {}}, {"Unit", unit, {{"UAbD", {}, {}}}}};
	std::vector<TestChunk> chunks{{"SPSL", {}, {{"SPos", start_position, {}}}}, {"Terr", ground, {}}, {"Wrld", {}, objects}, {"Terr", territories, {}}};
	for (TestChunk& chunk : more_chunks) chunks.push_back(std::move(chunk));
	append_chunks(file, {{"Vers", to_bytes("1234"), {}}, {"Wrld", to_bytes("1234"), chunks}});
	return file;
}

std::vector<std::byte> make_text(std::string_view text)
{
	std::vector<std::byte> data;
	append_text(data, text);
	return data;
}

// a count, then the name of the first child
std::vector<std::byte> make_list(std::size_t count, std::string_view first)
{
	std::vector<std::byte> data;
	append_u32(data, count);
	append_text(data, first);
	return data;
}

std::vector<std::byte> make_scenario(std::size_t area_kind = 0)
{
	std::vector<std::byte> player;
	append_u32(player, 3);
	append_u32(player, 6);
	append_u8(player, 0);
	append_text(player, "");
	append_f32(player, {35.0f});
	append_u32(player, 5);
	append_text(player, "text_name");
	append_u16(player, 0xffff);
	append_u32(player, 1);
	append_u32(player, 0);

	std::vector<std::byte> circle;
	append_u32(circle, area_kind);
	append_f32(circle, {1.0f, 0.5f, 0.25f});
	std::vector<std::byte> rectangle;
	append_u32(rectangle, 1);
	append_f32(rectangle, {1.0f, 0.5f, 0.75f, 0.5f, 2.0f});

	std::vector<std::byte> group;
	append_u32(group, 1);
	append_u32(group, unit_id);
	append_u32(group, unit_id);

	std::vector<std::byte> diplomacy;
	for (std::size_t i = 0; i < 256; i++)
	{
		append_u32(diplomacy, i == 18 ? 2 : 0);
		append_f32(diplomacy, {-1.0f});
	}

	std::vector<std::byte> shot;
	append_f32(shot, {300.0f});
	append_u8(shot, 0);
	append_u32(shot, 1);
	append_f32(shot, {1.0f, 2.0f, 3.0f, 1.0f});
	append_u8(shot, 0);
	append_u8(shot, 0);
	append_u32(shot, 1);
	append_f32(shot, {0.0f});
	append_u32(shot, 4);
	append_f32(shot, {0.0f, 0.0f, 1.0f});
	append_text(shot, "north");
	append_u8(shot, 0);
	append_u32(shot, 2);
	append_f32(shot, {0.0f, 0.0f});
	append_u8(shot, 0);
	append_f32(shot, {1.0f, 12.0f});
	append_u8(shot, 0);

	std::vector<std::byte> cinematic;
	append_u32(cinematic, 1);
	append_text(cinematic, "arrival");

	std::vector<std::byte> names = make_list(1, "castle");
	append_u32(names, unit_id);

	return make_map({}, {
		{"ArLs", make_list(2, "north"), {{"Area", circle, {}}, {"Area", rectangle, {}}}, {make_text("south")}},
		{"ShtT", make_list(1, "arrival"), {{"Shot", shot, {}}}},
		{"CinT", make_list(1, "opening"), {{"Cine", cinematic, {}}}},
		{"UtNm", names, {}},
		{"GpNm", make_list(1, "guards"), {{"GpNm", group, {}}}},
		{"DipM", diplomacy, {}},
		{"EtyM", make_text("ScriptLibs/Test.dll"), {}}
	}, player);
}
// two cells next to each other with four small ones in each
std::vector<std::byte> make_third_ground(std::size_t layer = 1)
{
	std::vector<std::byte> ground;
	for (const std::size_t value : {0, 5, 3, 2, 4, 12, 4, 4, 12345}) append_u32(ground, value);
	for (int i = 0; i < 15; i++) append_f32(ground, {float(i)});
	for (std::size_t i = 0; i < 8; i++)
	{
		// the last two of a row have something on top that covers three corners, the first ones only one corner
		for (const std::size_t value : {std::size_t(63), std::size_t(63), layer, std::size_t(0)}) append_u8(ground, value);
		append_u8(ground, 0);
		append_u8(ground, 0);
		append_u8(ground, i % 4 >= 2 ? 0xe7 : 0xe1);
		append_u8(ground, 0);
		append_u32(ground, 0x00ffffff);
	}
	append_u32(ground, 0xffffffff);
	append_u32(ground, 8675309);
	append_text(ground, "Arctic");
	append_u32(ground, 2);
	append_text(ground, "Snow");
	append_text(ground, "Rock");
	append_u32(ground, 7);
	std::vector<std::byte> file = to_bytes("LChunkFile");
	append_u32(file, 0);
	append_chunks(file, {{"SMap", {}, {{"Terr", ground, {}}}}});
	return file;
}

std::vector<std::byte> make_third_map()
{
	const auto make_site = [](float x, float y, std::size_t kind)
	{
		std::vector<std::byte> site;
		append_f32(site, {x, y});
		append_u32(site, 1);
		append_u32(site, 0);
		append_u32(site, kind);
		return site;
	};
	std::vector<std::byte> trees;
	append_u32(trees, 2);
	append_u32(trees, 1);
	append_u32(trees, 1);
	append_u16(trees, 192);
	append_u16(trees, 64);
	append_u32(trees, 5);
	append_text(trees, "TREE_oak");
	for (int i = 0; i < 3; i++) append_u8(trees, 0);
	std::vector<std::byte> file = to_bytes("LChunkFile");
	append_u32(file, 0);
	append_chunks(file, {{"Wrld", {}, {
		{"SPMg", {}, {{"PsPl", {}, {{"SOUt", make_site(0.5f, 0.5f, 3), {}}, {"SOUt", make_site(1.0f, 0.5f, 2), {}}, {"SOUt", make_site(1.5f, 0.5f, 5), {}}}}, {"PsMn", {}, {{"SORs", make_site(1.0f, 1.0f, 0), {}}}}}},
		{"Wrld", {}, {{"UtFt", trees, {}}}}}}});
	return file;
}
} // namespace

TEST_CASE("a map of the third game has a finer ground and sites")
{
	const formats::SecondMap map = formats::read_third_map(make_third_map(), make_third_ground());
	CHECK(map.width == 2);
	CHECK(map.height == 1);
	CHECK(map.climate == "Arctic");
	CHECK(map.heights == std::vector<float>{0.0f, 2.0f, 4.0f, 10.0f, 12.0f, 14.0f});
	CHECK(map.terrain_indices == std::vector<uint16_t>{0, 1, 1, 0, 1, 1});
	REQUIRE(map.start_positions.size() == 2);
	CHECK(map.start_positions[1].player == 2);
	CHECK(map.start_positions[1].position == std::array{1.5f, 0.5f});
	REQUIRE(map.sites.size() == 2);
	CHECK(map.sites[0].kind == formats::SecondMap::Site::Kind::Village);
	CHECK(map.sites[1].kind == formats::SecondMap::Site::Kind::Mine);
	REQUIRE(map.trees.size() == 1);
	CHECK(map.trees[0].position == std::array{1.5f, 0.5f});
	CHECK_THROWS_AS(formats::read_third_map(make_third_map(), make_third_ground(2)), formats::FormatError);

	const std::vector<std::byte> map_file = make_third_map();
	const std::vector<std::byte> ground_file = make_third_ground();
	std::mt19937 random(1);
	for (int i = 0; i < 10000; i++)
	{
		std::vector<std::byte> damaged_map = map_file;
		std::vector<std::byte> damaged_ground = ground_file;
		damaged_map[random() % damaged_map.size()] = std::byte(random() & 0xff);
		damaged_ground[random() % damaged_ground.size()] = std::byte(random() & 0xff);
		try
		{
			formats::read_third_map(damaged_map, damaged_ground);
		}
		catch (const formats::FormatError&)
		{
		}
	}
}

TEST_CASE("a map of the second game has a ground, territories and what is on it")
{
	const formats::SecondMap map = formats::read_second_map(make_map());
	CHECK(map.width == 2);
	CHECK(map.height == 1);
	CHECK(map.heights[map.get_corner(1, 1)] == -4.0f);
	CHECK(map.climate == "Arid");
	CHECK(map.terrain_names == std::vector<std::string>{"Grass", "Sand"});
	CHECK(map.terrain_indices == std::vector<uint16_t>{0, 0, 0, 0, 0, 1});
	REQUIRE(map.cliffs.size() == 1);
	CHECK(map.cliffs[0].x == 1);
	CHECK(map.cliffs[0].sides == std::array<int8_t, 4>{1, -1, 1, 0});
	CHECK(map.territory_count == 1);
	CHECK(map.territories == std::vector<int32_t>{-1, 1});
	REQUIRE(map.start_positions.size() == 1);
	CHECK(map.start_positions[0].player == 2);
	CHECK(map.start_positions[0].position == std::array{1.5f, 0.5f});
	REQUIRE(map.units.size() == 1);
	CHECK(map.units[0].id == unit_id);
	CHECK(map.units[0].type == "Stable");
	CHECK(map.units[0].player == 3);
	CHECK(map.units[0].angle == 0.5f);
	CHECK(map.units[0].position == std::array{0.25f, 1.0f});
	CHECK(map.tree_names == std::vector<std::string>{"TRE_OAK", "TRE_FIR"});
	REQUIRE(map.trees.size() == 3);
	CHECK(map.trees[1].type == 1);
	CHECK(map.trees[2].type == 0);
	CHECK(map.trees[0].position == std::array{1.5f, 0.5f});
}

TEST_CASE("a scenario of the second game has what its mission needs")
{
	const formats::SecondMap map = formats::read_second_scenario(make_scenario());
	CHECK(map.script == "ScriptLibs/Test.dll");
	REQUIRE(map.players.size() == 2);
	CHECK(map.players[1].id == 3);
	CHECK(map.players[1].civilization == 6);
	CHECK(map.players[1].name == "text_name");
	CHECK(map.players[1].color == 5);
	CHECK(map.players[1].is_computer);
	REQUIRE(map.areas.size() == 2);
	CHECK(map.areas[0].name == "north");
	CHECK(map.areas[0].is_circle);
	CHECK(map.areas[0].size == std::array{0.25f, 0.25f});
	CHECK(map.areas[1].name == "south");
	CHECK(!map.areas[1].is_circle);
	CHECK(map.areas[1].angle == 2.0f);
	REQUIRE(map.groups.size() == 1);
	CHECK(map.groups[0].name == "guards");
	CHECK(map.groups[0].units == std::vector<uint32_t>{unit_id});
	REQUIRE(map.unit_names.size() == 1);
	CHECK(map.unit_names[0].name == "castle");
	CHECK(map.unit_names[0].id == unit_id);
	CHECK(map.diplomacy[1][2] == formats::SecondMap::Diplomacy::Allied);
	CHECK(map.diplomacy[2][1] == formats::SecondMap::Diplomacy::Hostile);
	REQUIRE(map.shots.size() == 1);
	CHECK(map.shots[0].points[0].position == std::array{1.0f, 2.0f, 3.0f});
	CHECK(map.shots[0].targets[0].name == "north");
	CHECK(map.shots[0].times[1].seconds == 12.0f);
	REQUIRE(map.cinematics.size() == 1);
	CHECK(map.cinematics[0].name == "opening");
	CHECK(map.cinematics[0].shots == std::vector<std::string>{"arrival"});
}

TEST_CASE("a map of the second game rejects what refers to nothing")
{
	CHECK_THROWS_AS(formats::read_second_map(make_map({.terrain_index = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_map(make_map({.territory = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_map(make_map({.cliff_x = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_map(to_bytes("something else")), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_scenario(make_map()), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_scenario(make_scenario(2)), formats::FormatError);
}

// mostly for the sanitizers: whatever the damage, only a FormatError may come out
TEST_CASE("a damaged map of the second game is read or rejected, but nothing else happens")
{
	const std::vector<std::byte> valid = make_scenario();
	const auto check = [](std::span<const std::byte> data)
	{
		try
		{
			formats::read_second_scenario(data);
		}
		catch (const formats::FormatError&)
		{
		}
	};
	for (std::size_t size = 0; size < valid.size(); size++) CHECK_NOTHROW(check(std::span(valid).first(size)));
	std::mt19937 random(1);
	for (int i = 0; i < 30000; i++)
	{
		std::vector<std::byte> damaged = valid;
		for (uint32_t j = 0; j <= random() % 3; j++) damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		REQUIRE_NOTHROW(check(damaged));
	}
}
