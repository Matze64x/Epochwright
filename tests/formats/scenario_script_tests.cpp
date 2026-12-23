#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/byte_writer.hpp"
#include "formats/error.hpp"
#include "formats/scenario_script.hpp"

namespace
{
using formats::ScriptPlayer;

void append_values(std::vector<std::byte>& data, std::initializer_list<uint32_t> values)
{
	for (const uint32_t value : values) append_u32(data, value);
}

void append_flags(std::vector<std::byte>& data, std::initializer_list<uint32_t> values)
{
	for (const uint32_t value : values) append_u8(data, value);
}

// fires the only effect after 5 seconds, if the only condition isn't met for 3 seconds
std::vector<std::byte> make_trigger(uint32_t condition, uint32_t effect)
{
	std::vector<std::byte> data;
	append_string(data, "Victory");
	append_string(data, "a note");
	append_flags(data, {1, 0, 0, 1});
	append_values(data, {3, 0, 77});
	append_u32(data, 1);
	append_u8(data, 1);
	append_values(data, {0, condition});
	append_values(data, {1, 5, 0, effect});
	return data;
}

std::vector<std::byte> make_condition()
{
	std::vector<std::byte> data;
	append_string(data, "enough food");
	append_string(data, "");
	append_string(data, "");
	// player 2 has at least 300 food
	append_values(data, {2, 1, 8, 5, 3, 300, 7, 2, 0, 0});
	append_flags(data, {0, 1, 0});
	append_values(data, {900, 600, 0});
	append_flags(data, {0, 0, 0});
	append_values(data, {0, 0, 12});
	return data;
}

// moves the first selector to the first area
std::vector<std::byte> make_effect()
{
	std::vector<std::byte> data;
	append_string(data, "go there");
	append_string(data, "");
	append_u32(data, 20);
	for (int i = 0; i < 6; i++) append_string(data, i == 4 ? "voice.mp3" : "");
	append_values(data, {0, 0, 7, 7, 9, 8, 0, 0, 0, 0, 1, 6, 0, 0, 0, 0, 15, 0, 0, 0, 0, 0xffffffff, 0, 0xffffffff, 2, 50, 1, 0, 2, 2, 9, 1, 0, 0, 0, 0, 4});
	append_flags(data, {0, 1, 1, 0, 1, 1, 0});
	append_values(data, {0, 0, 0});
	append_u8(data, 0);
	append_values(data, {0, 0xffffffff, 51});
	append_values(data, {2, 5, 6});
	append_values(data, {8, 0, 0});
	append_flags(data, {0, 1});
	append_u32(data, 13);
	append_flags(data, {0, 0});
	return data;
}

// whether it has to be away from another one, which is counted from 1
std::vector<std::byte> make_selector(uint32_t closeness_test, uint32_t close_to)
{
	std::vector<std::byte> data;
	append_string(data, "the hero");
	append_values(data, {1, 0x01000158});
	append_u8(data, 1);
	append_values(data, {7, 0, 501, 0, 1, 2});
	append_u8(data, 1);
	append_values(data, {1, closeness_test, 0, 0, 0, 0, 2, 2, close_to, 16, 1, 1, 7, 1000, 7});
	append_u8(data, 0);
	append_u32(data, 14);
	return data;
}

std::vector<std::byte> make_area()
{
	std::vector<std::byte> data;
	append_string(data, "the hill");
	append_string(data, "");
	append_f32(data, {0.0f, 0.0f, 86.0f, 14.0f, 109.0f, 36.0f});
	append_flags(data, {1, 0});
	append_values(data, {0, 0, 45});
	return data;
}

std::vector<std::byte> make_script(uint32_t condition = 1, uint32_t effect = 1, uint32_t second_closeness_test = 0)
{
	std::vector<std::byte> data;
	for (const std::vector<std::byte>& entry : {make_trigger(condition, effect), make_condition(), make_effect()})
	{
		append_u32(data, 1);
		append(data, entry);
	}
	append_u32(data, 2);
	append(data, make_selector(2, 2));
	append(data, make_selector(second_closeness_test, 1));
	append_u32(data, 1);
	append(data, make_area());
	append_values(data, {0, 0});
	append_values(data, {1, 1, 1, 1, 1, 0, 0});
	for (const std::string_view text : {"", "a hint", "a history", "<NONE>", "Introduction", "Objectives: win", "Picture"}) append_string(data, text);
	return data;
}
} // namespace

TEST_CASE("a script has triggers with conditions and effects")
{
	const formats::ScenarioScript script = formats::read_scenario_script(make_script());
	REQUIRE(script.triggers.size() == 1);
	const formats::ScriptTrigger& trigger = script.triggers[0];
	CHECK(trigger.name == "Victory");
	CHECK(trigger.is_on);
	CHECK(!trigger.is_looping);
	CHECK(trigger.is_cinematic);
	CHECK(trigger.seconds == 3);
	REQUIRE(trigger.conditions.size() == 1);
	CHECK(trigger.conditions[0].is_negated);
	CHECK(trigger.conditions[0].condition == 0);
	REQUIRE(trigger.effects.size() == 1);
	CHECK(trigger.effects[0].delay_seconds == 5);
	CHECK(trigger.effects[0].effect == 0);

	REQUIRE(script.conditions.size() == 1);
	const formats::ScriptCondition& condition = script.conditions[0];
	CHECK(condition.type == formats::ScriptCondition::Type::PlayerAttribute);
	CHECK(condition.player == ScriptPlayer(8));
	CHECK(condition.attribute == formats::ScriptPlayerAttribute::Food);
	CHECK(condition.comparison == formats::ScriptComparison::GreaterOrEqual);
	CHECK(condition.amount == 300);
	CHECK(condition.wants_fired);
	CHECK(condition.min_seconds == 600);
	CHECK(condition.max_seconds == 900);

	REQUIRE(script.effects.size() == 1);
	const formats::ScriptEffect& effect = script.effects[0];
	CHECK(effect.type == formats::ScriptEffect::Type::Object);
	CHECK(effect.action == uint32_t(formats::ScriptEffect::ObjectAction::GoToArea));
	CHECK(effect.sound == "voice.mp3");
	CHECK(effect.player == ScriptPlayer(9));
	CHECK(effect.operation == formats::ScriptOperation::Set);
	CHECK(effect.value == 50);
	CHECK(effect.subject == 0u);
	CHECK(effect.mode == formats::ScriptEffect::GoMode::Attack);
	CHECK(effect.area == 0u);
	// there is no such selector
	CHECK(!effect.target);
	CHECK(effect.trigger == 4);
	CHECK(effect.camera_distance == 51);
	CHECK(effect.camera_seconds == 0);
}

TEST_CASE("a script has selectors, areas and texts")
{
	const formats::ScenarioScript script = formats::read_scenario_script(make_script());
	REQUIRE(script.selectors.size() == 2);
	const formats::ScriptSelector& selector = script.selectors[0];
	CHECK(selector.name == "the hero");
	CHECK(selector.has_instances);
	CHECK(selector.instance_ids == std::vector<uint32_t>{0x01000158});
	CHECK(selector.owner == ScriptPlayer::First);
	CHECK(selector.object_id == 501);
	CHECK(selector.min_count == 1);
	CHECK(selector.max_count == 2);
	CHECK(selector.area_test == formats::ScriptTest::Yes);
	CHECK(selector.closeness_test == formats::ScriptTest::No);
	CHECK(selector.area == 0u);
	CHECK(selector.closeness == formats::ScriptSelector::Closeness::Near);
	CHECK(selector.close_to == 1u);
	CHECK(selector.attribute == formats::ScriptUnitAttribute::IsComplete);

	REQUIRE(script.areas.size() == 1);
	CHECK(script.areas[0].first_x == 86.0f);
	CHECK(script.areas[0].first_y == 14.0f);
	CHECK(script.areas[0].last_x == 109.0f);
	CHECK(script.areas[0].last_y == 36.0f);
	CHECK(!script.areas[0].is_continent);

	CHECK(script.hints == "a hint");
	CHECK(script.history == "a history");
	CHECK(script.briefing == "Objectives: win");
	CHECK(script.briefing_sound == "Introduction");
	CHECK(script.briefing_picture == "Picture");
}

TEST_CASE("an invalid script is rejected")
{
	CHECK_THROWS_AS(formats::read_scenario_script(make_script(2, 1)), formats::FormatError);
	CHECK_THROWS_AS(formats::read_scenario_script(make_script(1, 2)), formats::FormatError);
	std::vector<std::byte> data = make_script();
	data.resize(data.size() / 2);
	CHECK_THROWS_AS(formats::read_scenario_script(data), formats::FormatError);
	data.clear();
	append_u32(data, 0xffffffff);
	CHECK_THROWS_AS(formats::read_scenario_script(data), formats::FormatError);
	// two that depend on each other
	CHECK_THROWS_AS(formats::read_scenario_script(make_script(1, 1, 1)), formats::FormatError);
	// a trigger that needs nothing
	CHECK(formats::read_scenario_script(make_script(0, 1)).triggers[0].conditions.empty());
}
