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
struct TestChunk
{
	std::string_view name;
	std::vector<std::byte> data;
	std::vector<TestChunk> children;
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

void append_chunks(std::vector<std::byte>& file, const std::vector<TestChunk>& chunks)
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
			append_chunks(file, chunks[i].children);
		}
		write_u32(file, start + 4, file.size());
		if (i + 1 < chunks.size()) write_u32(file, start + 12, file.size());
	}
}

struct TestMap
{
	std::size_t terrain_index = 1;
	std::size_t territory = 1;
	std::size_t cliff_x = 1;
};

// two cells next to each other
std::vector<std::byte> make_map(const TestMap& settings = {})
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

	std::vector<std::byte> nature;
	append_u32(nature, 0);
	std::vector<std::byte> player;
	append_u32(player, 3);
	std::vector<std::byte> unit;
	append_u32(unit, 77);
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
	append_chunks(file, {{"Vers", to_bytes("1234"), {}}, {"Wrld", to_bytes("1234"), {{"SPSL", {}, {{"SPos", start_position, {}}}}, {"Terr", ground, {}}, {"Wrld", {}, objects}, {"Terr", territories, {}}}}});
	return file;
}
} // namespace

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
	CHECK(map.units[0].id == 77);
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

TEST_CASE("a map of the second game rejects what refers to nothing")
{
	CHECK_THROWS_AS(formats::read_second_map(make_map({.terrain_index = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_map(make_map({.territory = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_map(make_map({.cliff_x = 2})), formats::FormatError);
	CHECK_THROWS_AS(formats::read_second_map(to_bytes("something else")), formats::FormatError);
}

// mostly for the sanitizers: whatever the damage, only a FormatError may come out
TEST_CASE("a damaged map of the second game is read or rejected, but nothing else happens")
{
	const std::vector<std::byte> valid = make_map();
	const auto check = [](std::span<const std::byte> data)
	{
		try
		{
			formats::read_second_map(data);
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
