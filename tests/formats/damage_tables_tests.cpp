#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/damage_tables.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"

namespace
{
// the percentages count up from 100 times the index
void append_entry(std::vector<std::byte>& data, std::string_view name, uint32_t index, std::size_t percentage_count)
{
	append_padded_text(data, name);
	append_u32(data, 0xffffffff);
	append_u32(data, index);
	for (std::size_t i = 0; i < percentage_count; i++) append_u32(data, 100 * index + i);
}

std::vector<std::byte> make_weapon_type_table(uint32_t entry_count)
{
	std::vector<std::byte> data;
	append_u32(data, entry_count);
	for (uint32_t i = 0; i < entry_count; i++) append_entry(data, "weapon", i, 6);
	return data;
}
} // namespace

TEST_CASE("a family table has the damage by attack class")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append_entry(data, "Tank", 0, 68);
	append_entry(data, "Building", 1, 68);
	const std::vector<formats::FamilyEntry> entries = formats::read_family_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name == "Tank");
	CHECK(entries[1].name == "Building");
	CHECK(entries[1].damage_percentages.front() == 100);
	CHECK(entries[1].damage_percentages.back() == 167);
}

TEST_CASE("a weapon type table has the damage by weapon type")
{
	const std::vector<formats::WeaponTypeEntry> entries = formats::read_weapon_type_table(make_weapon_type_table(6));
	REQUIRE(entries.size() == 6);
	CHECK(entries[5].name == "weapon");
	CHECK(entries[5].damage_percentages[std::size_t(formats::WeaponType::Pierce)] == 502);
}

TEST_CASE("a damaged damage table is rejected")
{
	const std::vector<std::byte> data = make_weapon_type_table(6);
	SECTION("wrong size")
	{
		CHECK_THROWS_AS(formats::read_weapon_type_table(std::span(data).first(data.size() - 1)), formats::FormatError);
		CHECK_THROWS_AS(formats::read_family_table(data), formats::FormatError);
	}
	SECTION("wrong number of weapon types") CHECK_THROWS_AS(formats::read_weapon_type_table(make_weapon_type_table(5)), formats::FormatError);
	SECTION("wrong order")
	{
		std::vector<std::byte> unordered;
		append_u32(unordered, 1);
		append_entry(unordered, "Tank", 1, 68);
		CHECK_THROWS_AS(formats::read_family_table(unordered), formats::FormatError);
	}
}
