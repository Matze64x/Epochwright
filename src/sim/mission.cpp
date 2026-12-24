#include "sim/mission.hpp"

#include <algorithm>
#include <map>

#include "sim/world.hpp"

namespace sim
{
bool MissionControl::exists(EntityId id) const
{
	return id < world.entities.size() && world.entities[id].is_alive;
}

std::optional<Vec2> MissionControl::find_room(const EntityType& type, Vec2 position)
{
	const Fixed largest = Fixed::from_int(world.grid.get_size()) - Fixed::from_raw(1);
	position = {std::clamp(position.x, Fixed(), largest), std::clamp(position.y, Fixed(), largest)};
	if (type.speed == Fixed() || type.medium == Medium::Air) return position;
	if (!taken_cells)
	{
		taken_cells.emplace();
		for (const EntityId id : world.movable_entities)
		{
			if (!world.entities[id].is_on_map() || world.get_type(world.entities[id]).medium == Medium::Air) continue;
			if (const std::optional<CellIndex> cell = world.grid.find_cell(world.entities[id].position)) taken_cells->insert(uint32_t(*cell));
		}
	}
	const Terrain terrain = type.medium == Medium::Water ? Terrain::Water : Terrain::Land;
	// ever larger squares around the place
	constexpr int64_t max_radius = 12;
	for (int64_t radius = 0; radius <= max_radius; radius++)
	{
		for (int64_t y = -radius; y <= radius; y++)
		{
			const bool is_edge = y == -radius || y == radius;
			for (int64_t x = -radius; x <= radius; x += is_edge || radius == 0 ? 1 : 2 * radius)
			{
				const std::optional<CellIndex> cell = world.grid.find_cell(position + Vec2{Fixed::from_int(x), Fixed::from_int(y)});
				if (!cell || !world.grid.is_free(*cell) || world.grid.get_terrain(*cell) != terrain || !taken_cells->insert(uint32_t(*cell)).second) continue;
				return radius == 0 ? position : world.grid.get_center(*cell);
			}
		}
	}
	const std::optional<CellIndex> cell = world.grid.find_closest_of_kind(position, terrain);
	return cell ? std::optional(world.grid.get_center(*cell)) : std::nullopt;
}

std::optional<EntityId> MissionControl::create(uint32_t type_index, PlayerId player, Vec2 position, Vec2 facing)
{
	if (type_index >= world.rules.types.size() || player >= world.players.size()) return std::nullopt;
	const EntityType& type = world.rules.types[type_index];
	if (type.is_gate) return std::nullopt;
	if (type.is_building)
	{
		position = World::align_building(type, position);
		if (!world.grid.find_cell(position) || !world.can_build_at(type, position)) return std::nullopt;
	}
	else
	{
		const std::optional<Vec2> place = find_room(type, position);
		if (!place) return std::nullopt;
		position = *place;
	}
	return world.add_entity(type_index, player, position, facing);
}

void MissionControl::put_inside(EntityId id, EntityId carrier)
{
	if (exists(id) && exists(carrier) && !world.entities[id].carrier) world.put_inside(id, carrier);
}

void MissionControl::remove(EntityId id)
{
	if (exists(id)) world.remove_entity(id);
}

void MissionControl::harm(EntityId id, uint32_t hit_points)
{
	if (!exists(id) || world.get_type(world.entities[id]).hit_points == 0) return;
	Entity& entity = world.entities[id];
	entity.hit_points -= std::min(entity.hit_points, hit_points);
	if (entity.hit_points == 0) world.remove_entity(id);
}

void MissionControl::heal(EntityId id)
{
	if (exists(id)) world.entities[id].hit_points = world.get_type(world.entities[id]).hit_points;
}

void MissionControl::fill_energy(EntityId id)
{
	if (!exists(id)) return;
	world.entities[id].ability_ticks = 0;
	world.entities[id].energy = world.get_type(world.entities[id]).max_energy * energy_unit;
}

void MissionControl::change_owner(EntityId id, PlayerId player)
{
	if (exists(id) && player < world.players.size()) world.change_owner(id, player);
}

void MissionControl::teleport(EntityId id, Vec2 position)
{
	if (!exists(id) || world.entities[id].carrier) return;
	const EntityType& type = world.get_type(world.entities[id]);
	if (type.speed == Fixed()) return;
	const std::optional<Vec2> place = find_room(type, position);
	if (!place) return;
	Entity& entity = world.entities[id];
	world.forget_orders(entity);
	world.set_order(entity, Order::Idle);
	entity.position = *place;
	entity.previous_position = *place;
	entity.destination = *place;
	entity.waypoint = *place;
}

namespace
{
std::map<PlayerId, std::vector<EntityId>> group_by_player(const World& world, std::span<const EntityId> ids)
{
	std::map<PlayerId, std::vector<EntityId>> groups;
	for (const EntityId id : ids)
	{
		if (id >= world.get_entities().size()) continue;
		const Entity& entity = world.get_entities()[id];
		if (entity.is_alive && entity.player != 0) groups[entity.player].push_back(id);
	}
	return groups;
}
} // namespace

void MissionControl::move(std::span<const EntityId> ids, Vec2 target, bool attacks, const Formation& formation)
{
	for (const auto& [player, group] : group_by_player(world, ids)) world.execute(MoveCommand{.player = player, .entities = group, .target = target, .attacks = attacks, .formation = formation});
}

void MissionControl::patrol(std::span<const EntityId> ids, std::span<const Vec2> points)
{
	for (const auto& [player, group] : group_by_player(world, ids))
	{
		for (std::size_t i = 0; i < points.size(); i++) world.execute(MoveCommand{.player = player, .entities = group, .target = points[i], .patrols = true, .is_queued = i > 0});
	}
}

void MissionControl::interact(std::span<const EntityId> ids, EntityId target)
{
	if (!exists(target)) return;
	for (const auto& [player, group] : group_by_player(world, ids)) world.execute(InteractCommand{.player = player, .entities = group, .target = target});
}

void MissionControl::guard(std::span<const EntityId> ids, EntityId target)
{
	if (!exists(target)) return;
	for (const auto& [player, group] : group_by_player(world, ids)) world.execute(GuardCommand{.player = player, .entities = group, .target = target});
}

void MissionControl::unload(std::span<const EntityId> ids)
{
	for (const auto& [player, group] : group_by_player(world, ids))
	{
		for (const EntityId id : group) world.execute(UnloadCommand{.player = player, .entities = {id}, .target = world.entities[id].position});
	}
}

void MissionControl::set_stance(std::span<const EntityId> ids, Stance stance)
{
	for (const EntityId id : ids)
	{
		if (exists(id)) world.entities[id].stance = stance;
	}
}

void MissionControl::set_reserved(EntityId id, bool is_reserved)
{
	if (exists(id)) world.entities[id].is_reserved = is_reserved;
}

void MissionControl::set_resource(PlayerId player, std::size_t resource, uint32_t amount)
{
	if (player < world.players.size() && resource < world.rules.resource_count) world.players[player].resources[resource] = std::min(amount, max_resources);
}

void MissionControl::set_enemies(PlayerId a, PlayerId b, bool are_enemies)
{
	if (a >= world.players.size() || b >= world.players.size() || a == b) return;
	std::vector<bool> enemies;
	for (PlayerId other = 0; other < world.players.size(); other++) enemies.push_back(world.are_enemies(a, other));
	enemies[b] = are_enemies;
	world.players[a].enemies = std::move(enemies);
}

void MissionControl::set_allies(PlayerId a, PlayerId b, bool are_allies)
{
	if (a >= world.players.size() || b >= world.players.size() || a == b) return;
	const auto set = [&](PlayerId from, PlayerId to)
	{
		std::vector<bool>& allies = world.players[from].allies;
		allies.resize(world.players.size());
		allies[to] = are_allies;
	};
	set(a, b);
	set(b, a);
	if (!are_allies) return;
	set_enemies(a, b, false);
	set_enemies(b, a, false);
}

void MissionControl::allow(PlayerId player, uint32_t tech, bool is_allowed)
{
	if (player >= world.players.size() || tech >= world.rules.techs.size()) return;
	if (is_allowed) world.players[player].forbidden_techs.erase(tech);
	else world.players[player].forbidden_techs.insert(tech);
}

void MissionControl::award(PlayerId player, uint32_t index)
{
	if (player >= world.players.size() || index >= world.rules.techs.size()) return;
	const Tech& tech = world.rules.techs[index];
	if (tech.advances_epoch())
	{
		if (world.players[player].epoch == tech.first_epoch && tech.first_epoch < world.rules.last_epoch) world.advance_epoch(player);
	}
	else if (tech.research) world.finish_research(player, *tech.research);
	else if (!tech.upgrades.empty()) world.do_upgrades(player, tech);
}

void MissionControl::give_territory(uint32_t territory, PlayerId player)
{
	if (territory < world.territory_owners.size() && player < world.players.size()) world.given_territories[territory] = player;
}

void MissionControl::set_factors(PlayerId player, uint32_t damage, uint32_t time, uint32_t costs)
{
	if (player >= world.players.size()) return;
	constexpr uint32_t largest = 10'000;
	world.players[player].damage_percentage = std::min(damage, largest);
	world.players[player].time_percentage = std::min(time, largest);
	world.players[player].cost_percentage = std::min(costs, largest);
}

void MissionControl::set_invincible(EntityId id, bool is_invincible)
{
	if (exists(id)) world.entities[id].is_invincible = is_invincible;
}

void MissionControl::limit_population(PlayerId player, uint32_t max_population)
{
	if (player < world.players.size()) world.players[player].max_population = max_population;
}

void MissionControl::set_active(PlayerId player, bool is_active)
{
	if (player < world.script_state.players.size()) world.script_state.players[player].is_active = is_active;
}

void MissionControl::set_peaceful(PlayerId player, bool is_peaceful)
{
	if (player < world.script_state.players.size()) world.script_state.players[player].is_peaceful = is_peaceful;
}

void MissionControl::add_goal(PlayerId player, Vec2 position, Fixed bonus)
{
	if (player >= world.script_state.players.size()) return;
	std::vector<ScriptState::Player::Goal>& goals = world.script_state.players[player].goals;
	const auto known = std::ranges::find(goals, position, &ScriptState::Player::Goal::position);
	constexpr std::size_t max_goal_count = 100;
	if (known != goals.end()) known->bonus = bonus;
	else if (goals.size() < max_goal_count) goals.push_back({.position = position, .bonus = bonus});
}

void MissionControl::win(PlayerId player)
{
	if (player < world.script_state.players.size()) world.script_state.players[player].has_won = true;
}

void MissionControl::lose(PlayerId player)
{
	if (player >= world.script_state.players.size()) return;
	world.script_state.players[player].has_lost = true;
	world.players[player].is_defeated = true;
}
} // namespace sim
