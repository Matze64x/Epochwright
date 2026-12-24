#include "sim/script.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

#include "sim/world.hpp"

namespace sim
{
namespace
{
// how often the conditions of a trigger are looked at
constexpr uint64_t ticks_between_checks = ticks_per_second / 2;
// before a looping trigger fires again
constexpr uint64_t min_loop_ticks = ticks_per_second;
constexpr Fixed near_distance = Fixed::from_int(5);
// of a patrol to its goal
constexpr Fixed patrol_reach = Fixed::from_int(3);
constexpr uint32_t hours_per_day = 24;
constexpr uint32_t max_amount = 100'000'000;
// when a script takes a farm as done
constexpr uint32_t farm_amount = 250;

bool passes(Script::Test test, bool result)
{
	return test == Script::Test::None || (test == Script::Test::Yes) == result;
}

bool compare(uint32_t a, Script::Comparison comparison, uint32_t b)
{
	switch (comparison)
	{
	case Script::Comparison::Less: return a < b;
	case Script::Comparison::LessOrEqual: return a <= b;
	case Script::Comparison::Equal: return a == b;
	case Script::Comparison::GreaterOrEqual: return a >= b;
	case Script::Comparison::Greater: return a > b;
	}
	return false;
}

uint32_t change(uint32_t value, Script::Operation operation, uint32_t amount)
{
	switch (operation)
	{
	case Script::Operation::Set: return amount;
	case Script::Operation::Add: return uint32_t(std::min<uint64_t>(uint64_t(value) + amount, max_amount));
	case Script::Operation::Subtract: return value - std::min(value, amount);
	}
	return value;
}

// all of it for what has none
uint32_t get_percentage(uint64_t part, uint64_t whole)
{
	return whole == 0 ? 100 : uint32_t(part * 100 / whole);
}

void check_index(uint32_t index, std::size_t count)
{
	if (index >= count) throw std::invalid_argument("The script refers to something that it doesn't have");
}
} // namespace

void World::start_script()
{
	for (Script::Selector& selector : script->selectors)
	{
		for (const std::optional<uint32_t>& other : {selector.close_to, selector.parent})
		{
			if (other) check_index(*other, script->selectors.size());
		}
		if (selector.area) check_index(*selector.area, script->areas.size());
		if (selector.types) std::ranges::sort(*selector.types);
		if (selector.entities) std::ranges::sort(*selector.entities);
	}
	for (const Script::Condition& condition : script->conditions)
	{
		if (condition.kind == Script::Condition::Kind::Exists) check_index(condition.selector, script->selectors.size());
		if (condition.kind == Script::Condition::Kind::HasFired || condition.kind == Script::Condition::Kind::IsOn) check_index(condition.trigger, script->triggers.size());
		if (condition.kind == Script::Condition::Kind::HasTech) check_index(condition.tech, rules.techs.size());
		check_index(condition.player, players.size());
		check_index(condition.other_player, players.size());
	}
	for (const Script::Effect& effect : script->effects)
	{
		for (const std::optional<uint32_t>& selector : {effect.subject, effect.target})
		{
			if (selector) check_index(*selector, script->selectors.size());
		}
		if (effect.area) check_index(*effect.area, script->areas.size());
		check_index(effect.other_player, players.size());
		switch (effect.kind)
		{
		case Script::Effect::Kind::TurnOn:
		case Script::Effect::Kind::TurnOff:
		case Script::Effect::Kind::SetFired:
		case Script::Effect::Kind::SetNotFired: check_index(effect.trigger, script->triggers.size()); break;
		case Script::Effect::Kind::AllowTech:
		case Script::Effect::Kind::ForbidTech:
			for (const uint32_t tech : effect.techs) check_index(tech, rules.techs.size());
			for (const uint32_t power : effect.powers) check_index(power, rules.powers.size());
			break;
		default: break;
		}
	}
	script_state.players.resize(players.size());
	for (std::size_t i = 0; i < players.size(); i++) script_state.players[i].is_active = (script->active_players >> i & 1) != 0;
	for (const Script::Trigger& trigger : script->triggers)
	{
		for (const Script::Trigger::Condition& condition : trigger.conditions) check_index(condition.condition, script->conditions.size());
		for (const Script::Trigger::Effect& effect : trigger.effects) check_index(effect.effect, script->effects.size());
		script_state.triggers.push_back({.is_on = trigger.is_on, .has_fired = false, .met_since = std::nullopt});
	}
}

uint32_t World::get_hour() const
{
	if (script_state.day_ticks == 0) return script_state.hour;
	return uint32_t((script_state.hour + (tick_count - script_state.hour_tick) * hours_per_day / script_state.day_ticks) % hours_per_day);
}

bool World::is_in_area(const Script::Area& area, Vec2 position) const
{
	if (!area.ground) return position.x >= area.first.x && position.y >= area.first.y && position.x < area.last.x && position.y < area.last.y;
	const std::optional<CellIndex> ground = grid.find_cell(*area.ground);
	const std::optional<CellIndex> cell = grid.find_cell(position);
	if (!ground || !cell || grid.get_terrain(*ground) != grid.get_terrain(*cell)) return false;
	const std::optional<CellIndex> free_ground = grid.find_closest_of_kind(*area.ground, grid.get_terrain(*ground));
	const std::optional<CellIndex> free_cell = grid.find_closest_of_kind(position, grid.get_terrain(*cell));
	return free_ground && free_cell && grid.get_area(*free_ground) == grid.get_area(*free_cell);
}

Vec2 World::get_middle(const Script::Area& area) const
{
	if (area.ground) return *area.ground;
	return (area.first + area.last) * Fixed::from_ratio(1, 2);
}

uint32_t World::get_unit_value(EntityId id, Script::UnitValue value) const
{
	const Entity& entity = entities[id];
	const EntityType& type = get_type(entity);
	switch (value)
	{
	case Script::UnitValue::HitPoints: return entity.hit_points == 0 ? 0 : std::max(get_percentage(entity.hit_points, type.hit_points), 1u);
	case Script::UnitValue::Resources: return type.is_building ? farm_amount - std::min(entity.gathered_amount, farm_amount) : entity.resource_left;
	case Script::UnitValue::Carried: return entity.carried_amount;
	case Script::UnitValue::FlightTime: return uint32_t(entity.flight_ticks_left / ticks_per_second);
	case Script::UnitValue::Passengers:
	{
		const auto residents = script->residents.find(entity.type);
		return uint32_t(entity.passengers.size()) + (residents == script->residents.end() || entity.ticks_to_build > 0 ? 0 : residents->second);
	}
	case Script::UnitValue::Size: return entity.size_percentage;
	case Script::UnitValue::Power:
		if (const uint32_t max_energy = get_type(entity).max_energy; max_energy > 0) return entity.energy / (max_energy * (energy_unit / 100));
		return entity.ability_ticks == 0 ? 100 : 0;
	case Script::UnitValue::IsComplete: return entity.ticks_to_build == 0 ? 1 : 0;
	case Script::UnitValue::Damage: return type.damage;
	case Script::UnitValue::Altitude: return type.is_plane ? uint32_t((entity.altitude * Fixed::from_int(100)).floor()) : type.medium == Medium::Air ? 100 : 0;
	case Script::UnitValue::Sight: return uint32_t(type.sight_range.floor());
	// how fast it is in the original doesn't matter, only whether it can move
	case Script::UnitValue::Speed: return type.speed > Fixed() ? 10 : 0;
	default: break;
	}
	if (value >= Script::UnitValue::Improvement)
	{
		const std::size_t stat = std::size_t(value) - std::size_t(Script::UnitValue::Improvement);
		const auto levels = players[entity.player].improvement_levels.find(entity.type);
		return stat < stat_count && levels != players[entity.player].improvement_levels.end() ? levels->second[stat] : 0;
	}
	const std::size_t variable = std::size_t(value) - std::size_t(Script::UnitValue::Variable);
	const auto found = script_state.variables.find(id);
	return variable < unit_variable_count && found != script_state.variables.end() ? found->second[variable] : 0;
}

bool World::matches(const Script::Selector& selector, EntityId id) const
{
	const Entity& entity = entities[id];
	const bool wants_dead = selector.activity_test == Script::Test::Yes && selector.activity == Script::Activity::Dead;
	if (wants_dead ? entity.is_alive || !selector.entities : !entity.is_alive) return false;
	if (selector.entities)
	{
		if (!std::ranges::binary_search(*selector.entities, id)) return false;
	}
	else
	{
		if ((selector.players >> entity.player & 1) == 0) return false;
		if (selector.types && !std::ranges::binary_search(*selector.types, entity.type)) return false;
	}
	if (selector.parent && !matches(script->selectors[*selector.parent], id)) return false;
	if (wants_dead) return true;
	// passengers are where their transport is
	const EntityId outer = entity.carrier.value_or(id);
	if (selector.area_test != Script::Test::None && selector.area && !passes(selector.area_test, is_in_area(script->areas[*selector.area], entities[outer].position))) return false;
	if (selector.value_test != Script::Test::None && selector.value != Script::UnitValue::Unknown)
	{
		const uint32_t value = get_unit_value(id, selector.value);
		if (!passes(selector.value_test, value >= selector.min_value && value <= selector.max_value)) return false;
	}
	if (selector.activity_test != Script::Test::None && selector.activity != Script::Activity::Any)
	{
		bool is_active = false;
		switch (selector.activity)
		{
		case Script::Activity::Any: is_active = true; break;
		case Script::Activity::Idle: is_active = entity.order == Order::Idle; break;
		case Script::Activity::Attacking: is_active = entity.order == Order::Attack || entity.aim.has_value(); break;
		case Script::Activity::Working: is_active = entity.order == Order::Gather || entity.order == Order::Build; break;
		case Script::Activity::Flying: is_active = get_type(entity).medium == Medium::Air && !entity.carrier; break;
		case Script::Activity::Dead: break;
		}
		if (!passes(selector.activity_test, is_active)) return false;
	}
	if (selector.selection_test != Script::Test::None)
	{
		const bool is_selected = std::ranges::any_of(script_state.players, [&](const ScriptState::Player& player) { return std::ranges::contains(player.selection, id); });
		if (!passes(selector.selection_test, is_selected)) return false;
	}
	if (selector.visibility_test != Script::Test::None && !passes(selector.visibility_test, selector.visible_by < players.size() && is_seen_by_team(selector.visible_by, entities[outer]))) return false;
	if (selector.closeness_test != Script::Test::None && selector.close_to)
	{
		const std::vector<EntityId> others = find_selected(*selector.close_to);
		const bool is_close = std::ranges::any_of(others, [&](EntityId other_id)
		{
			if (other_id == id) return false;
			const Entity& other = entities[entities[other_id].carrier.value_or(other_id)];
			const EntityType& other_type = get_type(other);
			const Fixed reach = selector.closeness == Script::Closeness::InSight ? other_type.sight_range : selector.closeness == Script::Closeness::InRange ? std::max(other_type.attack_range, near_distance) : near_distance;
			return get_distance(entities[outer], other) <= reach;
		});
		if (!passes(selector.closeness_test, is_close)) return false;
	}
	return true;
}

std::vector<EntityId> World::find_selected(uint32_t index) const
{
	const Script::Selector& selector = script->selectors[index];
	std::vector<EntityId> found;
	const auto visit = [&](EntityId id)
	{
		if (matches(selector, id)) found.push_back(id);
	};
	if (selector.entities)
	{
		for (const EntityId id : *selector.entities)
		{
			if (id < entities.size()) visit(id);
		}
		return found;
	}
	for (EntityId id = 0; id < entities.size(); id++) visit(id);
	return found;
}

uint32_t World::get_player_value(PlayerId player, Script::PlayerValue value, uint32_t index) const
{
	const auto count = [&](const auto& condition)
	{
		uint32_t number = 0;
		for (const EntityId id : movable_entities)
		{
			const auto visit = [&](EntityId unit)
			{
				if (entities[unit].is_alive && entities[unit].player == player && condition(get_type(entities[unit]))) number++;
			};
			visit(id);
			std::ranges::for_each(entities[id].passengers, visit);
		}
		return number;
	};
	const Resources& resources = players[player].resources;
	switch (value)
	{
	case Script::PlayerValue::Resource: return index < first_resource_count ? resources[index] : 0;
	case Script::PlayerValue::EveryResource: return std::ranges::min(std::span(resources).first(rules.resource_count));
	case Script::PlayerValue::AnyResource: return std::ranges::max(std::span(resources).first(rules.resource_count));
	case Script::PlayerValue::Population: return players[player].population;
	case Script::PlayerValue::MaxPopulation: return get_max_population(player);
	case Script::PlayerValue::Units: return count([](const EntityType&) { return true; });
	case Script::PlayerValue::Soldiers: return count([](const EntityType& type) { return type.damage > 0 && !type.is_worker; });
	case Script::PlayerValue::Workers: return count([](const EntityType& type) { return type.is_worker; });
	case Script::PlayerValue::Tribute: return index < first_resource_count ? script_state.players[player].tribute[index] : 0;
	case Script::PlayerValue::Variable: return index < player_variable_count ? script_state.players[player].variables[index] : 0;
	}
	return 0;
}

bool World::is_met(const Script::Condition& condition) const
{
	const Player& player = players[condition.player];
	switch (condition.kind)
	{
	case Script::Condition::Kind::Unknown: return false;
	case Script::Condition::Kind::Exists:
	{
		const Script::Selector& selector = script->selectors[condition.selector];
		const std::size_t count = find_selected(condition.selector).size();
		// the maximum of those that only ask for some is as low as the minimum
		return count >= std::max(selector.min_count, 1u);
	}
	case Script::Condition::Kind::PlayerValue:
	{
		const uint32_t amount = condition.other_value ? get_player_value(condition.player, *condition.other_value, condition.other_value_index) : condition.amount;
		return compare(get_player_value(condition.player, condition.value, condition.value_index), condition.comparison, amount);
	}
	case Script::Condition::Kind::HasEpoch: return player.epoch >= condition.amount;
	case Script::Condition::Kind::HasTech:
	{
		const Tech& tech = rules.techs[condition.tech];
		if (tech.research) return player.research.contains(*tech.research);
		if (!tech.upgrades.empty()) return std::ranges::all_of(tech.upgrades, [&](const Upgrade& upgrade) { return player.upgraded_types.contains(upgrade.old_type); });
		return !tech.producers.empty() && is_available(condition.player, condition.tech, tech.producers[0]);
	}
	case Script::Condition::Kind::HasFired: return script_state.triggers[condition.trigger].has_fired;
	case Script::Condition::Kind::IsOn: return script_state.triggers[condition.trigger].is_on;
	case Script::Condition::Kind::AreEnemies: return are_enemies(condition.player, condition.other_player);
	case Script::Condition::Kind::AreAllies: return !are_enemies(condition.player, condition.other_player);
	case Script::Condition::Kind::Time: return tick_count >= uint64_t(condition.first_second) * ticks_per_second && tick_count <= uint64_t(condition.last_second) * ticks_per_second + ticks_between_checks;
	case Script::Condition::Kind::Hour: return get_hour() >= condition.amount;
	}
	return false;
}

bool World::is_met(const Script::Trigger& trigger) const
{
	bool result = true;
	for (std::size_t i = 0; i < trigger.conditions.size(); i++)
	{
		const Script::Trigger::Condition& condition = trigger.conditions[i];
		const bool is_and = i == 0 || condition.previous == Script::Trigger::Operator::And;
		// it wouldn't change anything
		if (i > 0 && result != is_and) continue;
		result = is_met(script->conditions[condition.condition]) != condition.is_negated;
	}
	return result;
}

void World::update_script()
{
	for (std::size_t i = 0; i < script->triggers.size(); i++)
	{
		const Script::Trigger& trigger = script->triggers[i];
		ScriptState::Trigger& state = script_state.triggers[i];
		if (!state.is_on)
		{
			state.met_since.reset();
			continue;
		}
		if ((tick_count + i) % ticks_between_checks != 0 || tick_count < state.busy_until) continue;
		if (!is_met(trigger))
		{
			state.met_since.reset();
			continue;
		}
		if (!state.met_since) state.met_since = tick_count;
		if (tick_count - *state.met_since < trigger.ticks) continue;
		state.met_since.reset();
		state.has_fired = true;
		if (!trigger.is_looping) state.is_on = false;
		uint64_t end = tick_count + min_loop_ticks;
		for (const Script::Trigger::Effect& effect : trigger.effects)
		{
			const uint64_t tick = tick_count + effect.delay_ticks;
			end = std::max(end, tick);
			const auto place = std::ranges::upper_bound(script_state.pending, tick, {}, &ScriptState::PendingEffect::tick);
			script_state.pending.insert(place, {.tick = tick, .effect = effect.effect});
		}
		state.busy_until = end;
	}
	std::size_t count = 0;
	while (count < script_state.pending.size() && script_state.pending[count].tick <= tick_count) count++;
	const std::vector<ScriptState::PendingEffect> due(script_state.pending.begin(), script_state.pending.begin() + std::ptrdiff_t(count));
	script_state.pending.erase(script_state.pending.begin(), script_state.pending.begin() + std::ptrdiff_t(count));
	for (const ScriptState::PendingEffect& effect : due) apply(effect.effect);
	update_patrols();
	// what was killed or removed
	if (!due.empty()) remove_dead();
}

std::optional<Vec2> World::find_place(std::optional<uint32_t> area, std::optional<uint32_t> selector) const
{
	if (selector)
	{
		const std::vector<EntityId> found = find_selected(*selector);
		if (!found.empty()) return entities[entities[found[0]].carrier.value_or(found[0])].position;
	}
	if (area) return get_middle(script->areas[*area]);
	return std::nullopt;
}

void World::create(const Script::Effect& effect)
{
	if (!effect.subject) return;
	// where it comes from may be another selector
	const Script::Selector& selector = script->selectors[*effect.subject];
	const Script::Selector* kind = &selector;
	for (std::size_t i = 0; !kind->types && kind->parent && i < script->selectors.size(); i++) kind = &script->selectors[*kind->parent];
	if (!kind->types || kind->types->empty()) return;
	const uint32_t type_index = kind->types->front();
	const EntityType& type = rules.types[type_index];
	const uint32_t owners = kind->players;
	PlayerId owner = 0;
	while (owner < players.size() && (owners >> owner & 1) == 0) owner++;
	if (owner == players.size()) return;

	const std::optional<uint32_t> area = effect.area ? effect.area : selector.area_test == Script::Test::Yes ? selector.area : std::nullopt;
	const std::optional<Vec2> middle = find_place(area, selector.closeness_test == Script::Test::Yes ? selector.close_to : std::nullopt);
	if (!middle) return;
	constexpr uint32_t max_created = 100;
	const uint32_t least = std::max(selector.min_count, 1u);
	// a number in between, which is another one each time
	const uint32_t range = selector.max_count > least ? selector.max_count - least + 1 : 1;
	const uint32_t count = std::min(least + uint32_t((tick_count * 7 + *effect.subject) % range), max_created);
	// in a square around the middle
	uint32_t side = 1;
	while (side * side < count) side++;
	for (uint32_t i = 0; i < count; i++)
	{
		const Fixed offset = Fixed::from_ratio(int64_t(side) - 1, 2);
		const Fixed largest = Fixed::from_int(grid.get_size()) - Fixed::from_raw(1);
		Vec2 position = *middle + Vec2{Fixed::from_int(i % side) - offset, Fixed::from_int(i / side) - offset};
		position = {std::clamp(position.x, Fixed(), largest), std::clamp(position.y, Fixed(), largest)};
		if (type.is_building)
		{
			position = align_building(type, position);
			if (type.is_gate)
			{
				if (can_build_gate(owner, type, position, 0)) add_gate(type_index, owner, position, 0);
				continue;
			}
			if (!grid.find_cell(position) || !can_build_at(type, position)) continue;
		}
		else if (type.medium != Medium::Air && type.speed > Fixed())
		{
			const std::optional<CellIndex> cell = grid.find_closest_of_kind(position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
			if (!cell) return;
			position = grid.get_center(*cell);
		}
		add_entity(type_index, owner, position, get_building_facing(0));
	}
}

void World::send(const Script::Effect& effect, std::span<const EntityId> subjects)
{
	const std::optional<Vec2> place = find_place(effect.area, effect.target);
	if (!place) return;
	std::vector<EntityId> targets;
	if (effect.target) targets = find_selected(*effect.target);
	std::map<PlayerId, std::vector<EntityId>> groups;
	for (const EntityId id : subjects)
	{
		script_state.patrols.erase(id);
		// animals go where they want
		if (entities[id].player == 0 || get_type(entities[id]).speed == Fixed()) continue;
		groups[entities[id].player].push_back(id);
		if (effect.mode == Script::GoMode::Patrol) script_state.patrols[id] = {.first = entities[id].position, .second = *place};
	}
	for (const auto& [player, group] : groups)
	{
		if (effect.mode == Script::GoMode::Unload)
		{
			execute(UnloadCommand{.player = player, .entities = group, .target = *place});
			continue;
		}
		const bool attacks = effect.mode == Script::GoMode::Attack || effect.mode == Script::GoMode::Patrol;
		execute(MoveCommand{.player = player, .entities = group, .target = *place, .attacks = attacks});
		if (targets.empty() || effect.mode == Script::GoMode::Patrol) continue;
		// whatever makes sense with it, such as working there or attacking it; they go there in any case
		if (effect.mode == Script::GoMode::Board && !std::ranges::any_of(targets, [&](EntityId id) { return get_type(entities[id]).capacity > 0; }))
		{
			// those that are to be loaded go to the transport
			for (const EntityId transport : group)
			{
				if (get_type(entities[transport]).capacity > 0) execute(InteractCommand{.player = player, .entities = targets, .target = transport});
			}
			continue;
		}
		execute(InteractCommand{.player = player, .entities = group, .target = targets[0]});
	}
}

void World::assault(const Script::Effect& effect)
{
	const std::optional<Vec2> place = find_place(effect.area, effect.target);
	if (!place) return;
	for (PlayerId player = 1; player < players.size(); player++)
	{
		if ((effect.players >> player & 1) == 0) continue;
		std::vector<EntityId> soldiers;
		for (const EntityId id : movable_entities)
		{
			const EntityType& type = get_type(entities[id]);
			if (entities[id].player == player && entities[id].order == Order::Idle && type.damage > 0 && !type.is_worker && !type.is_plane && !script_state.patrols.contains(id)) soldiers.push_back(id);
		}
		execute(MoveCommand{.player = player, .entities = soldiers, .target = *place, .attacks = true});
	}
}

void World::update_patrols()
{
	if (tick_count % ticks_between_checks != 0) return;
	std::erase_if(script_state.patrols, [&](const auto& patrol) { return !entities[patrol.first].is_alive; });
	for (auto& [id, patrol] : script_state.patrols)
	{
		if (entities[id].order != Order::Idle || !entities[id].is_on_map()) continue;
		const Vec2 goal = patrol.goes_to_second ? patrol.second : patrol.first;
		if (get_length(entities[id].position - goal) <= patrol_reach) patrol.goes_to_second = !patrol.goes_to_second;
		execute(MoveCommand{.player = entities[id].player, .entities = {id}, .target = patrol.goes_to_second ? patrol.second : patrol.first, .attacks = true});
	}
}

void World::set_unit_value(const Script::Effect& effect, EntityId id)
{
	Entity& entity = entities[id];
	const EntityType& type = get_type(entity);
	const auto change_part = [&](uint32_t value, uint32_t whole)
	{
		return change(value, effect.operation, effect.is_percentage ? uint32_t(uint64_t(whole) * effect.value / 100) : effect.value);
	};
	switch (effect.unit_value)
	{
	case Script::UnitValue::HitPoints:
		if (type.hit_points == 0) return;
		entity.hit_points = std::min(change_part(entity.hit_points, type.hit_points), type.hit_points);
		if (entity.hit_points == 0) remove_entity(id);
		return;
	case Script::UnitValue::Resources:
		if (!type.resource) return;
		entity.resource_left = change_part(entity.resource_left, entity.resource_left);
		if (type.resource_amount > 0 && entity.resource_left == 0) remove_entity(id);
		return;
	case Script::UnitValue::FlightTime:
	{
		const uint32_t seconds = uint32_t(type.flight_ticks / ticks_per_second);
		entity.flight_ticks_left = uint32_t(std::min<uint64_t>(uint64_t(change_part(uint32_t(entity.flight_ticks_left / ticks_per_second), seconds)) * ticks_per_second, type.flight_ticks));
		return;
	}
	case Script::UnitValue::Size: entity.size_percentage = change_part(entity.size_percentage, entity.size_percentage == 0 ? 100 : entity.size_percentage); return;
	case Script::UnitValue::Power:
		if (effect.value > 0) entity.ability_ticks = 0;
		entity.energy = std::min(change_part(entity.energy, type.max_energy * energy_unit), type.max_energy * energy_unit);
		return;
	default: break;
	}
	const std::size_t variable = std::size_t(effect.unit_value) - std::size_t(Script::UnitValue::Variable);
	if (effect.unit_value < Script::UnitValue::Variable || variable >= unit_variable_count) return;
	uint32_t& value = script_state.variables[id][variable];
	value = change(value, effect.operation, effect.value);
}

void World::set_player_value(const Script::Effect& effect, PlayerId player)
{
	switch (effect.player_value)
	{
	case Script::PlayerValue::Resource:
	case Script::PlayerValue::EveryResource:
		for (std::size_t i = 0; i < rules.resource_count; i++)
		{
			if (effect.player_value == Script::PlayerValue::Resource && i != effect.value_index) continue;
			uint32_t& amount = players[player].resources[i];
			amount = std::min(change(amount, effect.operation, effect.value), max_resources);
		}
		break;
	case Script::PlayerValue::Variable:
	{
		if (effect.value_index >= player_variable_count) return;
		uint32_t& variable = script_state.players[player].variables[effect.value_index];
		variable = change(variable, effect.operation, effect.value);
		break;
	}
	case Script::PlayerValue::Tribute:
		if (effect.value_index < first_resource_count) script_state.players[player].tribute[effect.value_index] = effect.value;
		break;
	default: break;
	}
}

void World::improve_types(const Script::Effect& effect, std::span<const EntityId> subjects)
{
	std::set<std::pair<PlayerId, uint32_t>> types;
	for (const EntityId id : subjects) types.emplace(entities[id].player, entities[id].type);
	const bool is_less = effect.operation == Script::Operation::Subtract;
	for (const auto& [player, index] : types)
	{
		const EntityType& type = get_type(player, index);
		Player::Change& change = players[player].changes[index];
		const auto get_amount = [&](uint32_t value) { return (effect.is_percentage ? int64_t(value) * effect.value / 100 : int64_t(effect.value)) * (is_less ? -1 : 1); };
		const auto get_distance = [&](Fixed value) { return (effect.is_percentage ? value * Fixed::from_ratio(effect.value, 100) : effect.distance) * Fixed::from_int(is_less ? -1 : 1); };
		if (effect.is_sight) change.sight_range += get_distance(type.sight_range);
		else if (effect.stat == Stat::HitPoints) change.hit_points += get_amount(type.hit_points);
		else if (effect.stat == Stat::Damage) change.damage += get_amount(type.damage);
		else if (effect.stat == Stat::Speed) change.speed += get_distance(type.speed);
		else if (effect.stat == Stat::Range) change.attack_range += get_distance(type.attack_range);
		improve_type(player, index);
	}
}

void World::change_owner(EntityId id, PlayerId player)
{
	Entity& entity = entities[id];
	if (entity.player == player) return;
	if (mission) mission->count_conversion(player, entity);
	const uint32_t population = get_type(entity).population;
	players[entity.player].population -= population;
	// what it was working on is paid back
	for (const uint32_t tech : entity.queue)
	{
		const Resources costs = get_costs(entity.player, rules.techs[tech]);
		for (std::size_t i = 0; i < resource_count; i++) players[entity.player].resources[i] += costs[i];
	}
	entity.queue.clear();
	entity.queue_ticks = 0;
	entity.rally_point.reset();
	entity.player = player;
	players[player].population += population;
	entity.hit_points = std::min(entity.hit_points, get_type(entity).hit_points);
	entity.carried_resource.reset();
	entity.carried_amount = 0;
	entity.rally_target.reset();
	forget_orders(entity);
	set_order(entity, Order::Idle);
	const std::vector<EntityId> passengers = entity.passengers;
	for (const EntityId passenger : passengers) change_owner(passenger, player);
}

void World::apply(uint32_t index)
{
	const Script::Effect& effect = script->effects[index];
	using Kind = Script::Effect::Kind;
	std::vector<EntityId> subjects;
	if (effect.subject && effect.kind != Kind::Create)
	{
		subjects = find_selected(*effect.subject);
		// so many at most
		const Script::Selector& selector = script->selectors[*effect.subject];
		const std::size_t count = std::max(selector.max_count, 1u);
		if (!selector.entities && subjects.size() > count) subjects.resize(count);
	}
	script_state.events.push_back({.tick = tick_count, .effect = index, .subjects = subjects});
	const auto for_players = [&](const auto& act)
	{
		for (PlayerId player = 0; player < players.size(); player++)
		{
			if (effect.players >> player & 1) act(player);
		}
	};
	const auto for_subjects = [&](const auto& act)
	{
		for (const EntityId id : subjects) act(entities[id], id);
	};
	switch (effect.kind)
	{
	case Kind::Show: break;
	case Kind::Create: create(effect); break;
	case Kind::Freeze:
		for_subjects([&](Entity& entity, EntityId)
		{
			forget_orders(entity);
			if (get_type(entity).speed > Fixed()) set_order(entity, Order::Idle);
			entity.is_frozen = true;
		});
		break;
	case Kind::Unfreeze: for_subjects([](Entity& entity, EntityId) { entity.is_frozen = false; }); break;
	case Kind::Kill:
	case Kind::Remove: for_subjects([&](Entity&, EntityId id) { remove_entity(id); }); break;
	case Kind::Go: send(effect, subjects); break;
	case Kind::SetStance: for_subjects([&](Entity& entity, EntityId) { entity.stance = effect.stance; }); break;
	case Kind::Lock:
	case Kind::Unlock:
		for_subjects([&](Entity& entity, EntityId id) { execute(LockCommand{.player = entity.player, .entities = {id}, .is_locked = effect.kind == Kind::Lock}); });
		break;
	case Kind::Stop:
		for_subjects([&](Entity& entity, EntityId id)
		{
			script_state.patrols.erase(id);
			forget_orders(entity);
			if (get_type(entity).speed > Fixed()) set_order(entity, Order::Idle);
		});
		break;
	case Kind::SetUnitValue: for_subjects([&](Entity&, EntityId id) { set_unit_value(effect, id); }); break;
	case Kind::SetOwner: for_subjects([&](Entity&, EntityId id) { change_owner(id, effect.other_player); }); break;
	case Kind::Face:
	{
		const std::optional<Vec2> place = find_place(effect.area, effect.target);
		if (!place) break;
		for_subjects([&](Entity& entity, EntityId)
		{
			const Vec2 direction = *place - entity.position;
			if (get_type(entity).speed > Fixed() && get_length(direction) > Fixed::from_ratio(1, 10)) entity.facing = normalize(direction);
		});
		break;
	}
	case Kind::ImproveType: improve_types(effect, subjects); break;
	case Kind::Win: for_players([&](PlayerId player) { script_state.players[player].has_won = true; }); break;
	case Kind::Lose:
		for_players([&](PlayerId player)
		{
			script_state.players[player].has_lost = true;
			players[player].is_defeated = true;
		});
		break;
	case Kind::SetEnemies:
	case Kind::SetAllies:
		for_players([&](PlayerId player)
		{
			std::vector<bool>& enemies = players[player].enemies;
			if (enemies.empty())
			{
				for (PlayerId other = 0; other < players.size(); other++) enemies.push_back(are_enemies(player, other));
			}
			if (effect.other_player < enemies.size()) enemies[effect.other_player] = effect.kind == Kind::SetEnemies;
		});
		break;
	case Kind::SetPlayerValue: for_players([&](PlayerId player) { set_player_value(effect, player); }); break;
	case Kind::AllowTech:
		for_players([&](PlayerId player)
		{
			for (const uint32_t tech : effect.techs)
			{
				players[player].forbidden_techs.erase(tech);
				players[player].allowed_techs.insert(tech);
			}
			for (const uint32_t power : effect.powers) players[player].forbidden_powers.erase(power);
		});
		break;
	case Kind::ForbidTech:
		for_players([&](PlayerId player)
		{
			for (const uint32_t tech : effect.techs)
			{
				players[player].forbidden_techs.insert(tech);
				players[player].allowed_techs.erase(tech);
			}
			for (const uint32_t power : effect.powers) players[player].forbidden_powers.insert(power);
		});
		break;
	case Kind::TurnOn: script_state.triggers[effect.trigger].is_on = true; break;
	case Kind::TurnOff: script_state.triggers[effect.trigger].is_on = false; break;
	case Kind::SetFired: script_state.triggers[effect.trigger].has_fired = true; break;
	case Kind::SetNotFired: script_state.triggers[effect.trigger].has_fired = false; break;
	case Kind::SetHour:
		script_state.hour = effect.value % hours_per_day;
		script_state.hour_tick = tick_count;
		break;
	case Kind::SetDayLength:
		script_state.hour = get_hour();
		script_state.hour_tick = tick_count;
		script_state.day_ticks = uint32_t(std::min(effect.value, 100'000u) * ticks_per_second);
		break;
	case Kind::Harm:
	{
		std::vector<EntityId> victims = subjects;
		if (effect.area)
		{
			for (EntityId id = 0; id < entities.size(); id++)
			{
				if (entities[id].is_on_map() && entities[id].player != 0 && is_in_area(script->areas[*effect.area], entities[id].position)) victims.push_back(id);
			}
		}
		for (const EntityId id : victims)
		{
			Entity& entity = entities[id];
			const uint32_t harm = uint32_t(uint64_t(get_type(entity).hit_points) * effect.value / 100);
			if (!entity.is_alive || harm == 0) continue;
			entity.hit_points -= std::min(entity.hit_points, harm);
			if (entity.hit_points == 0) remove_entity(id);
		}
		break;
	}
	case Kind::Assault: assault(effect); break;
	case Kind::SetActive: for_players([&](PlayerId player) { script_state.players[player].is_active = effect.value != 0; }); break;
	}
}
} // namespace sim
