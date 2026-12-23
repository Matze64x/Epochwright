#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/civilization_tables.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"

namespace
{
void append_name(std::vector<std::byte>& data)
{
	constexpr std::string_view name = "Atlantis";
	append_u32(data, name.size());
	append(data, std::as_bytes(std::span(name)));
}
} // namespace

TEST_CASE("unit sets have families, objects and a continuation")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append_padded_text(data, "Archers");
	for (const uint32_t value : {31u, 17u, 3u, 0u, 44u, 0u, 0u, 0u, 0u, 0u, 207u, 0xffffffffu, 10u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 21u, 13u, 1u}) append_u32(data, value);
	append_padded_text(data, "Nobody");
	for (const uint32_t value : {32u, 21u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}) append_u32(data, value);
	for (int i = 0; i < 11; i++) append_u32(data, 0xffffffff);
	const std::vector<formats::UnitSetEntry> sets = formats::read_unit_set_table(data);
	REQUIRE(sets.size() == 2);
	CHECK(sets[0].number == 17);
	CHECK(sets[0].families == std::vector<uint32_t>{3, 44});
	CHECK(sets[0].object_ids == std::vector<uint32_t>{207, 10});
	CHECK(sets[0].next == 21);
	CHECK(sets[1].families.empty());
	CHECK(sets[1].object_ids.empty());
	CHECK(sets[1].next == 0);
}

TEST_CASE("bonus groups have an amount and a price for each bonus")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	for (const uint32_t name : {0u, 31501u})
	{
		const std::size_t start = data.size();
		append_padding(data, start + 108);
		append_u32(data, name);
		append_u32(data, 4);
		append_u32(data, 17);
		for (int i = 0; i < 37; i++) append_f32(data, {float(i), float(i) * 0.5f});
	}
	const std::vector<formats::BonusGroupEntry> groups = formats::read_bonus_table(data);
	REQUIRE(groups.size() == 1);
	CHECK(groups[0].name_string_id == 31501);
	CHECK(groups[0].unit_set == 17);
	CHECK(groups[0].bonuses[0].amount == 0.0f);
	CHECK(groups[0].bonuses[36].amount == 36.0f);
	CHECK(groups[0].bonuses[36].price == 18.0f);
}

TEST_CASE("bonus groups of the expansion also have powers")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	append_padding(data, 4 + 108);
	for (const uint32_t value : {5850u, 4u, 171u}) append_u32(data, value);
	for (int i = 0; i < 60; i++) append_f32(data, {float(i), 0.5f});
	const std::vector<formats::BonusGroupEntry> groups = formats::read_bonus_table(data, formats::GameVersion::Expansion);
	REQUIRE(groups.size() == 1);
	CHECK(groups[0].bonuses[59].amount == 59.0f);
	CHECK_THROWS_AS(formats::read_bonus_table(data), formats::FormatError);
}

TEST_CASE("powers are a bonus and can have a tech")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	for (const uint32_t bonus : {38u, 60u})
	{
		const std::size_t start = data.size();
		append_padding(data, start + 104);
		append_u32(data, bonus);
		append_padding(data, start + 116);
		append_u32(data, bonus == 38 ? 1044 : 0xffffffff);
		append_padding(data, start + 152);
	}
	const std::vector<formats::PowerEntry> powers = formats::read_power_table(data);
	REQUIRE(powers.size() == 2);
	CHECK(powers[0].bonus == 37);
	CHECK(powers[0].tech_id == 1044);
	CHECK(powers[1].bonus == 59);
	CHECK_FALSE(powers[1].tech_id);
	data[4 + 104] = std::byte(37);
	CHECK_THROWS_AS(formats::read_power_table(data), formats::FormatError);
}

TEST_CASE("premade civilizations have names and a period")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	append_u32(data, 5);
	append_padding(data, 4 + 112);
	append_u32(data, 31826);
	append_u32(data, 31816);
	const std::vector<formats::PremadeCivilizationEntry> civilizations = formats::read_premade_civilization_table(data);
	REQUIRE(civilizations.size() == 1);
	CHECK(civilizations[0].number == 5);
	CHECK(civilizations[0].name_string_id == 31826);
	CHECK(civilizations[0].period_string_id == 31816);
}

TEST_CASE("civilizations have a name and their bonuses")
{
	std::vector<std::byte> data;
	append_name(data);
	append_u32(data, 2);
	append_u32(data, 0 * 64 + 21);
	append_u32(data, 24 * 64 + 1);
	const formats::CivilizationFile civilization = formats::read_civilization(data);
	CHECK(civilization.name == "Atlantis");
	REQUIRE(civilization.bonuses.size() == 2);
	CHECK(civilization.bonuses[0].group == 0);
	CHECK(civilization.bonuses[0].bonus == 20);
	CHECK(civilization.bonuses[1].group == 24);
	CHECK(civilization.bonuses[1].bonus == 0);
}

TEST_CASE("broken civilizations are rejected")
{
	std::vector<std::byte> data;
	append_name(data);
	append_u32(data, 2);
	append_u32(data, 65);
	CHECK_THROWS_AS(formats::read_civilization(data), formats::FormatError);
	std::vector<std::byte> without_bonus = data;
	append_u32(without_bonus, 64);
	CHECK_THROWS_AS(formats::read_civilization(without_bonus), formats::FormatError);
	append_u32(data, 64 + 61);
	CHECK_THROWS_AS(formats::read_civilization(data), formats::FormatError);
}
