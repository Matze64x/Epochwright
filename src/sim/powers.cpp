#include "sim/world.hpp"

#include <algorithm>
#include <ranges>

namespace sim
{
namespace
{
// how long a disease goes from one to another, as a multiple of how long each of them has it
constexpr uint32_t disease_rounds = 4;
// how far moving calamities look for victims
constexpr Fixed search_distance = Fixed::from_int(16);
// of what a volcano or meteor hits at once
constexpr Fixed impact_radius = Fixed::from_ratio(3, 2);
constexpr uint32_t ticks_on_fire = 5 * uint32_t(ticks_per_second);

// Always the same for the same numbers, and evenly distributed.
uint64_t mix(uint64_t a, uint64_t b)
{
	uint64_t value = a * 0x9e3779b97f4a7c15u + b + 0x632be59bd9b4e019u;
	value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9u;
	value = (value ^ (value >> 27)) * 0x94d049bb133111ebu;
	return value ^ (value >> 31);
}
} // namespace

bool World::is_in_sanctuary(PlayerId player, Vec2 position) const
{
	return std::ranges::any_of(buildings, [&](EntityId id)
	{
		const Entity& building = entities[id];
		if (!building.is_alive || building.ticks_to_build > 0 || building.player == player || (player != 0 && !are_enemies(player, building.player))) return false;
		return std::ranges::any_of(get_type(building).auras, [&](const Aura& aura) { return aura.kind == Aura::Kind::Sanctuary && get_length(position - building.position) <= aura.range; });
	});
}

bool World::is_victim(const Power& power, PlayerId player, const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	// what is under construction is one as well
	if (!entity.is_on_map() || entity.player == 0 || type.hit_points == 0 || type.is_animal || entity.warp_ticks > 0) return false;
	if (player != 0 && !are_enemies(player, entity.player)) return false;
	if (power.victims.empty()) return !type.is_building;
	return entity.type < power.victims.size() && power.victims[entity.type];
}

std::vector<EntityId> World::find_victims(const Power& power, PlayerId player, Vec2 position, Fixed radius) const
{
	std::vector<EntityId> victims;
	// the parts of a gate share their hit points
	std::vector<EntityId> known_gates;
	const auto visit = [&](EntityId id)
	{
		const Entity& entity = entities[id];
		if (!is_victim(power, player, entity)) return;
		const EntityType& type = get_type(entity);
		const Fixed extent = type.size > 0 ? Fixed::from_ratio(type.size, 2) : type.radius;
		if (get_length(entity.position - position) > radius + extent || is_in_sanctuary(player, entity.position)) return;
		if (entity.gate_group)
		{
			if (std::ranges::contains(known_gates, *entity.gate_group)) return;
			known_gates.push_back(*entity.gate_group);
		}
		victims.push_back(id);
	};
	for (const EntityId id : movable_entities) visit(id);
	for (const EntityId id : buildings) visit(id);
	return victims;
}

bool World::can_use_power(const Entity& entity, uint32_t power) const
{
	if (power >= rules.powers.size() || !entity.is_on_map() || entity.is_frozen || entity.warp_ticks > 0) return false;
	return std::ranges::contains(get_type(entity).powers, power) && entity.energy >= rules.powers[power].energy * energy_unit && !players[entity.player].forbidden_powers.contains(power);
}

bool World::can_use_power_at(PlayerId player, uint32_t power, Vec2 target) const
{
	const std::optional<CellIndex> cell = grid.find_cell(target);
	if (power >= rules.powers.size() || !cell) return false;
	const Power::Kind kind = rules.powers[power].kind;
	if (kind == Power::Kind::Teleport) return true;
	// storms only go over water, and there are no volcanoes in it
	if (kind == Power::Kind::Hurricane && grid.get_terrain(*cell) != Terrain::Water) return false;
	if (kind == Power::Kind::Volcano && grid.get_terrain(*cell) == Terrain::Water) return false;
	if (needs_building(kind)) return find_target_building(rules.powers[power], player, target).has_value();
	return !has_target(kind) || !is_in_sanctuary(player, target);
}

std::optional<EntityId> World::find_target_building(const Power& power, PlayerId player, Vec2 target) const
{
	const std::vector<EntityId> victims = find_victims(power, player, target, power.radius);
	std::optional<EntityId> best;
	for (const EntityId id : victims)
	{
		if (get_type(entities[id]).is_building && entities[id].ticks_to_build == 0 && (!best || get_length(entities[id].position - target) < get_length(entities[*best].position - target))) best = id;
	}
	return best;
}

void World::execute(const PowerCommand& command)
{
	if (command.player == 0 || command.player >= players.size() || command.power >= rules.powers.size()) return;
	const Power& power = rules.powers[command.power];
	const Vec2 target = clamp_to_map(grid, command.target);
	if (!can_use_power_at(command.player, command.power, target)) return;
	std::vector<EntityId> users = select_entities(command.player, command.entities);
	std::erase_if(users, [&](EntityId id) { return !can_use_power(entities[id], command.power); });
	if (users.empty()) return;
	const EntityId user = has_target(power.kind) ? std::ranges::min(users, {}, [&](EntityId id) { return std::pair(get_length(entities[id].position - target), id); }) : users[0];
	if (!has_target(power.kind) || power.kind == Power::Kind::Teleport)
	{
		use_power(user, command.power, target);
		return;
	}
	Entity& entity = entities[user];
	forget_orders(entity);
	set_order(entity, Order::UsePower);
	entity.used_power = command.power;
	entity.power_target = target;
	if (get_length(target - entity.position) > power.range) move_to(entity, target);
}

void World::update_power_use(EntityId id)
{
	Entity& entity = entities[id];
	const Power& power = rules.powers[entity.used_power];
	const Vec2 way = entity.power_target - entity.position;
	if (get_length(way) > power.range)
	{
		// it can't get there
		if (!entity.is_moving) set_order(entity, Order::Idle);
		return;
	}
	stop(entity);
	const uint32_t used_power = entity.used_power;
	const Vec2 target = entity.power_target;
	if (way != Vec2{}) entity.facing = normalize(way);
	set_order(entity, Order::Idle);
	// something may have changed on the way
	if (can_use_power(entity, used_power) && can_use_power_at(entity.player, used_power, target)) use_power(id, used_power, target);
}

void World::use_power(EntityId id, uint32_t index, Vec2 target)
{
	const Power& power = rules.powers[index];
	const PlayerId player = entities[id].player;
	const Vec2 place = entities[id].position;
	// only if it does something
	if (power.kind == Power::Kind::Teleport && !teleport(id, target, power.range, UINT32_MAX)) return;
	entities[id].energy -= power.energy * energy_unit;
	// for whoever shows it
	entities[id].used_power = index;
	entities[id].power_target = target;
	switch (power.kind)
	{
	case Power::Kind::Teleport: break;
	case Power::Kind::Plague:
	case Power::Kind::NanoVirus:
		for (const EntityId victim : find_victims(power, player, target, power.radius)) infect(victim, index, player, tick_count + uint64_t(power.ticks) * disease_rounds);
		break;
	case Power::Kind::Rally:
		for (const EntityId other : movable_entities)
		{
			Entity& entity = entities[other];
			const uint32_t hit_points = get_type(entity).hit_points;
			if (entity.is_on_map() && entity.player != 0 && are_friends(player, entity.player) && get_length(entity.position - place) <= power.radius) entity.hit_points = std::min(entity.hit_points + hit_points * power.damage / 100, hit_points);
		}
		break;
	case Power::Kind::Construction:
		for (const EntityId other : std::vector<EntityId>(buildings))
		{
			Entity& entity = entities[other];
			const EntityType& type = get_type(entity);
			if (!entity.is_alive || entity.player != player || entity.ticks_to_build < 2 || type.is_wonder || type.claims_territory || get_length(entity.position - place) > power.radius + Fixed::from_ratio(type.size, 2)) continue;
			// whoever builds it does the rest
			entity.ticks_to_build = 1;
			entity.hit_points = std::max(entity.hit_points, type.hit_points);
			update_gate(other);
		}
		break;
	case Power::Kind::Mobilization:
		for (const EntityId other : buildings)
		{
			Entity& entity = entities[other];
			if (!entity.is_alive || entity.player != player || entity.queue.empty() || get_length(entity.position - place) > power.radius + Fixed::from_ratio(get_type(entity).size, 2)) continue;
			const Tech& tech = rules.techs[entity.queue[0]];
			if (tech.type) entity.queue_ticks = std::max(entity.queue_ticks, get_ticks(player, tech, entity.type));
		}
		break;
	case Power::Kind::Sabotage:
		if (const std::optional<EntityId> victim = find_target_building(power, player, target))
		{
			entities[*victim].disabled_ticks = std::max(entities[*victim].disabled_ticks, power.ticks);
			harm(*victim, get_type(entities[*victim]).hit_points * power.damage / 100, player);
		}
		break;
	case Power::Kind::Theft:
		if (const std::optional<EntityId> victim = find_target_building(power, player, target))
		{
			Resources& source = players[entities[*victim].player].resources;
			for (std::size_t i = 0; i < resource_count; i++)
			{
				const uint32_t amount = std::min(uint32_t(uint64_t(source[i]) * power.damage / 100), max_theft);
				source[i] -= amount;
				players[player].resources[i] += amount;
			}
		}
		break;
	case Power::Kind::BattleCry:
		for (const EntityId victim : find_victims(power, player, place, power.radius)) entities[victim].fear_ticks = power.ticks;
		break;
	case Power::Kind::Shield:
		for (const EntityId other : movable_entities)
		{
			Entity& entity = entities[other];
			const bool is_friend = entity.player == player || (entity.player != 0 && !are_enemies(player, entity.player) && !are_enemies(entity.player, player));
			if (entity.is_on_map() && is_friend && get_length(entity.position - place) <= power.radius) entity.shield_ticks = power.ticks;
		}
		break;
	case Power::Kind::TimeWarp:
		for (const EntityId victim : find_victims(power, player, target, power.radius))
		{
			entities[victim].warp_ticks = power.ticks;
			stop(entities[victim]);
		}
		break;
	case Power::Kind::Malaria:
	case Power::Kind::Firestorm:
	case Power::Kind::Earthquake:
	case Power::Kind::Hurricane:
	case Power::Kind::AntiMatterStorm:
	case Power::Kind::Volcano:
	case Power::Kind::MeteorStorm:
		disasters.push_back({.power = index, .player = player, .position = target, .previous_position = target, .heading = {}, .ticks_left = power.ticks, .seed = mix(++disaster_count, tick_count)});
		break;
	}
}

void World::infect(EntityId id, uint32_t power, PlayerId player, uint64_t end)
{
	Entity& entity = entities[id];
	// nobody gets it twice, but whoever had it before can get a new one
	if (entity.disease && tick_count < entity.disease_end) return;
	entity.disease = power;
	entity.disease_player = player;
	entity.disease_ticks = rules.powers[power].ticks;
	entity.disease_end = end;
}

void World::harm(EntityId id, uint32_t damage, PlayerId player)
{
	Entity& entity = entities[id];
	if (!entity.is_on_map() || entity.warp_ticks > 0) return;
	if (entity.shield_ticks > 0) damage = std::max(damage * shield_damage / 100, 1u);
	if (entity.hit_points <= damage)
	{
		entity.hit_points = 0;
		count_kill(player, entity);
		remove_entity(id);
		return;
	}
	entity.hit_points -= damage;
	update_gate(id);
}

void World::update_powers()
{
	// Those that get it in this tick start with the next one.
	struct Infection
	{
		EntityId id;
		uint32_t power;
		PlayerId player;
		uint64_t end;
	};
	std::vector<Infection> infections;
	for (const EntityId id : movable_entities)
	{
		Entity& entity = entities[id];
		if (!entity.is_on_map()) continue;
		const EntityType& type = get_type(entity);
		if (!type.powers.empty()) entity.energy = std::min(entity.energy + type.energy_per_tick, type.max_energy * energy_unit);
		if (entity.fear_ticks > 0) entity.fear_ticks--;
		if (entity.shield_ticks > 0) entity.shield_ticks--;
		if (entity.warp_ticks > 0)
		{
			entity.warp_ticks--;
			continue;
		}
		if (!entity.disease) continue;
		if (entity.disease_ticks == 0)
		{
			if (tick_count >= entity.disease_end) entity.disease.reset();
			continue;
		}
		entity.disease_ticks--;
		const Power& power = rules.powers[*entity.disease];
		if (entity.disease_ticks % power.interval != 0) continue;
		if (tick_count < entity.disease_end)
		{
			for (const EntityId other : movable_entities)
			{
				const Entity& neighbor = entities[other];
				if (other == id || neighbor.disease || !is_victim(power, entity.disease_player, neighbor) || get_length(neighbor.position - entity.position) > power.spread_radius) continue;
				if (mix(tick_count, uint64_t(id) << 32 | other) % 100 < power.spread_chance && !is_in_sanctuary(entity.disease_player, neighbor.position)) infections.push_back({.id = other, .power = *entity.disease, .player = entity.disease_player, .end = entity.disease_end});
			}
		}
		harm(id, power.damage, entity.disease_player);
	}
	for (const Infection& infection : infections)
	{
		if (entities[infection.id].is_on_map()) infect(infection.id, infection.power, infection.player, infection.end);
	}
	update_disasters();
}

std::optional<World::Strike> World::find_strike(const Disaster& disaster) const
{
	const Power& power = rules.powers[disaster.power];
	if (disaster.ticks_left % power.interval != 0) return std::nullopt;
	if (power.kind != Power::Kind::Volcano && power.kind != Power::Kind::MeteorStorm) return Strike{.position = disaster.position, .radius = power.radius};
	// evenly distributed, as places outside of the circle are left out
	uint64_t seed = mix(disaster.seed, disaster.ticks_left);
	Vec2 offset;
	constexpr int64_t steps = 1000;
	for (int attempt = 0; attempt < 8; attempt++)
	{
		seed = mix(seed, uint64_t(attempt));
		offset = {power.radius * Fixed::from_ratio(int64_t(seed % (2 * steps + 1)) - steps, steps), power.radius * Fixed::from_ratio(int64_t((seed >> 32) % (2 * steps + 1)) - steps, steps)};
		if (get_length(offset) <= power.radius) break;
	}
	return Strike{.position = disaster.position + offset, .radius = impact_radius};
}

void World::strike(Disaster& disaster)
{
	const std::optional<Strike> place = find_strike(disaster);
	if (!place) return;
	const Power& power = rules.powers[disaster.power];
	for (const EntityId id : find_victims(power, disaster.player, place->position, place->radius))
	{
		harm(id, power.damage, disaster.player);
		if (power.kind == Power::Kind::Firestorm && entities[id].is_alive && get_type(entities[id]).is_building) entities[id].burning_ticks = std::max(entities[id].burning_ticks, ticks_on_fire);
	}
	if (power.speed > Fixed()) find_heading(disaster);
}

// to the closest victim, unless there is one here already
void World::find_heading(Disaster& disaster)
{
	const Power& power = rules.powers[disaster.power];
	disaster.heading = {};
	std::optional<Fixed> closest;
	for (const EntityId id : find_victims(power, disaster.player, disaster.position, search_distance))
	{
		const Vec2 way = entities[id].position - disaster.position;
		const Fixed distance = get_length(way);
		if (closest && distance >= *closest) continue;
		closest = distance;
		disaster.heading = distance > power.radius / Fixed::from_int(2) ? normalize(way) : Vec2{};
	}
}

void World::update_disasters()
{
	for (Disaster& disaster : disasters)
	{
		disaster.previous_position = disaster.position;
		disaster.ticks_left--;
		strike(disaster);
		if (disaster.heading == Vec2{}) continue;
		const Power& power = rules.powers[disaster.power];
		const Vec2 position = clamp_to_map(grid, disaster.position + disaster.heading * power.speed);
		const std::optional<CellIndex> cell = grid.find_cell(position);
		if (cell && (power.kind != Power::Kind::Hurricane || grid.get_terrain(*cell) == Terrain::Water)) disaster.position = position;
	}
	std::erase_if(disasters, [](const Disaster& disaster) { return disaster.ticks_left == 0; });
}
} // namespace sim
