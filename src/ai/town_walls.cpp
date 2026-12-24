// How the computer walls in its town: a square around the center with gates in it, as far as nature leaves room for it.
#include <algorithm>
#include <array>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "ai/computer_player.hpp"

namespace ai
{
using sim::Command;
using sim::Entity;
using sim::EntityId;
using sim::EntityType;
using sim::Fixed;
using sim::Order;
using sim::Resource;
using sim::Tech;
using sim::Vec2;
using sim::World;

namespace
{
constexpr uint64_t first_tick = 6 * 60 * sim::ticks_per_second;
// before, there are more important things to pay for
constexpr std::size_t min_soldier_count = 8;
constexpr int64_t min_wall_radius = 14;
constexpr int64_t max_wall_radius = 26;
// between the walls and the buildings
constexpr int64_t margin = 4;
// how many cells somebody builds before looking for more
constexpr std::size_t cells_per_order = 10;
constexpr std::size_t min_gate_count = 2;
constexpr Fixed safe_distance = Fixed::from_int(14);
// of other buildings, which come first
constexpr std::size_t max_unfinished_count = 2;
// what has to be left for everything else
constexpr uint32_t reserve = 300;
// how far a gate can be from its usual place
constexpr int64_t max_gate_shift = 8;

struct Side
{
	// from the center to the middle of the side, and along it
	std::array<int64_t, 2> out;
	std::array<int64_t, 2> along;
	// that of its gates, see World::get_gate_cells
	uint32_t gate_direction;
};
constexpr std::array<Side, 4> sides{{{{0, -1}, {1, 0}, 1}, {{1, 0}, {0, 1}, 0}, {{0, 1}, {1, 0}, 1}, {{-1, 0}, {0, 1}, 0}}};

Vec2 get_cell(Vec2 center, const Side& side, int64_t out, int64_t along)
{
	return center + Vec2{Fixed::from_int(side.out[0] * out + side.along[0] * along), Fixed::from_int(side.out[1] * out + side.along[1] * along)};
}
} // namespace

// the strongest wall or gate that can be built now
std::optional<uint32_t> ComputerPlayer::find_wall_tech(const World& world, uint32_t worker_type, bool is_gate) const
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::vector<EntityType>& types = world.get_rules().types;
	std::optional<uint32_t> best;
	for (uint32_t i = 0; i < techs.size(); i++)
	{
		if (!techs[i].type) continue;
		const EntityType& type = types[*techs[i].type];
		if (type.medium != sim::Medium::Land || !(is_gate ? type.is_gate : type.is_wall) || !world.is_available(player, i, worker_type)) continue;
		// a whole row of them
		sim::Resources costs = world.get_costs(player, techs[i]);
		for (uint32_t& cost : costs) cost = cost == 0 ? 0 : cost * uint32_t(is_gate ? 1 : cells_per_order) + reserve;
		if (std::ranges::any_of(std::views::zip(costs, budget), [](const auto& pair) { return std::get<0>(pair) > std::get<1>(pair); })) continue;
		if (!best || type.hit_points > types[*techs[*best].type].hit_points) best = i;
	}
	return best;
}

void ComputerPlayer::plan_walls(const World& world, const Overview& overview)
{
	const Vec2 town = world.get_entities()[*overview.center].position;
	const Vec2 center{Fixed::from_int(town.x.floor()) + Fixed::from_ratio(1, 2), Fixed::from_int(town.y.floor()) + Fixed::from_ratio(1, 2)};
	int64_t radius = min_wall_radius;
	for (const EntityId id : overview.buildings)
	{
		const Vec2 offset = world.get_entities()[id].position - center;
		const int64_t distance = std::max({offset.x, -offset.x, offset.y, -offset.y}).floor() + margin;
		// outposts and mines stay outside
		if (distance <= max_wall_radius) radius = std::max(radius, distance);
	}
	walls = WallPlan{.center = center, .radius = radius};
}

void ComputerPlayer::build_walls(const World& world, Overview& overview, std::vector<Command>& commands)
{
	// a mission has its own ones
	if (difficulty == Difficulty::Easy || world.get_script() || world.get_tick_count() < first_tick || !overview.center || overview.workers.empty()) return;
	const std::span<const Entity> entities = world.get_entities();
	if (!wants_walls) wants_walls = get_random(3) != 0;
	const std::size_t builder_goal = difficulty == Difficulty::Hard ? 3 : 2;
	const auto is_on_wall = [&](EntityId id)
	{
		const EntityType& type = world.get_type(entities[entities[id].target]);
		return entities[id].order == Order::Build && (type.is_wall || type.is_gate);
	};
	const std::size_t builder_count = std::size_t(std::ranges::count_if(overview.workers, is_on_wall));
	const bool is_time = *wants_walls && overview.soldiers.size() >= min_soldier_count && overview.unfinished_buildings.size() <= max_unfinished_count;
	if (builder_count >= builder_goal || (!is_time && overview.unfinished_walls.empty())) return;

	const auto get_area = [&](Vec2 position)
	{
		const std::optional<sim::CellIndex> cell = world.get_grid().find_cell(position);
		return cell ? world.get_grid().get_area(*cell) : sim::NavGrid::no_area;
	};
	// a foundation falls at the first shot
	std::vector<Vec2> enemies;
	for (const Entity& entity : entities)
	{
		if (entity.is_on_map() && world.are_enemies(player, entity.player) && world.get_type(entity).damage > 0) enemies.push_back(entity.position);
	}
	const auto is_safe = [&](Vec2 position) { return std::ranges::none_of(enemies, [&](Vec2 enemy) { return sim::get_length(enemy - position) < safe_distance; }); };
	const auto take_worker = [&](Vec2 position) -> std::optional<EntityId>
	{
		std::optional<EntityId> closest;
		for (const std::vector<EntityId>* const candidates : {&overview.idle_workers, &overview.workers})
		{
			for (const EntityId id : *candidates)
			{
				if (entities[id].order == Order::Build || entities[id].carried_amount > 0 || get_area(entities[id].position) != overview.home_area) continue;
				if (!closest || sim::get_length(entities[id].position - position) < sim::get_length(entities[*closest].position - position)) closest = id;
			}
			if (closest) break;
		}
		if (!closest) return closest;
		std::erase(overview.idle_workers, *closest);
		std::erase(overview.workers, *closest);
		for (std::vector<EntityId>& gatherers : overview.gatherers) std::erase(gatherers, *closest);
		return closest;
	};

	// first what was started; whoever builds one part goes on with the next one
	if (!overview.unfinished_walls.empty())
	{
		if (builder_count > 0) return;
		const EntityId wall = overview.unfinished_walls[get_random(uint32_t(overview.unfinished_walls.size()))];
		const std::optional<EntityId> worker = take_worker(entities[wall].position);
		if (worker && world.can_reach(entities[*worker], entities[wall])) commands.push_back(sim::InteractCommand{.player = player, .entities = {*worker}, .target = wall});
		return;
	}

	// again if it had to start somewhere else
	if (!walls || sim::get_length(entities[*overview.center].position - walls->center) > Fixed::from_int(walls->radius)) plan_walls(world, overview);
	const uint32_t worker_type = entities[overview.workers[0]].type;
	std::size_t gate_count = 0;
	if (const std::optional<uint32_t> gate = find_wall_tech(world, worker_type, true))
	{
		const EntityType& type = world.get_rules().types[*world.get_rules().techs[*gate].type];
		const int64_t half = int64_t(World::gate_length) / 2;
		for (const Side& side : sides)
		{
			for (const int64_t middle : {-walls->radius / 2, walls->radius / 2})
			{
				const Vec2 usual = get_cell(walls->center, side, walls->radius, middle);
				const auto is_there = [&](EntityId id) { return world.get_type(entities[id]).is_gate && sim::get_length(entities[id].position - usual) <= Fixed::from_int(max_gate_shift + half + 1); };
				if (std::ranges::any_of(overview.walls, is_there))
				{
					gate_count++;
					continue;
				}
				if (!is_safe(usual)) continue;
				for (int64_t i = 0; i <= 2 * max_gate_shift; i++)
				{
					const int64_t shift = i % 2 == 0 ? i / 2 : -(i + 1) / 2;
					const Vec2 position = get_cell(walls->center, side, walls->radius, middle + shift - half);
					// there has to be a way through
					const auto is_open = [&](int64_t out) { return get_area(get_cell(walls->center, side, walls->radius + out, middle + shift)) == overview.home_area; };
					if (!is_open(-2) || !is_open(2) || !world.can_build_gate(player, type, position, side.gate_direction) || world.check_territory(player, type, position) != World::TerritoryCheck::Allowed) continue;
					if (const std::optional<EntityId> worker = take_worker(position))
					{
						commands.push_back(sim::BuildCommand{.player = player, .entities = {*worker}, .tech = *gate, .position = position, .direction = side.gate_direction});
						pay(world, world.get_rules().techs[*gate]);
					}
					return;
				}
			}
		}
	}
	// nobody walls themselves in
	if (gate_count < min_gate_count) return;

	const std::optional<uint32_t> wall = find_wall_tech(world, worker_type, false);
	if (!wall) return;
	const EntityType& type = world.get_rules().types[*world.get_rules().techs[*wall].type];
	std::vector<Vec2> places;
	for (const Side& side : sides)
	{
		// each corner belongs to one of the sides
		const int64_t end = side.along[0] != 0 ? walls->radius : walls->radius - 1;
		for (int64_t along = -end; along <= end && places.size() < cells_per_order; along++)
		{
			const Vec2 position = get_cell(walls->center, side, walls->radius, along);
			if (get_area(position) == overview.home_area && is_safe(position) && world.can_build_at(type, position) && world.check_territory(player, type, position) == World::TerritoryCheck::Allowed) places.push_back(position);
		}
	}
	if (places.empty()) return;
	const std::optional<EntityId> worker = take_worker(places[0]);
	if (!worker) return;
	for (const Vec2 place : places)
	{
		commands.push_back(sim::BuildCommand{.player = player, .entities = {*worker}, .tech = *wall, .position = place});
		pay(world, world.get_rules().techs[*wall]);
	}
}
} // namespace ai
