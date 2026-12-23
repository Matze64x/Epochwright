#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/object_table.hpp"
#include "formats/table_helpers.hpp"

namespace
{
constexpr uint32_t none = 0xffffffff;

struct References
{
	uint32_t weapon_type = none;
	uint32_t attack_class = none;
	uint32_t graphics_index = none;
	uint32_t resource_type = 0;
};

std::vector<std::byte> make_record(std::string_view name, uint32_t id, const References& references = {})
{
	std::vector<std::byte> record;
	append_padded_text(record, name);
	append_padding(record, 104);
	append_u32(record, 13);
	append_padding(record, 116);
	append_u32(record, id);
	append_u32(record, 135);
	append_padding(record, 132);
	append_f32(record, {0.5f, 4.0f, 2.0f, 1.25f, 0.75f});
	append_padding(record, 156);
	append_f32(record, {3.5f});
	append_padding(record, 172);
	append_u32(record, 115);
	append_padding(record, 188);
	append_u32(record, references.weapon_type);
	append_u32(record, 8);
	for (uint32_t i = 0; i < 6; i++) append_u32(record, 10 + i);
	append_padding(record, 220);
	append_u32(record, id == 7 ? 98 : 0);
	append_u32(record, references.attack_class);
	append_padding(record, 232);
	append_f32(record, {1.5f});
	append_padded_text(record, "Land", 64);
	append_u32(record, references.graphics_index);
	append_padding(record, 336);
	for (const uint32_t sound : {12u, 340u, 341u, none, 349u, 71u}) append_u32(record, sound);
	append_padding(record, 404);
	append_u32(record, 3);
	append_u32(record, references.resource_type);
	append_f32(record, {500.0f});
	append_padding(record, 428);
	append_u32(record, 2);
	append_u32(record, 14);
	append_padding(record, 468);
	append_f32(record, {0.9f});
	append_u32(record, 1145);
	append_padding(record, 516);
	append_f32(record, {0.75f});
	append_padding(record, 568);
	append_u32(record, id == 7 ? 16 : 0);
	append_padding(record, 576);
	append_f32(record, {0.8f});
	append_padding(record, 752);
	append_u32(record, id == 7 ? 4 : 0);
	append_padding(record, 888);
	append_u32(record, id + 1000);
	append_padding(record, 904);
	append_u32(record, 100);
	append_padding(record, 1948);
	return record;
}
} // namespace

TEST_CASE("an object table has the confirmed columns")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append(data, make_record("", 0));
	append(data, make_record("Somebody", 7, {.weapon_type = 2, .attack_class = 48, .graphics_index = 58, .resource_type = 3}));
	const std::vector<formats::ObjectEntry> entries = formats::read_object_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name.empty());
	CHECK(entries[1].name == "Somebody");
	CHECK(entries[1].id == 7);
	CHECK(entries[1].scale == 1.5f);
	CHECK_FALSE(entries[0].projectile_id);
	CHECK(entries[1].projectile_id == 98);
	CHECK_FALSE(entries[0].upgrade_index);
	CHECK_FALSE(entries[0].area_effect);
	CHECK(entries[1].upgrade_index == 16);
	CHECK(entries[1].area_effect == 4);
	CHECK(entries[1].creation_sound == 12);
	CHECK(entries[1].order_sounds == std::array<std::optional<uint32_t>, 2>{340, 341});
	CHECK(entries[1].selection_sounds == std::array<std::optional<uint32_t>, 2>{std::nullopt, 349});
	CHECK(entries[1].death_sound == 71);
	CHECK(entries[1].family_index == 13);
	CHECK(entries[1].hit_points == 135);
	CHECK(entries[1].attack_range == 0.5f);
	CHECK(entries[1].sight_range == 4.0f);
	CHECK(entries[1].splash_radius == 1.25f);
	CHECK(entries[1].attack_interval_seconds == 2.0f);
	CHECK(entries[1].speed == 0.75f);
	CHECK(!entries[1].accepts_all_resources);
	CHECK(entries[1].turn_rate == 3.5f);
	CHECK(entries[1].flight_seconds == 115);
	CHECK(entries[1].weapon_type == formats::WeaponType::Pierce);
	CHECK(entries[1].attack_damage == 8);
	CHECK(entries[1].armor == std::array<uint32_t, 6>{10, 11, 12, 13, 14, 15});
	CHECK(entries[1].attack_class == 48);
	CHECK(entries[1].graphics_index == 58);
	CHECK(entries[1].ai_script_name == "Land");
	CHECK(entries[1].tile_count == 3);
	CHECK(entries[1].resource_type == formats::ResourceType::Wood);
	CHECK(entries[1].resource_amount == 500.0f);
	CHECK(entries[1].population == 2);
	CHECK(entries[1].capacity == 14);
	CHECK(entries[1].elevation == 0.9f);
	CHECK(entries[1].name_string_id == 1145);
	CHECK(entries[1].collision_radius == 0.75f);
	CHECK(entries[1].tech_id == 1007);
	CHECK(entries[1].max_energy == 100);
	CHECK(entries[1].energy_per_second == 0.8f);
}

TEST_CASE("an object of the expansion has a longer record")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	for (const uint32_t id : {6u, 7u})
	{
		append(data, make_record("Somebody", id));
		append_u32(data, 0);
		append_u32(data, 0);
		append_u32(data, 0);
	}
	const std::vector<formats::ObjectEntry> entries = formats::read_object_table(data, formats::GameVersion::Expansion);
	REQUIRE(entries.size() == 2);
	CHECK(entries[1].id == 7);
	CHECK(entries[1].tech_id == 1007);
	CHECK_THROWS_AS(formats::read_object_table(data), formats::FormatError);
}

TEST_CASE("an object can lack a weapon, graphics and a resource")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	append(data, make_record("Nothing", 1));
	append(data, make_record("Town center", 2, {.resource_type = 1}));
	const std::vector<formats::ObjectEntry> entries = formats::read_object_table(data);
	CHECK_FALSE(entries[0].weapon_type);
	CHECK_FALSE(entries[0].attack_class);
	CHECK_FALSE(entries[0].graphics_index);
	CHECK_FALSE(entries[0].resource_type);
	CHECK_FALSE(entries[1].resource_type);
}

TEST_CASE("an object table with unknown values is rejected")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	SECTION("weapon type") append(data, make_record("Somebody", 7, {.weapon_type = 6}));
	SECTION("resource type") append(data, make_record("Somebody", 7, {.resource_type = 7}));
	CHECK_THROWS_AS(formats::read_object_table(data), formats::FormatError);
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
