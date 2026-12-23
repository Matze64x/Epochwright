#include "formats/scenario_script.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
// so that broken files don't take up all the memory
constexpr uint32_t max_entry_count = 100000;

uint32_t read_count(ByteReader& reader)
{
	const uint32_t count = reader.read_u32();
	if (count > max_entry_count || count > reader.get_remaining()) throw FormatError(std::format("The script has a list of {} entries", count));
	return count;
}

template<class T>
std::vector<T> read_list(ByteReader& reader, T (*read)(ByteReader&))
{
	std::vector<T> list;
	for (uint32_t i = read_count(reader); i > 0; i--) list.push_back(read(reader));
	return list;
}

void skip_u32(ByteReader& reader, std::size_t count)
{
	reader.read_bytes(count * sizeof(uint32_t));
}

// each a byte
void skip_flags(ByteReader& reader, std::size_t count)
{
	reader.read_bytes(count);
}

void skip_strings(ByteReader& reader, std::size_t count)
{
	for (std::size_t i = 0; i < count; i++) reader.read_string();
}

// conditions, effects and selectors are counted from 1
std::optional<uint32_t> to_index(uint32_t number)
{
	return number == 0 ? std::nullopt : std::optional(number - 1);
}

// 1 is the whole map
std::optional<uint32_t> to_area(uint32_t number)
{
	return number < 2 ? std::nullopt : std::optional(number - 2);
}

ScriptTest to_test(uint32_t value)
{
	return value > uint32_t(ScriptTest::No) ? ScriptTest::None : ScriptTest(value);
}

ScriptOperation to_operation(uint32_t value, std::array<ScriptOperation, 3> operations)
{
	return value < operations.size() ? operations[value] : ScriptOperation::Set;
}

ScriptTrigger read_trigger(ByteReader& reader)
{
	ScriptTrigger trigger;
	trigger.name = reader.read_string();
	reader.read_string(); // a note of its author
	trigger.is_on = reader.read_u8() != 0;
	trigger.is_looping = reader.read_u8() != 0;
	reader.read_u8(); // not known, hardly ever set
	trigger.is_cinematic = reader.read_u8() != 0;
	trigger.seconds = reader.read_u32();
	skip_u32(reader, 2); // always 0, and a number that nothing refers to
	for (uint32_t i = read_count(reader); i > 0; i--)
	{
		ScriptTrigger::Condition condition;
		condition.is_negated = reader.read_u8() != 0;
		const uint32_t next = reader.read_u32();
		if (next > uint32_t(ScriptTrigger::Operator::Or)) throw FormatError(std::format("The trigger \"{}\" has the operator {}", trigger.name, next));
		condition.next = ScriptTrigger::Operator(next);
		// without any, it is always met
		if (const std::optional<uint32_t> index = to_index(reader.read_u32()))
		{
			condition.condition = *index;
			trigger.conditions.push_back(condition);
		}
	}
	for (uint32_t i = read_count(reader); i > 0; i--)
	{
		const uint32_t delay = reader.read_u32();
		reader.read_u32(); // the operator, which has no meaning here
		if (const std::optional<uint32_t> index = to_index(reader.read_u32())) trigger.effects.push_back({.delay_seconds = delay, .effect = *index});
	}
	return trigger;
}

ScriptCondition read_condition(ByteReader& reader)
{
	ScriptCondition condition;
	condition.name = reader.read_string();
	reader.read_string(); // a note
	condition.chat = reader.read_string();
	condition.type = ScriptCondition::Type(reader.read_u32());
	condition.selector = to_index(reader.read_u32());
	condition.player = ScriptPlayer(reader.read_u32());
	condition.attribute = ScriptPlayerAttribute(reader.read_u32());
	condition.comparison = ScriptComparison(reader.read_u32());
	condition.amount = reader.read_u32();
	condition.other_player = ScriptPlayer(reader.read_u32());
	condition.other_attribute = ScriptPlayerAttribute(reader.read_u32());
	condition.tech = int32_t(reader.read_u32());
	condition.trigger = reader.read_u32();
	reader.read_u8(); // that it has to be on
	condition.wants_fired = reader.read_u8() != 0;
	condition.uses_other_attribute = reader.read_u8() != 0;
	condition.max_seconds = reader.read_u32();
	condition.min_seconds = reader.read_u32();
	condition.hour = reader.read_u32();
	reader.read_u8(); // a level of difficulty is meant
	reader.read_u8(); // the seconds are meant
	condition.uses_hour = reader.read_u8() != 0;
	reader.read_u32(); // not known
	condition.are_enemies = reader.read_u32() == 1;
	reader.read_u32(); // a number that nothing refers to
	return condition;
}

ScriptEffect read_effect(ByteReader& reader)
{
	ScriptEffect effect;
	effect.name = reader.read_string();
	reader.read_string(); // a note
	effect.text_seconds = reader.read_u32();
	effect.text = reader.read_string();
	skip_strings(reader, 2);
	effect.new_name = reader.read_string();
	effect.sound = reader.read_string();
	effect.objective = reader.read_string();
	effect.resource = reader.read_u32();
	effect.are_enemies = reader.read_u32() == 1;
	reader.read_u32();
	effect.new_owner = ScriptPlayer(reader.read_u32());
	effect.player = ScriptPlayer(reader.read_u32());
	effect.other_player = ScriptPlayer(reader.read_u32());
	const uint32_t media_action = reader.read_u32();
	reader.read_u32();
	const uint32_t player_action = reader.read_u32();
	const uint32_t trigger_action = reader.read_u32();
	effect.type = ScriptEffect::Type(reader.read_u32());
	const uint32_t object_action = reader.read_u32();
	effect.tech = int32_t(reader.read_u32());
	effect.graphic = reader.read_u32();
	effect.place_area = to_area(reader.read_u32());
	effect.place_object = to_index(reader.read_u32());
	effect.hour = reader.read_u32();
	effect.day_seconds = reader.read_u32();
	const uint32_t game_action = reader.read_u32();
	const bool adds_objective = reader.read_u32() != 0;
	effect.attribute = reader.read_u32();
	reader.read_u32(); // -1
	skip_u32(reader, 2);
	effect.operation = to_operation(reader.read_u32(), {ScriptOperation::Add, ScriptOperation::Subtract, ScriptOperation::Set});
	effect.value = reader.read_u32();
	effect.subject = to_index(reader.read_u32());
	effect.speaker = effect.subject;
	effect.stance = reader.read_u32();
	effect.mode = ScriptEffect::GoMode(reader.read_u32());
	effect.area = to_area(reader.read_u32());
	effect.target = to_index(reader.read_u32());
	effect.points = reader.read_u32();
	effect.resource_operation = to_operation(reader.read_u32(), {ScriptOperation::Set, ScriptOperation::Add, ScriptOperation::Subtract});
	effect.resource_amount = reader.read_u32();
	effect.shown_area = to_area(reader.read_u32());
	effect.shown_object = to_index(reader.read_u32());
	effect.trigger = reader.read_u32();
	skip_flags(reader, 2);
	effect.uses_shown_area = reader.read_u8() != 0 && effect.shown_area.has_value();
	effect.is_percentage = reader.read_u8() != 0;
	effect.is_given = reader.read_u8() != 0;
	skip_flags(reader, 2);
	const uint32_t computer_action = reader.read_u32();
	effect.military_area = to_area(reader.read_u32());
	reader.read_u32(); // which of their settings
	effect.is_on = reader.read_u8() != 0;
	reader.read_u32(); // a number that is not always one
	effect.camera_seconds = uint32_t(std::max(int32_t(reader.read_u32()), 0));
	effect.camera_distance = uint32_t(std::max(int32_t(reader.read_u32()), 0));
	skip_u32(reader, read_count(reader));
	reader.read_u32();
	effect.direction_object = to_index(reader.read_u32());
	effect.military_target = effect.direction_object;
	effect.toggle = reader.read_u32();
	skip_flags(reader, 2);
	reader.read_u32(); // a number that nothing refers to
	effect.follows_object = reader.read_u8() != 0;
	reader.read_u8(); // whether the player sees it in the history of messages
	switch (effect.type)
	{
	case ScriptEffect::Type::Object: effect.action = object_action; break;
	case ScriptEffect::Type::Player: effect.action = player_action; break;
	case ScriptEffect::Type::Trigger: effect.action = trigger_action; break;
	case ScriptEffect::Type::Media: effect.action = media_action; break;
	case ScriptEffect::Type::Game: effect.action = game_action; break;
	case ScriptEffect::Type::Computer: effect.action = computer_action; break;
	}
	effect.clears_objectives = !adds_objective && effect.type == ScriptEffect::Type::Media && ScriptEffect::MediaAction(media_action) == ScriptEffect::MediaAction::Objective;
	return effect;
}

ScriptSelector read_selector(ByteReader& reader)
{
	ScriptSelector selector;
	selector.name = reader.read_string();
	for (uint32_t i = read_count(reader); i > 0; i--) selector.instance_ids.push_back(reader.read_u32());
	selector.has_instances = reader.read_u8() != 0;
	selector.owner = ScriptPlayer(reader.read_u32());
	selector.family = reader.read_u32();
	selector.object_id = reader.read_u32();
	selector.parent = to_index(reader.read_u32());
	selector.min_count = reader.read_u32();
	selector.max_count = reader.read_u32();
	reader.read_u8(); // that it is looked for again every time
	selector.area_test = to_test(reader.read_u32());
	selector.closeness_test = to_test(reader.read_u32());
	selector.attribute_test = to_test(reader.read_u32());
	selector.visibility_test = to_test(reader.read_u32());
	selector.state_test = to_test(reader.read_u32());
	selector.selection_test = to_test(reader.read_u32());
	selector.area = to_area(reader.read_u32());
	selector.closeness = ScriptSelector::Closeness(reader.read_u32());
	selector.close_to = to_index(reader.read_u32());
	selector.attribute = ScriptUnitAttribute(reader.read_u32());
	selector.min_value = reader.read_u32();
	selector.max_value = reader.read_u32();
	selector.visible_by = ScriptPlayer(reader.read_u32());
	selector.state = reader.read_u32();
	reader.read_u32(); // by whom it is selected
	reader.read_u8();
	reader.read_u32(); // a number that nothing refers to
	return selector;
}

ScriptArea read_area(ByteReader& reader)
{
	ScriptArea area;
	area.name = reader.read_string();
	reader.read_string(); // a note
	area.x = reader.read_f32();
	area.y = reader.read_f32();
	area.first_x = reader.read_f32();
	area.first_y = reader.read_f32();
	area.last_x = reader.read_f32();
	area.last_y = reader.read_f32();
	const bool has_rectangle = reader.read_u8() != 0;
	reader.read_u8(); // whether there is a single cell
	area.is_continent = !has_rectangle;
	skip_u32(reader, 3); // the kind of its cell, 0, and a number that nothing refers to
	return area;
}

template<class T>
void check_index(const std::optional<uint32_t>& index, const std::vector<T>& list, const char* what)
{
	if (index && *index >= list.size()) throw FormatError(std::format("The script refers to the {} {} of {}", what, *index, list.size()));
}

void check(const ScenarioScript& script)
{
	for (const ScriptTrigger& trigger : script.triggers)
	{
		for (const ScriptTrigger::Condition& condition : trigger.conditions) check_index(condition.condition, script.conditions, "condition");
		for (const ScriptTrigger::Effect& effect : trigger.effects) check_index(effect.effect, script.effects, "effect");
	}
}

// what doesn't exist can't be used, but does no harm either
template<class T>
void remove_unknown(std::optional<uint32_t>& index, const std::vector<T>& list)
{
	if (index && *index >= list.size()) index.reset();
}

std::string remove_none(std::string name)
{
	return name == "<NONE>" ? std::string() : std::move(name);
}
} // namespace

namespace
{
// Whether a unit is among some may depend on others, but never on the same ones again.
void check_order(const std::vector<ScriptSelector>& selectors)
{
	std::vector<uint32_t> user_counts(selectors.size());
	const auto visit_used = [&](uint32_t index, const auto& visitor)
	{
		const ScriptSelector& selector = selectors[index];
		if (selector.parent) visitor(*selector.parent);
		// some name one that they don't use
		if (selector.close_to && selector.closeness_test != ScriptTest::None) visitor(*selector.close_to);
	};
	for (uint32_t i = 0; i < selectors.size(); i++) visit_used(i, [&](uint32_t used) { user_counts[used]++; });
	std::vector<uint32_t> unused;
	for (uint32_t i = 0; i < selectors.size(); i++)
	{
		if (user_counts[i] == 0) unused.push_back(i);
	}
	std::size_t count = 0;
	for (; !unused.empty(); count++)
	{
		const uint32_t index = unused.back();
		unused.pop_back();
		visit_used(index, [&](uint32_t used)
		{
			if (--user_counts[used] == 0) unused.push_back(used);
		});
	}
	if (count != selectors.size()) throw FormatError("The script has selections that depend on themselves");
}
} // namespace

ScenarioScript read_scenario_script(std::span<const std::byte> data)
{
	ByteReader reader(data);
	ScenarioScript script;
	script.triggers = read_list(reader, read_trigger);
	script.conditions = read_list(reader, read_condition);
	script.effects = read_list(reader, read_effect);
	script.selectors = read_list(reader, read_selector);
	script.areas = read_list(reader, read_area);
	for (uint32_t i = read_count(reader); i > 0; i--) reader.read_bytes(9); // not known, there never are any
	read_list(reader, read_effect); // the same
	skip_u32(reader, 7); // the next numbers, then two values
	reader.read_string();
	script.hints = reader.read_string();
	script.history = reader.read_string();
	reader.read_string(); // a movie, which none of the missions has
	script.briefing_sound = remove_none(reader.read_string());
	script.briefing = reader.read_string();
	script.briefing_picture = remove_none(reader.read_string());

	check(script);
	for (ScriptCondition& condition : script.conditions) remove_unknown(condition.selector, script.selectors);
	for (ScriptSelector& selector : script.selectors)
	{
		remove_unknown(selector.area, script.areas);
		remove_unknown(selector.close_to, script.selectors);
		remove_unknown(selector.parent, script.selectors);
	}
	check_order(script.selectors);
	for (ScriptEffect& effect : script.effects)
	{
		for (std::optional<uint32_t>* const index : {&effect.subject, &effect.target, &effect.shown_object, &effect.direction_object, &effect.speaker, &effect.place_object, &effect.military_target}) remove_unknown(*index, script.selectors);
		for (std::optional<uint32_t>* const index : {&effect.area, &effect.shown_area, &effect.place_area, &effect.military_area}) remove_unknown(*index, script.areas);
	}
	return script;
}
} // namespace formats
