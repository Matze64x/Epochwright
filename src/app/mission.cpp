#include "app/mission.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string_view>

namespace app
{
namespace
{
using formats::ScriptEffect;
using formats::ScriptPlayer;
using sim::Script;
using Kind = sim::Script::Effect::Kind;

// What the game calls a player is one more than the first of them for player 1, and so on.
constexpr uint32_t settlement_tech = 1028;
constexpr uint32_t town_center_tech = 1025;
constexpr uint32_t first_player = uint32_t(ScriptPlayer::First);

sim::Fixed to_fixed(float value)
{
	return sim::Fixed::from_raw(int64_t(double(value) * double(int64_t(1) << sim::Fixed::fraction_bits)));
}

uint32_t to_mask(ScriptPlayer player, std::size_t player_count)
{
	const uint32_t everybody = uint32_t((uint64_t(1) << player_count) - 1);
	const uint32_t human = uint32_t(1) << mission_human;
	if (uint32_t(player) >= first_player)
	{
		const uint32_t index = uint32_t(player) - first_player + 1;
		return index < player_count ? uint32_t(1) << index : 0;
	}
	switch (uint32_t(player))
	{
	case uint32_t(ScriptPlayer::Nature): return 1;
	case 1:
	case uint32_t(ScriptPlayer::Human): return human & everybody;
	case 2:
	case uint32_t(ScriptPlayer::AllComputers): return everybody & ~human & ~uint32_t(1);
	default: return everybody & ~uint32_t(1);
	}
}

// the first one of those that are meant
sim::PlayerId to_player(ScriptPlayer player, std::size_t player_count)
{
	const uint32_t mask = to_mask(player, player_count);
	for (std::size_t i = 0; i < player_count; i++)
	{
		if (mask >> i & 1) return sim::PlayerId(i);
	}
	return 0;
}

Script::Test to_test(formats::ScriptTest test)
{
	return Script::Test(uint8_t(test));
}

Script::Operation to_operation(formats::ScriptOperation operation)
{
	return Script::Operation(uint8_t(operation));
}

// The families are only known by the names of the few selectors that have one.
bool is_in_family(const sim::EntityType& type, const formats::ObjectEntry& object, uint32_t family)
{
	const bool is_unit = type.speed > sim::Fixed();
	switch (family)
	{
	case 17: return object.name.contains("Airport");
	case 18:
	case 19:
	case 214: return type.is_building;
	case 20:
	case 21: return is_unit && type.medium == sim::Medium::Air;
	case 23: return type.is_unique && is_unit;
	case 24:
	case 25:
	case 217: return is_unit && type.medium == sim::Medium::Water;
	case 31: return is_unit && type.capacity > 0;
	case 41: return object.name.starts_with("Mech ");
	case 46:
	case 47: return object.name.starts_with("Siege") || object.name.starts_with("Gun ");
	case 51:
	case 52: return type.is_worker;
	case 85:
	case 100: return object.name.starts_with("Arch");
	default: return is_unit;
	}
}

Script::UnitValue get_improvement(sim::Stat stat)
{
	return Script::UnitValue(std::size_t(Script::UnitValue::Improvement) + std::size_t(stat));
}

// For a certain kind of unit, some of them tell how often it was improved.
Script::UnitValue to_selector_value(const formats::ScriptSelector& selector);

Script::UnitValue to_unit_value(formats::ScriptUnitAttribute attribute)
{
	using Attribute = formats::ScriptUnitAttribute;
	switch (attribute)
	{
	case Attribute::HitPoints: return Script::UnitValue::HitPoints;
	case Attribute::Stone:
	case Attribute::Gold:
	case Attribute::Wood:
	case Attribute::Food:
	case Attribute::Iron: return Script::UnitValue::Resources;
	case Attribute::FlightTime: return Script::UnitValue::FlightTime;
	case Attribute::Cargo:
	case Attribute::Garrison: return Script::UnitValue::Passengers;
	case Attribute::Size: return Script::UnitValue::Size;
	case Attribute::Power: return Script::UnitValue::Power;
	case Attribute::IsComplete: return Script::UnitValue::IsComplete;
	case Attribute::Attack: return Script::UnitValue::Damage;
	case Attribute::Altitude: return Script::UnitValue::Altitude;
	case Attribute::Sight: return Script::UnitValue::Sight;
	case Attribute::Speed: return Script::UnitValue::Speed;
	default: break;
	}
	const uint32_t number = uint32_t(attribute);
	// what a citizen carries, and how long what isn't finished yet stays
	if (number == 1) return Script::UnitValue::Carried;
	if (number == 15) return Script::UnitValue::IsComplete;
	if (number < uint32_t(Attribute::FirstVariable) || number > uint32_t(Attribute::LastVariable)) return Script::UnitValue::Unknown;
	return Script::UnitValue(uint32_t(Script::UnitValue::Variable) + number - uint32_t(Attribute::FirstVariable));
}

Script::UnitValue to_selector_value(const formats::ScriptSelector& selector)
{
	const uint32_t number = uint32_t(selector.attribute);
	constexpr uint32_t max_level = 10;
	const bool is_level = selector.object_id != 0 && selector.max_value < max_level;
	const std::array<sim::Stat, 4> weapons{sim::Stat::Armor, sim::Stat(uint32_t(sim::Stat::Armor) + 1), sim::Stat(uint32_t(sim::Stat::Armor) + 2), sim::Stat(uint32_t(sim::Stat::Armor) + 3)};
	switch (number)
	{
	case 20:
	case 21: return get_improvement(weapons[number - 20]);
	case 27: return is_level ? get_improvement(sim::Stat::Damage) : Script::UnitValue::Damage;
	case 33: return is_level ? get_improvement(sim::Stat::HitPoints) : Script::UnitValue::HitPoints;
	case 37: return is_level ? get_improvement(sim::Stat::Range) : Script::UnitValue::Sight;
	case 38: return is_level ? get_improvement(sim::Stat::Speed) : Script::UnitValue::Speed;
	default: return to_unit_value(selector.attribute);
	}
}

Script::Activity to_activity(uint32_t state)
{
	if (state > 1000 && state < 2000) return Script::Activity::Flying;
	if (state > 2000 && state < 3000) return Script::Activity::Attacking;
	if (state > 4000 && state < 5000) return Script::Activity::Working;
	if (state == 5000) return Script::Activity::Idle;
	if (state == 6001 || state == 6002) return Script::Activity::Dead;
	return Script::Activity::Any;
}

struct PlayerValue
{
	Script::PlayerValue value;
	uint32_t index = 0;
};

// none if it isn't known
std::optional<PlayerValue> to_player_value(uint32_t attribute)
{
	using Attribute = formats::ScriptPlayerAttribute;
	const auto resource = [](sim::Resource value) { return uint32_t(value); };
	switch (Attribute(attribute))
	{
	case Attribute::AllResources: return PlayerValue{Script::PlayerValue::EveryResource};
	case Attribute::Stone: return PlayerValue{Script::PlayerValue::Resource, resource(sim::Resource::Stone)};
	case Attribute::Gold: return PlayerValue{Script::PlayerValue::Resource, resource(sim::Resource::Gold)};
	case Attribute::Wood: return PlayerValue{Script::PlayerValue::Resource, resource(sim::Resource::Wood)};
	case Attribute::Food:
	case Attribute::GatheredFood: return PlayerValue{Script::PlayerValue::Resource, resource(sim::Resource::Food)};
	case Attribute::Iron: return PlayerValue{Script::PlayerValue::Resource, resource(sim::Resource::Iron)};
	case Attribute::Population: return PlayerValue{Script::PlayerValue::Population};
	case Attribute::MaxPopulation: return PlayerValue{Script::PlayerValue::MaxPopulation};
	case Attribute::Units: return PlayerValue{Script::PlayerValue::Units};
	case Attribute::FoodTribute: return PlayerValue{Script::PlayerValue::Tribute, resource(sim::Resource::Food)};
	case Attribute::WoodTribute: return PlayerValue{Script::PlayerValue::Tribute, resource(sim::Resource::Wood)};
	case Attribute::GoldTribute: return PlayerValue{Script::PlayerValue::Tribute, resource(sim::Resource::Gold)};
	case Attribute::IronTribute: return PlayerValue{Script::PlayerValue::Tribute, resource(sim::Resource::Iron)};
	case Attribute::Army: return PlayerValue{Script::PlayerValue::Soldiers};
	case Attribute::Citizens: return PlayerValue{Script::PlayerValue::Workers};
	case Attribute::AnyResource: return PlayerValue{Script::PlayerValue::AnyResource};
	default: break;
	}
	if (attribute < uint32_t(Attribute::FirstVariable) || attribute > uint32_t(Attribute::LastVariable)) return std::nullopt;
	return PlayerValue{Script::PlayerValue::Variable, attribute - uint32_t(Attribute::FirstVariable)};
}

bool has_center(const formats::Scenario& scenario, const GameRules& rules, std::size_t player)
{
	return std::ranges::any_of(scenario.objects, [&](const formats::MapObject& object)
	{
		if (object.owner != player) return false;
		const auto type = rules.types_by_object_id.find(object.object_id);
		return type != rules.types_by_object_id.end() && rules.rules.types[type->second].is_building && std::ranges::all_of(rules.rules.types[type->second].accepts, [](bool value) { return value; });
	});
}

// Whoever has a town plays like the computer does in other games, for as long as the script doesn't change that.
std::vector<bool> find_active_computers(const formats::Scenario& scenario, const GameRules& rules, std::size_t player_count)
{
	std::vector<bool> are_active(player_count);
	for (std::size_t i = mission_human + 1; i < player_count; i++) are_active[i] = has_center(scenario, rules, i);
	return are_active;
}

class ScriptMaker
{
public:
	ScriptMaker(const formats::Scenario& scenario, const GameData& data, const GameRules& rules, std::size_t player_count) : scenario(scenario), source(*scenario.script), data(data), rules(rules), player_count(player_count)
	{
		for (std::size_t i = 0; i < scenario.objects.size(); i++) entities_by_instance.emplace(scenario.objects[i].instance_id, sim::EntityId(i));
		for (std::size_t i = 0; i < rules.techs.size(); i++) techs_by_number.emplace(rules.techs[i]->id, uint32_t(i));
	}

	Script run() const
	{
		Script script;
		for (const formats::ScriptArea& area : source.areas) script.areas.push_back(make_area(area));
		for (const formats::ScriptSelector& selector : source.selectors) script.selectors.push_back(make_selector(selector));
		for (const formats::ScriptCondition& condition : source.conditions) script.conditions.push_back(make_condition(condition));
		for (const ScriptEffect& effect : source.effects) script.effects.push_back(make_effect(effect));
		for (const formats::ScriptTrigger& trigger : source.triggers) script.triggers.push_back(make_trigger(trigger));
		for (std::size_t i = 0; i < data.objects.size() && i < rules.rules.types.size(); i++)
		{
			if (data.objects[i].name == "b  Town Center") script.residents.emplace(uint32_t(i), 5);
			else if (data.objects[i].name.contains("Capitol") && rules.rules.types[i].is_building) script.residents.emplace(uint32_t(i), 15);
		}
		const std::vector<bool> are_active = find_active_computers(scenario, rules, player_count);
		for (std::size_t i = 0; i < are_active.size(); i++) script.active_players |= uint32_t(are_active[i]) << i;
		return script;
	}

private:
	const formats::Scenario& scenario;
	const formats::ScenarioScript& source;
	const GameData& data;
	const GameRules& rules;
	std::size_t player_count;
	std::map<uint32_t, sim::EntityId> entities_by_instance;
	std::map<uint32_t, uint32_t> techs_by_number;

	static Script::Area make_area(const formats::ScriptArea& area)
	{
		const sim::Fixed one = sim::Fixed::from_int(1);
		Script::Area result{.first = {to_fixed(std::min(area.first_x, area.last_x)), to_fixed(std::min(area.first_y, area.last_y))}, .last = {to_fixed(std::max(area.first_x, area.last_x)) + one, to_fixed(std::max(area.first_y, area.last_y)) + one}, .ground = std::nullopt};
		if (area.is_continent) result.ground = sim::Vec2{to_fixed(area.x) + sim::Fixed::from_ratio(1, 2), to_fixed(area.y) + sim::Fixed::from_ratio(1, 2)};
		return result;
	}

	Script::Selector make_selector(const formats::ScriptSelector& selector) const
	{
		Script::Selector result{
			.players = to_mask(selector.owner, player_count),
			.min_count = selector.min_count,
			.max_count = selector.max_count,
			.area_test = to_test(selector.area_test),
			.area = selector.area,
			.closeness_test = to_test(selector.closeness_test),
			.closeness = selector.closeness > formats::ScriptSelector::Closeness::Near ? Script::Closeness::Near : Script::Closeness(uint8_t(selector.closeness)),
			.close_to = selector.close_to,
			.value_test = to_test(selector.attribute_test),
			.value = to_selector_value(selector),
			.min_value = selector.min_value,
			.max_value = selector.max_value,
			.visibility_test = to_test(selector.visibility_test),
			.visible_by = to_player(selector.visible_by, player_count),
			.activity_test = to_test(selector.state_test),
			.activity = to_activity(selector.state),
			.selection_test = to_test(selector.selection_test),
			.parent = selector.parent
		};
		if (selector.has_instances)
		{
			result.entities.emplace();
			for (const uint32_t instance : selector.instance_ids)
			{
				const auto found = entities_by_instance.find(instance);
				if (found != entities_by_instance.end()) result.entities->push_back(found->second);
			}
		}
		if (selector.object_id != 0)
		{
			const auto found = rules.types_by_object_id.find(selector.object_id);
			result.types.emplace();
			if (found != rules.types_by_object_id.end()) result.types->push_back(found->second);
		}
		// the size of buildings and who is a hero, which nothing else has
		else if (selector.family == 0 && selector.attribute_test != formats::ScriptTest::None && (uint32_t(selector.attribute) == 66 || uint32_t(selector.attribute) == 61))
		{
			const bool wants_buildings = uint32_t(selector.attribute) == 66;
			result.types.emplace();
			for (std::size_t i = 0; i < data.objects.size() && i < rules.rules.types.size(); i++)
			{
				const sim::EntityType& type = rules.rules.types[i];
				if (wants_buildings ? type.is_building && type.size >= selector.min_value : !type.is_unique) result.types->push_back(uint32_t(i));
			}
		}
		else if (selector.family != 0)
		{
			result.types.emplace();
			for (std::size_t i = 0; i < data.objects.size() && i < rules.rules.types.size(); i++)
			{
				if (!data.objects[i].name.empty() && is_in_family(rules.rules.types[i], data.objects[i], selector.family)) result.types->push_back(uint32_t(i));
			}
		}
		return result;
	}

	Script::Condition make_condition(const formats::ScriptCondition& condition) const
	{
		using Type = formats::ScriptCondition::Type;
		Script::Condition result{.player = to_player(condition.player, player_count), .other_player = to_player(condition.other_player, player_count)};
		switch (condition.type)
		{
		case Type::ObjectExists:
			if (!condition.selector) break;
			result.kind = Script::Condition::Kind::Exists;
			result.selector = *condition.selector;
			break;
		case Type::PlayerAttribute:
		{
			const std::optional<PlayerValue> value = to_player_value(uint32_t(condition.attribute));
			if (!value || condition.comparison > formats::ScriptComparison::Greater) break;
			result.kind = Script::Condition::Kind::PlayerValue;
			result.value = value->value;
			result.value_index = value->index;
			result.comparison = Script::Comparison(uint8_t(condition.comparison));
			result.amount = condition.amount;
			if (!condition.uses_other_attribute) break;
			if (const std::optional<PlayerValue> other = to_player_value(uint32_t(condition.other_attribute)))
			{
				result.other_value = other->value;
				result.other_value_index = other->index;
			}
			break;
		}
		case Type::HasTechnology:
		{
			constexpr int32_t max_epoch = 100;
			if (condition.tech >= 0 && condition.tech < max_epoch)
			{
				result.kind = Script::Condition::Kind::HasEpoch;
				result.amount = uint32_t(condition.tech);
				break;
			}
			const auto found = techs_by_number.find(uint32_t(condition.tech));
			if (found == techs_by_number.end()) break;
			result.kind = Script::Condition::Kind::HasTech;
			result.tech = found->second;
			break;
		}
		case Type::Trigger:
			if (condition.trigger >= source.triggers.size()) break;
			result.kind = condition.wants_fired ? Script::Condition::Kind::HasFired : Script::Condition::Kind::IsOn;
			result.trigger = condition.trigger;
			break;
		case Type::Diplomacy: result.kind = condition.are_enemies ? Script::Condition::Kind::AreEnemies : Script::Condition::Kind::AreAllies; break;
		case Type::Time:
			result.kind = condition.uses_hour ? Script::Condition::Kind::Hour : Script::Condition::Kind::Time;
			result.amount = condition.hour;
			result.first_second = condition.min_seconds;
			result.last_second = std::max(condition.max_seconds, condition.min_seconds);
			break;
		case Type::Chat: break;
		}
		return result;
	}

	Script::Trigger make_trigger(const formats::ScriptTrigger& trigger) const
	{
		Script::Trigger result{.is_on = trigger.is_on, .is_looping = trigger.is_looping, .ticks = uint32_t(trigger.seconds * sim::ticks_per_second), .conditions = {}, .effects = {}};
		Script::Trigger::Operator previous = Script::Trigger::Operator::And;
		for (const formats::ScriptTrigger::Condition& condition : trigger.conditions)
		{
			result.conditions.push_back({.is_negated = condition.is_negated, .previous = previous, .condition = condition.condition});
			previous = condition.next == formats::ScriptTrigger::Operator::Or ? Script::Trigger::Operator::Or : Script::Trigger::Operator::And;
		}
		for (const formats::ScriptTrigger::Effect& effect : trigger.effects) result.effects.push_back({.delay_ticks = uint32_t(effect.delay_seconds * sim::ticks_per_second), .effect = effect.effect});
		return result;
	}

	Script::Effect make_effect(const ScriptEffect& effect) const
	{
		Script::Effect result{.subject = effect.subject, .players = to_mask(effect.player, player_count), .operation = to_operation(effect.operation), .value = effect.value, .is_percentage = effect.is_percentage};
		switch (effect.type)
		{
		case ScriptEffect::Type::Object: set_object_effect(result, effect); break;
		case ScriptEffect::Type::Player: set_player_effect(result, effect); break;
		case ScriptEffect::Type::Trigger:
		{
			if (effect.trigger >= source.triggers.size() || effect.action > uint32_t(ScriptEffect::TriggerAction::SetNotFired)) break;
			constexpr std::array kinds{Kind::TurnOn, Kind::TurnOff, Kind::SetFired, Kind::SetNotFired};
			result.kind = kinds[effect.action];
			result.trigger = effect.trigger;
			break;
		}
		case ScriptEffect::Type::Media: break;
		case ScriptEffect::Type::Game: set_game_effect(result, effect); break;
		case ScriptEffect::Type::Computer:
			if (ScriptEffect::ComputerAction(effect.action) == ScriptEffect::ComputerAction::Toggle && effect.toggle == 0)
			{
				result.kind = Kind::SetActive;
				result.value = effect.is_on ? 1 : 0;
				break;
			}
			if (ScriptEffect::ComputerAction(effect.action) != ScriptEffect::ComputerAction::MilitaryGroup || (!effect.military_area && !effect.military_target)) break;
			result.kind = Kind::Assault;
			result.area = effect.military_area;
			result.target = effect.military_target;
			result.subject.reset();
			break;
		}
		return result;
	}

	void set_object_effect(Script::Effect& result, const ScriptEffect& effect) const
	{
		using Action = ScriptEffect::ObjectAction;
		switch (Action(effect.action))
		{
		case Action::Create:
			result.kind = Kind::Create;
			result.area = effect.area;
			break;
		case Action::Freeze: result.kind = Kind::Freeze; break;
		case Action::Unfreeze: result.kind = Kind::Unfreeze; break;
		case Action::Kill: result.kind = Kind::Kill; break;
		case Action::Remove: result.kind = Kind::Remove; break;
		case Action::GoToObject:
		case Action::GoToArea:
		{
			result.kind = Kind::Go;
			if (Action(effect.action) == Action::GoToObject) result.target = effect.target;
			else result.area = effect.area;
			constexpr std::array modes{Script::GoMode::Normal, Script::GoMode::Patrol, Script::GoMode::Attack, Script::GoMode::Board, Script::GoMode::Unload, Script::GoMode::Board};
			result.mode = uint32_t(effect.mode) < modes.size() ? modes[std::size_t(effect.mode)] : Script::GoMode::Normal;
			break;
		}
		case Action::SetStance: set_stance(result, effect.stance); break;
		case Action::SetAttribute:
			result.kind = Kind::SetUnitValue;
			result.unit_value = to_unit_value(formats::ScriptUnitAttribute(effect.attribute));
			break;
		case Action::SetOwner:
			result.kind = Kind::SetOwner;
			result.other_player = to_player(effect.new_owner, player_count);
			break;
		case Action::SetName: break;
		case Action::Face:
			// a direction in degrees is only for the view
			if (!effect.target && !effect.area) break;
			result.kind = Kind::Face;
			result.target = effect.target;
			result.area = effect.area;
			break;
		case Action::SetClassAttribute: set_class_effect(result, effect); break;
		}
	}

	static void set_stance(Script::Effect& result, uint32_t stance)
	{
		result.kind = Kind::SetStance;
		switch (stance)
		{
		case 1: result.kind = Kind::Stop; break;
		case 2: result.kind = Kind::Lock; break;
		case 3: result.kind = Kind::Unlock; break;
		// they flee
		case 5: result.stance = sim::Stance::Peaceful; break;
		case 6: result.stance = sim::Stance::Hold; break;
		case 7:
		case 9: result.stance = sim::Stance::Guard; break;
		default: result.stance = sim::Stance::Aggressive; break;
		}
	}

	static void set_class_effect(Script::Effect& result, const ScriptEffect& effect)
	{
		// what the game shows as speed is ten times as much
		constexpr int64_t speed_per_cell = 10;
		result.kind = Kind::ImproveType;
		result.distance = sim::Fixed::from_int(effect.value);
		switch (effect.attribute)
		{
		case 27: result.stat = sim::Stat::Damage; break;
		case 33: result.stat = sim::Stat::HitPoints; break;
		case 36: result.stat = sim::Stat::Range; break;
		case 37: result.is_sight = true; break;
		case 38:
			result.stat = sim::Stat::Speed;
			result.distance = sim::Fixed::from_ratio(effect.value, speed_per_cell * sim::ticks_per_second);
			break;
		default: result.kind = Kind::Show; break;
		}
	}

	void set_player_effect(Script::Effect& result, const ScriptEffect& effect) const
	{
		using Action = ScriptEffect::PlayerAction;
		result.subject.reset();
		switch (Action(effect.action))
		{
		case Action::Victory: result.kind = Kind::Win; break;
		case Action::Defeat: result.kind = Kind::Lose; break;
		case Action::Diplomacy:
			result.kind = effect.are_enemies ? Kind::SetEnemies : Kind::SetAllies;
			result.other_player = to_player(effect.other_player, player_count);
			break;
		case Action::SetAttribute:
		{
			const std::optional<PlayerValue> value = to_player_value(effect.resource);
			if (!value) break;
			result.kind = Kind::SetPlayerValue;
			result.player_value = value->value;
			result.value_index = value->index;
			result.operation = to_operation(effect.resource_operation);
			result.value = effect.resource_amount;
			break;
		}
		case Action::SetTech:
		{
			for (std::size_t i = 0; i < rules.techs.size(); i++)
			{
				// who can have a settlement can make a town of it
				const bool is_town = effect.is_given && uint32_t(effect.tech) == settlement_tech && rules.techs[i]->id == town_center_tech;
				if (rules.techs[i]->id == uint32_t(effect.tech) || is_town) result.techs.push_back(uint32_t(i));
			}
			for (std::size_t i = 0; i < rules.powers.size(); i++)
			{
				if (rules.powers[i]->id == uint32_t(effect.tech)) result.powers.push_back(uint32_t(i));
			}
			if (!result.techs.empty() || !result.powers.empty()) result.kind = effect.is_given ? Kind::AllowTech : Kind::ForbidTech;
			break;
		}
		default: break;
		}
	}

	static void set_game_effect(Script::Effect& result, const ScriptEffect& effect)
	{
		using Action = ScriptEffect::GameAction;
		result.subject.reset();
		switch (Action(effect.action))
		{
		case Action::SetHour:
			result.kind = Kind::SetHour;
			result.value = effect.hour;
			break;
		case Action::SetDayLength:
			result.kind = Kind::SetDayLength;
			// 1 is not a day either
			result.value = effect.day_seconds > 1 ? effect.day_seconds : 0;
			break;
		case Action::Calamity:
		{
			// earthquakes, storms and volcanoes, then diseases; the others don't hurt anybody
			const uint32_t calamity = effect.graphic.value_or(0);
			const uint32_t harm = calamity == 3 || calamity == 4 || calamity == 9 ? 40 : calamity == 7 || calamity == 8 ? 30 : 0;
			if (harm == 0) break;
			result.kind = Kind::Harm;
			result.subject = effect.place_object;
			result.area = effect.place_area;
			result.value = harm;
			break;
		}
		default: break;
		}
	}
};

} // namespace

std::vector<sim::Setup::Player> make_mission_players(const formats::Scenario& scenario, const GameRules& rules)
{
	// those that own anything or that the script is about
	std::size_t count = 2;
	for (const formats::MapObject& object : scenario.objects) count = std::max(count, std::size_t(object.owner) + 1);
	const auto visit = [&](ScriptPlayer player)
	{
		if (uint32_t(player) >= first_player) count = std::max(count, std::size_t(uint32_t(player) - first_player) + 2);
	};
	for (const formats::ScriptSelector& selector : scenario.script->selectors) visit(selector.owner);
	count = std::min(count, scenario.players.size());

	std::vector<sim::Setup::Player> players(count);
	for (std::size_t i = 1; i < count; i++)
	{
		const formats::ScenarioPlayer& source = scenario.players[i];
		sim::Setup::Player& player = players[i];
		player.team = uint32_t(i);
		player.resources = {source.food, source.wood, source.stone, source.gold, source.iron};
		for (uint32_t& amount : player.resources) amount = std::min(amount, sim::max_resources);
		player.enemies.assign(source.enemies.begin(), source.enemies.begin() + std::ptrdiff_t(std::min(count, source.enemies.size())));
		// what isn't listed is as usual, but these are only there if a script allows them
		for (std::size_t tech = 0; tech < rules.techs.size(); tech++)
		{
			if (rules.is_only_for_missions(uint32_t(tech))) player.forbidden_techs.insert(uint32_t(tech));
		}
		player.epoch = 0;
		for (const formats::ScenarioPlayer::Tech& tech : source.techs)
		{
			if (tech.is_done && !tech.is_forbidden)
			{
				if (const std::optional<uint32_t> epoch = rules.find_epoch(uint32_t(tech.number))) player.epoch = std::max(player.epoch, *epoch);
			}
			for (std::size_t j = 0; j < rules.powers.size(); j++)
			{
				if (rules.powers[j]->id == uint32_t(tech.number) && tech.is_forbidden) player.forbidden_powers.insert(uint32_t(j));
			}
			for (std::size_t j = 0; j < rules.techs.size(); j++)
			{
				if (rules.techs[j]->id != uint32_t(tech.number)) continue;
				if (tech.is_forbidden)
				{
					player.forbidden_techs.insert(uint32_t(j));
					continue;
				}
				player.forbidden_techs.erase(uint32_t(j));
				if (tech.is_done) player.done_techs.push_back(uint32_t(j));
			}
		}
		const auto find = [&](uint32_t number) { return uint32_t(std::ranges::find(rules.techs, number, [](const formats::TechEntry* entry) { return entry->id; }) - rules.techs.begin()); };
		if (find(settlement_tech) < rules.techs.size() && !player.forbidden_techs.contains(find(settlement_tech))) player.forbidden_techs.erase(find(town_center_tech));
	}
	return players;
}

sim::Script make_script(const formats::Scenario& scenario, const GameData& data, const GameRules& rules, std::size_t player_count)
{
	return ScriptMaker(scenario, data, rules, player_count).run();
}
} // namespace app
