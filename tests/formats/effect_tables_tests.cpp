#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/effect_tables.hpp"
#include "formats/error.hpp"
#include "formats/table_helpers.hpp"

namespace
{
void append_event(std::vector<std::byte>& data, std::string_view name, const std::vector<uint32_t>& effects)
{
	append_padded_text(data, name);
	append_u32(data, 270);
	append_u32(data, effects.size());
	for (const uint32_t effect : effects) append_u32(data, effect);
}

void append_effect(std::vector<std::byte>& data, uint32_t number, uint32_t object_id, uint32_t kind, std::array<uint32_t, 3> values)
{
	for (const uint32_t value : {99u, number, 0u, 0u, 0u, object_id, values[0], 0u, kind, values[1], 98u, 97u, values[2], 15u, 0u, 0u, 0u}) append_u32(data, value);
}
} // namespace

TEST_CASE("events have a name and their effects")
{
	std::vector<std::byte> data;
	append_event(data, "Epoch Stone", {4, 7});
	append_event(data, "", {});
	append_event(data, "Epoch Copper", {});
	const std::vector<formats::EventEntry> events = formats::read_event_table(data);
	REQUIRE(events.size() == 2);
	CHECK(events[0].name == "Epoch Stone");
	CHECK(events[0].effects == std::vector<uint32_t>{4, 7});
	CHECK(events[1].effects.empty());
	CHECK(events[0].index == 0);
	CHECK(events[1].index == 2);
	for (const std::size_t size : {std::size_t(50), std::size_t(105), std::size_t(110)}) CHECK_THROWS_AS(formats::read_event_table(std::span(data).first(size)), formats::FormatError);
}

TEST_CASE("effects have the value that belongs to their kind")
{
	std::vector<std::byte> data;
	append_effect(data, 0, 5, 6, {1, 2, 3});
	append_effect(data, 11, 5, 6, {1, 2, 3});
	append_effect(data, 12, 5, 19, {1, 2, 3});
	append_effect(data, 13, 5, 17, {1, 2, 3});
	// unknown, and one that has no value
	append_effect(data, 14, 5, 8, {1, 2, 3});
	append_effect(data, 15, 5, 19, {0xffffffff, 2, 3});
	append_effect(data, 16, 5, 1, {1, 2, 3});
	const std::vector<formats::EffectEntry> effects = formats::read_effect_table(data);
	REQUIRE(effects.size() == 4);
	CHECK(effects[0].number == 11);
	CHECK(effects[0].kind == formats::EffectKind::Look);
	CHECK(effects[0].object_id == 5);
	CHECK(effects[0].value == 2);
	CHECK(effects[1].value == 1);
	CHECK(effects[2].value == 3);
	CHECK(effects[3].value == 15);
	data.pop_back();
	CHECK_THROWS_AS(formats::read_effect_table(data), formats::FormatError);
}

TEST_CASE("effects of the expansion have five more columns")
{
	std::vector<std::byte> data;
	for (const uint32_t number : {11u, 12u})
	{
		append_effect(data, number, 5, 6, {1, 2, 3});
		for (uint32_t i = 0; i < 5; i++) append_u32(data, 1);
	}
	const std::vector<formats::EffectEntry> effects = formats::read_effect_table(data, formats::GameVersion::Expansion);
	REQUIRE(effects.size() == 2);
	CHECK(effects[1].number == 12);
	CHECK(effects[1].value == 2);
	data.pop_back();
	CHECK_THROWS_AS(formats::read_effect_table(data, formats::GameVersion::Expansion), formats::FormatError);
}

TEST_CASE("effects can change an attribute of an object or a set")
{
	std::vector<std::byte> data;
	const auto append_change = [&](uint32_t object_id, float amount, float part, uint32_t set, uint32_t attribute, uint32_t area_effect)
	{
		for (const uint32_t value : {99u, 7u, 0u, std::bit_cast<uint32_t>(amount), std::bit_cast<uint32_t>(part), object_id, 0u, set, 2u, 0u, 0u, attribute, 0u, 15u, area_effect, 0u, 0u}) append_u32(data, value);
	};
	append_change(1, 0.5f, 0.0f, 0xffffffff, 9, 0);
	append_change(0xffffffff, 0.0f, -0.25f, 92, 26, 0xffffffff);
	append_change(39, 0.0f, 0.0f, 0, 40, 17);
	const std::vector<formats::EffectEntry> effects = formats::read_effect_table(data);
	REQUIRE(effects.size() == 3);
	REQUIRE(effects[0].change);
	CHECK(effects[0].object_id == 1);
	CHECK(effects[0].change->attribute == formats::EffectAttribute::Speed);
	CHECK(effects[0].change->amount == 0.5f);
	CHECK(!effects[0].change->unit_set);
	CHECK(effects[1].change->attribute == formats::EffectAttribute::WoodTime);
	CHECK(effects[1].change->part == -0.25f);
	CHECK(effects[1].change->unit_set == 92);
	CHECK(!effects[2].change->unit_set);
	CHECK(effects[2].change->area_effect == 17);
}
