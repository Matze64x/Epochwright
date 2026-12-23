#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/area_effect_table.hpp"
#include "formats/byte_writer.hpp"
#include "formats/calamity_table.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"
#include "formats/upgrade_table.hpp"

TEST_CASE("an upgrade table has gains and costs")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	std::vector<std::byte> record;
	append_padded_text(record, "Long Bow");
	append_f32(record, {0.15f, 0.25f, 0.5f, 0.75f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f});
	append_padding(record, 156);
	append_f32(record, {2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f});
	append_padding(record, 240);
	append(data, record);
	const std::vector<formats::UpgradeEntry> entries = formats::read_upgrade_table(data);
	REQUIRE(entries.size() == 1);
	CHECK(entries[0].name == "Long Bow");
	CHECK(entries[0].attack.gain == 0.15f);
	CHECK(entries[0].attack.cost == 2.0f);
	CHECK(entries[0].range.gain == 0.75f);
	CHECK(entries[0].armor.front().gain == 1.0f);
	CHECK(entries[0].armor.back().gain == 6.0f);
	CHECK(entries[0].armor.back().cost == 11.0f);
	data.pop_back();
	CHECK_THROWS_AS(formats::read_upgrade_table(data), formats::FormatError);
}

TEST_CASE("an area effect table has kinds, amounts and ranges")
{
	std::vector<std::byte> data;
	append_u32(data, 2);
	for (const uint32_t kind : {1u, 8u})
	{
		std::vector<std::byte> record;
		append_padded_text(record, "Hospital");
		append_u32(record, 28);
		append_u32(record, 26);
		append_u32(record, kind);
		append_padding(record, 140);
		append_u32(record, 3);
		append_padding(record, 156);
		append_f32(record, {7.0f});
		append_padding(record, 188);
		append(data, record);
	}
	const std::vector<formats::AreaEffectEntry> entries = formats::read_area_effect_table(data);
	REQUIRE(entries.size() == 2);
	CHECK(entries[0].name == "Hospital");
	CHECK(entries[0].number == 26);
	CHECK(entries[0].kind == formats::AreaEffectKind::Healing);
	CHECK(entries[0].healing == 3);
	CHECK(entries[0].range == 7.0f);
	CHECK_FALSE(entries[1].kind);
	data.pop_back();
	CHECK_THROWS_AS(formats::read_area_effect_table(data), formats::FormatError);
}

TEST_CASE("a calamity table has distances, energy and victims")
{
	std::vector<std::byte> data;
	append_u32(data, 1);
	std::vector<std::byte> record;
	append_padded_text(record, "Plague");
	append_f32(record, {0.9f, 0.1f});
	append_padding(record, 120);
	append_f32(record, {6.0f});
	append_padding(record, 128);
	append_u32(record, 7);
	append_padding(record, 140);
	append_u32(record, 300000);
	append_padding(record, 212);
	append_u32(record, 375);
	append_padding(record, 220);
	append_u32(record, 100);
	append_u32(record, 72);
	append_u32(record, 9181);
	append_padding(record, 236);
	append(data, record);
	const std::vector<formats::CalamityEntry> entries = formats::read_calamity_table(data);
	REQUIRE(entries.size() == 1);
	CHECK(entries[0].name == "Plague");
	CHECK(entries[0].number == 7);
	CHECK(entries[0].radius == 0.9f);
	CHECK(entries[0].spread_chance == 0.1f);
	CHECK(entries[0].range == 6.0f);
	CHECK(entries[0].duration_ms == 300000);
	CHECK(entries[0].sound == 375);
	CHECK(entries[0].energy == 100);
	CHECK(entries[0].victims == 72);
	CHECK(entries[0].name_string_id == 9181);
	data.pop_back();
	CHECK_THROWS_AS(formats::read_calamity_table(data), formats::FormatError);
}
