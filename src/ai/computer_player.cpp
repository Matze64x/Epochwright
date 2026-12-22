#include "ai/computer_player.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <map>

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
constexpr uint64_t ticks_per_minute = 60 * sim::ticks_per_second;
constexpr std::array<uint32_t, sim::resource_count> usual_gatherer_weights{36, 26, 6, 18, 14};
// a resource is scarce below the first amount, and there is plenty of it above the second one
constexpr uint32_t scarce_amount = 100;
constexpr uint32_t plentiful_amount = 1000;
// it builds a storage when the way from a resource to the closest one is longer
constexpr Fixed max_storage_distance = Fixed::from_int(11);
constexpr uint32_t food_for_worker = 50;
constexpr uint32_t min_worker_count = 14;
// more of them don't raise the morale any further
constexpr uint32_t max_house_count = 5;
// it improves only types that it has at least this many of
constexpr uint32_t min_count_to_improve = 5;
constexpr uint32_t min_wave_size = 6;
constexpr uint32_t dock_priority = 28;
constexpr uint32_t turns_between_sailing = 6;
constexpr int64_t max_dock_distance = 24;
constexpr std::size_t min_water_cell_count = 250;
constexpr Fixed max_fishing_distance = Fixed::from_int(20);
constexpr std::size_t max_fishing_boat_count = 4;
constexpr std::size_t min_fleet_size = 3;
constexpr Fixed max_shelling_distance = Fixed::from_int(5);
// resources further away than this from the town are left alone
constexpr Fixed max_resource_distance = Fixed::from_int(40);
constexpr Fixed max_defense_distance = Fixed::from_int(22);
// how far away from its center the town spreads
constexpr int64_t min_town_radius = 4;
constexpr int64_t max_town_radius = 24;

bool is_soldier(const EntityType& type)
{
	return type.speed > Fixed() && type.damage > 0 && !type.is_worker;
}

bool trains_soldiers(const World& world, uint32_t type, sim::PlayerId player)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	return std::ranges::any_of(techs, [&](const Tech& tech) { return tech.type && is_soldier(world.get_rules().types[*tech.type]) && world.get_rules().types[*tech.type].medium == sim::Medium::Land && world.is_available(player, tech, type); });
}

bool trains_workers(const World& world, uint32_t type, sim::PlayerId player)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	return std::ranges::any_of(techs, [&](const Tech& tech) { return tech.type && world.get_rules().types[*tech.type].is_worker && world.get_rules().types[*tech.type].medium == sim::Medium::Land && world.is_available(player, tech, type); });
}
} // namespace

ComputerPlayer::ComputerPlayer(sim::PlayerId player, Difficulty difficulty, uint32_t seed) : player(player), difficulty(difficulty), random_state(seed * 2 + 1)
{}

std::vector<Command> ComputerPlayer::play(const World& world)
{
	std::vector<Command> commands;
	const uint64_t tick = world.get_tick_count();
	const uint64_t interval = difficulty == Difficulty::Easy ? 60 : difficulty == Difficulty::Normal ? 30 : 15;
	// not all of them at once
	if ((tick + player * 7) % interval != 0 || world.get_players()[player].is_defeated) return commands;

	budget = world.get_players()[player].resources;
	if (world.get_players()[player].epoch != known_epoch)
	{
		known_epoch = world.get_players()[player].epoch;
		last_epoch_tick = tick;
	}
	Overview overview = look_around(world);
	train_workers(world, overview, commands);
	advance(world, overview, commands);
	build(world, overview, commands);
	rebalance(world, overview);
	assign_workers(world, overview, commands);
	train_soldiers(world, overview, commands);
	improve_soldiers(world, overview, commands);
	sail(world, overview, commands);
	fight(world, overview, commands);
	return commands;
}

uint32_t ComputerPlayer::get_random(uint32_t count)
{
	random_state = random_state * 1664525 + 1013904223;
	return (random_state >> 8) % count;
}

ComputerPlayer::Overview ComputerPlayer::look_around(const World& world) const
{
	Overview overview;
	const std::vector<EntityType>& types = world.get_rules().types;
	overview.building_counts.resize(types.size());
	const std::span<const Entity> entities = world.get_entities();
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& entity = entities[id];
		if (!entity.is_alive || entity.player != player) continue;
		const EntityType& type = types[entity.type];
		if (type.is_building)
		{
			overview.building_counts[entity.type]++;
			if (entity.ticks_to_build > 0) overview.unfinished_buildings.push_back(id);
			else overview.buildings.push_back(id);
			const bool is_center = entity.ticks_to_build == 0 && trains_workers(world, entity.type, player);
			if (is_center && !overview.center) overview.center = id;
			if (type.medium == sim::Medium::Water) overview.docks.push_back(id);
		}
		else if (type.is_worker && type.medium == sim::Medium::Land)
		{
			overview.workers.push_back(id);
			if (entity.order == Order::Idle) overview.idle_workers.push_back(id);
			if (entity.order == Order::Gather && entity.carried_resource)
			{
				overview.gatherer_counts[std::size_t(*entity.carried_resource)]++;
				overview.gatherers[std::size_t(*entity.carried_resource)].push_back(id);
			}
		}
		else if (type.is_worker) overview.fishing_boats.push_back(id);
		// what flies attacks together with the others
		else if (is_soldier(type)) (type.medium == sim::Medium::Water ? overview.warships : overview.soldiers).push_back(id);
	}
	return overview;
}

uint32_t ComputerPlayer::get_worker_goal(const World& world) const
{
	const uint32_t epoch = world.get_players()[player].epoch;
	switch (difficulty)
	{
	case Difficulty::Easy: return std::min(12 + 2 * epoch, 24u);
	case Difficulty::Normal: return std::min(20 + 4 * epoch, 45u);
	case Difficulty::Hard: break;
	}
	return std::min(28 + 6 * epoch, 70u);
}

std::array<uint32_t, sim::resource_count> ComputerPlayer::get_gatherer_weights(const World& world) const
{
	std::array<uint32_t, sim::resource_count> weights = usual_gatherer_weights;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		const uint32_t amount = world.get_players()[player].resources[i];
		// nothing needs much stone
		if (amount < scarce_amount && Resource(i) != Resource::Stone) weights[i] *= 3;
		else if (amount < plentiful_amount) weights[i] *= 2;
	}
	return weights;
}

bool ComputerPlayer::can_pay(const Tech& tech) const
{
	return std::ranges::equal(tech.costs, budget, std::less_equal());
}

void ComputerPlayer::pay(const Tech& tech)
{
	for (std::size_t i = 0; i < sim::resource_count; i++) budget[i] -= tech.costs[i];
}

void ComputerPlayer::train_workers(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	std::size_t worker_count = overview.workers.size();
	for (const EntityId id : overview.buildings)
	{
		const Entity& building = world.get_entities()[id];
		if (!building.queue.empty() || worker_count >= get_worker_goal(world)) continue;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (!techs[i].type || !world.get_rules().types[*techs[i].type].is_worker || world.get_rules().types[*techs[i].type].medium != sim::Medium::Land) continue;
			if (!world.is_available(player, techs[i], building.type) || !can_pay(techs[i])) continue;
			commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
			pay(techs[i]);
			worker_count++;
			break;
		}
	}
}

// After some time in an epoch, it keeps its resources for the next one.
bool ComputerPlayer::is_saving(const World& world) const
{
	const uint64_t minutes = difficulty == Difficulty::Easy ? 8 : difficulty == Difficulty::Normal ? 5 : 3;
	return world.get_tick_count() > last_epoch_tick + minutes * ticks_per_minute;
}

void ComputerPlayer::advance(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	if (overview.workers.size() < get_worker_goal(world) / 2) return;
	const std::vector<Tech>& techs = world.get_rules().techs;
	for (uint32_t i = 0; i < techs.size(); i++)
	{
		if (techs[i].type) continue;
		for (const EntityId id : overview.buildings)
		{
			const Entity& building = world.get_entities()[id];
			if (!world.is_available(player, techs[i], building.type)) continue;
			if (std::ranges::contains(building.queue, i)) return;
			if (can_pay(techs[i]))
			{
				commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
				pay(techs[i]);
			}
			else if (is_saving(world))
			{
				// nothing that the next epoch needs is spent on anything else
				for (std::size_t j = 0; j < sim::resource_count; j++)
				{
					if (techs[i].costs[j] > 0) budget[j] = 0;
				}
			}
			return;
		}
	}
}

void ComputerPlayer::build(const World& world, Overview& overview, std::vector<Command>& commands)
{
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::span<const Entity> entities = world.get_entities();
	const auto take_worker = [&](Vec2 position) -> std::optional<EntityId>
	{
		std::vector<EntityId>& candidates = overview.idle_workers.empty() ? overview.workers : overview.idle_workers;
		std::optional<EntityId> closest;
		Fixed closest_distance;
		for (const EntityId id : candidates)
		{
			if (entities[id].order == Order::Build) continue;
			const Fixed distance = sim::get_length(entities[id].position - position);
			if (closest && distance >= closest_distance) continue;
			closest = id;
			closest_distance = distance;
		}
		if (!closest) return closest;
		std::erase(overview.idle_workers, *closest);
		std::erase(overview.workers, *closest);
		for (std::vector<EntityId>& gatherers : overview.gatherers) std::erase(gatherers, *closest);
		return closest;
	};

	// somebody has to finish what was started
	for (const EntityId id : overview.unfinished_buildings)
	{
		const bool has_builder = std::ranges::any_of(entities, [&](const Entity& entity) { return entity.is_alive && entity.player == player && entity.order == Order::Build && entity.target == id; });
		if (has_builder) continue;
		if (const std::optional<EntityId> worker = take_worker(entities[id].position)) commands.push_back(sim::InteractCommand{.player = player, .entities = {*worker}, .target = id});
	}
	if (overview.workers.empty() || overview.unfinished_buildings.size() >= 2) return;
	if (build_storage(world, overview, commands)) return;

	const uint32_t worker_type = entities[overview.workers[0]].type;
	const Vec2 town = entities[overview.center.value_or(overview.workers[0])].position;
	// the first thing that is missing; how many are enough depends on what it is for
	const uint32_t epoch = world.get_players()[player].epoch;
	uint32_t military_count = 0;
	uint32_t farm_count = 0;
	uint32_t tower_count = 0;
	for (uint32_t type = 0; type < types.size(); type++)
	{
		if (overview.building_counts[type] == 0) continue;
		if (trains_soldiers(world, type, player)) military_count += overview.building_counts[type];
		if (types[type].resource) farm_count += overview.building_counts[type];
		if (types[type].damage > 0) tower_count += overview.building_counts[type];
	}
	const uint32_t military_goal = std::min(1 + uint32_t(world.get_tick_count() / (4 * ticks_per_minute)), difficulty == Difficulty::Easy ? 3u : difficulty == Difficulty::Normal ? 6u : 9u);
	std::optional<uint32_t> best;
	std::optional<Vec2> dock_place;
	const bool looks_for_dock = get_random(turns_between_sailing) == 0;
	uint32_t best_priority = 0;
	for (uint32_t i = 0; i < techs.size(); i++)
	{
		if (!techs[i].type || !types[*techs[i].type].is_building || !world.is_available(player, techs[i], worker_type)) continue;
		const EntityType& type = types[*techs[i].type];
		const uint32_t count = overview.building_counts[*techs[i].type];
		uint32_t priority = 0;
		if (type.medium != sim::Medium::Land)
		{
			if (overview.docks.empty() && military_count > 1 && !dock_place && looks_for_dock && can_pay(techs[i]) && best_priority < dock_priority) dock_place = find_dock_place(world, type, town);
			if (dock_place) priority = dock_priority;
		}
		else if (!overview.center && std::ranges::all_of(type.accepts, std::identity()) && trains_workers(world, *techs[i].type, player)) priority = 100;
		else if (trains_soldiers(world, *techs[i].type, player) && !std::ranges::all_of(type.accepts, std::identity()))
		{
			// one of each kind first
			if (military_count < military_goal) priority = count == 0 ? 60 : 30;
		}
		else if (type.resource && farm_count < 2 + epoch * 2) priority = 50;
		else if (type.is_house && count < max_house_count && military_count > 0) priority = 25;
		else if (type.damage > 0 && tower_count < epoch) priority = 20;
		else if (count == 0 && std::ranges::any_of(type.auras, [](const sim::Aura& aura) { return aura.kind == sim::Aura::Kind::Healing; })) priority = 15;
		if (priority == 0 || priority < best_priority || (priority == best_priority && get_random(2) == 0)) continue;
		best = i;
		best_priority = priority;
	}
	if (!best || !can_pay(techs[*best])) return;
	const bool is_dock = types[*techs[*best].type].medium != sim::Medium::Land;
	const std::optional<Vec2> place = is_dock ? dock_place : find_place(world, types[*techs[*best].type], town, min_town_radius);
	if (!place) return;
	const std::optional<EntityId> worker = take_worker(*place);
	if (!worker) return;
	commands.push_back(sim::BuildCommand{.player = player, .entities = {*worker}, .tech = *best, .position = *place});
	pay(techs[*best]);
}

// next to the workers that have to carry their resource the furthest
bool ComputerPlayer::build_storage(const World& world, Overview& overview, std::vector<Command>& commands)
{
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::vector<Tech>& techs = world.get_rules().techs;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		for (const EntityId worker : overview.gatherers[i])
		{
			const Entity& resource = entities[entities[worker].target];
			if (!types[resource.type].resource || entities[worker].is_returning) continue;
			const auto is_close = [&](EntityId id) { return types[entities[id].type].accepts[i] && sim::get_length(entities[id].position - resource.position) < max_storage_distance; };
			if (std::ranges::any_of(overview.buildings, is_close) || std::ranges::any_of(overview.unfinished_buildings, is_close)) continue;
			std::optional<uint32_t> cheapest;
			const auto get_cost = [&](uint32_t tech) { return std::ranges::fold_left(techs[tech].costs, 0u, std::plus()); };
			for (uint32_t tech = 0; tech < techs.size(); tech++)
			{
				if (!techs[tech].type || !types[*techs[tech].type].is_building || !types[*techs[tech].type].accepts[i] || types[*techs[tech].type].medium != sim::Medium::Land) continue;
				if (world.is_available(player, techs[tech], entities[worker].type) && (!cheapest || get_cost(tech) < get_cost(*cheapest))) cheapest = tech;
			}
			if (!cheapest || !can_pay(techs[*cheapest])) return false;
			const std::optional<Vec2> place = find_place(world, types[*techs[*cheapest].type], resource.position, 2);
			if (!place) continue;
			commands.push_back(sim::BuildCommand{.player = player, .entities = {worker}, .tech = *cheapest, .position = *place});
			pay(techs[*cheapest]);
			std::erase(overview.workers, worker);
			std::erase(overview.gatherers[i], worker);
			return true;
		}
	}
	return false;
}

std::optional<Vec2> ComputerPlayer::find_place(const World& world, const EntityType& type, Vec2 around, int64_t min_radius)
{
	// with a cell around it, so that nobody gets stuck between the buildings
	EntityType wide_type = type;
	wide_type.size += 2;
	for (int64_t radius = min_radius; radius <= max_town_radius; radius += 2)
	{
		for (int attempt = 0; attempt < 12; attempt++)
		{
			const int64_t x = int64_t(get_random(uint32_t(2 * radius + 1))) - radius;
			const int64_t y = int64_t(get_random(uint32_t(2 * radius + 1))) - radius;
			const Vec2 position = World::align_building(type, around + Vec2{Fixed::from_int(x), Fixed::from_int(y)});
			if (world.get_grid().find_cell(position) && world.can_build_at(wide_type, position)) return position;
		}
	}
	return std::nullopt;
}

void ComputerPlayer::rebalance(const World& world, Overview& overview)
{
	if (!overview.idle_workers.empty()) return;
	const std::array<uint32_t, sim::resource_count> weights = get_gatherer_weights(world);
	uint32_t total_weight = 0;
	uint32_t total_count = 0;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		total_weight += weights[i];
		total_count += overview.gatherer_counts[i];
	}
	// by how many workers a resource has too many
	const auto get_surplus = [&](std::size_t i) { return int64_t(overview.gatherer_counts[i]) * total_weight - int64_t(total_count) * weights[i]; };
	std::size_t most = 0;
	int64_t lowest_surplus = get_surplus(0);
	for (std::size_t i = 1; i < sim::resource_count; i++)
	{
		if (get_surplus(i) > get_surplus(most)) most = i;
		lowest_surplus = std::min(lowest_surplus, get_surplus(i));
	}
	if (get_surplus(most) < 2 * int64_t(total_weight) || lowest_surplus > -2 * int64_t(total_weight)) return;
	for (const EntityId id : overview.gatherers[most])
	{
		// what they carry would be lost
		if (world.get_entities()[id].carried_amount > 0) continue;
		overview.idle_workers.push_back(id);
		overview.gatherer_counts[most]--;
		return;
	}
}

void ComputerPlayer::assign_workers(const World& world, Overview& overview, std::vector<Command>& commands)
{
	if (overview.idle_workers.empty()) return;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::array<uint32_t, sim::resource_count> gatherer_weights = get_gatherer_weights(world);
	const Vec2 town = entities[overview.center.value_or(overview.idle_workers[0])].position;
	// the closest ones to the town
	std::array<std::optional<EntityId>, sim::resource_count> closest;
	std::array<Fixed, sim::resource_count> distances;
	distances.fill(max_resource_distance);
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& entity = entities[id];
		const EntityType& type = types[entity.type];
		if (!type.resource || !entity.is_alive || entity.ticks_to_build > 0 || type.medium != sim::Medium::Land || (entity.player != 0 && entity.player != player)) continue;
		const std::size_t resource = std::size_t(*type.resource);
		const Fixed distance = sim::get_length(entity.position - town);
		if (distance >= distances[resource]) continue;
		closest[resource] = id;
		distances[resource] = distance;
	}
	for (const EntityId worker : overview.idle_workers)
	{
		std::optional<std::size_t> best;
		for (std::size_t i = 0; i < sim::resource_count; i++)
		{
			if (!closest[i]) continue;
			// the fewest workers for how much it matters
			if (!best || (overview.gatherer_counts[i] + 1) * gatherer_weights[*best] < (overview.gatherer_counts[*best] + 1) * gatherer_weights[i]) best = i;
		}
		if (!best) return;
		overview.gatherer_counts[*best]++;
		commands.push_back(sim::InteractCommand{.player = player, .entities = {worker}, .target = *closest[*best]});
	}
	overview.idle_workers.clear();
}

void ComputerPlayer::train_soldiers(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::vector<EntityType>& types = world.get_rules().types;
	// workers first
	const std::size_t worker_count = overview.workers.size();
	if (worker_count < 6) return;
	const std::size_t food = std::size_t(Resource::Food);
	if (worker_count < std::size_t(std::min(get_worker_goal(world), min_worker_count))) budget[food] -= std::min(budget[food], 2 * food_for_worker);
	for (const EntityId id : overview.buildings)
	{
		const Entity& building = world.get_entities()[id];
		if (building.queue.size() >= 2) continue;
		// heroes take long, and nobody else can train workers
		if (std::ranges::all_of(types[building.type].accepts, std::identity()) && (worker_count < get_worker_goal(world) || !building.queue.empty())) continue;
		std::vector<uint32_t> choices;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (techs[i].type && is_soldier(types[*techs[i].type]) && types[*techs[i].type].medium == sim::Medium::Land && world.is_available(player, techs[i], building.type) && can_pay(techs[i])) choices.push_back(i);
		}
		if (choices.empty()) continue;
		// mostly the newest ones
		const std::size_t skipped = choices.size() > 3 ? choices.size() - 3 : 0;
		const uint32_t choice = choices[skipped + get_random(uint32_t(choices.size() - skipped))];
		commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = choice});
		pay(techs[choice]);
	}
}

void ComputerPlayer::improve_soldiers(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	if (difficulty == Difficulty::Easy) return;
	std::map<uint32_t, uint32_t> counts;
	for (const EntityId id : overview.soldiers) counts[world.get_entities()[id].type]++;
	const auto most = std::ranges::max_element(counts, {}, [](const auto& count) { return count.second; });
	if (most == counts.end() || most->second < min_count_to_improve) return;
	const uint32_t stat = get_random(uint32_t(sim::stat_count));
	const std::optional<sim::Resources> costs = world.get_improvement_costs(player, most->first, stat);
	if (!costs) return;
	// soldiers are still needed as well
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		if ((*costs)[i] * 2 > budget[i]) return;
	}
	commands.push_back(sim::ImproveCommand{.player = player, .type = most->first, .stat = stat});
	for (std::size_t i = 0; i < sim::resource_count; i++) budget[i] -= (*costs)[i];
}

// next to a lake or sea that is large enough for ships
std::optional<Vec2> ComputerPlayer::find_dock_place(const World& world, const EntityType& type, Vec2 around)
{
	const sim::NavGrid& grid = world.get_grid();
	for (int attempt = 0; attempt < 40; attempt++)
	{
		const int64_t x = int64_t(get_random(uint32_t(2 * max_dock_distance + 1))) - max_dock_distance;
		const int64_t y = int64_t(get_random(uint32_t(2 * max_dock_distance + 1))) - max_dock_distance;
		const Vec2 position = World::align_building(type, around + Vec2{Fixed::from_int(x), Fixed::from_int(y)});
		const std::optional<sim::CellIndex> cell = grid.find_cell(position);
		if (!cell || grid.get_terrain(*cell) != sim::Terrain::Water || !world.can_build_at(type, position)) continue;
		const uint32_t area = grid.get_area(*cell);
		std::size_t cell_count = 0;
		for (sim::CellIndex i = 0; i < grid.get_cell_count(); i++) cell_count += grid.get_area(i) == area ? 1 : 0;
		if (cell_count >= min_water_cell_count) return position;
	}
	return std::nullopt;
}

void ComputerPlayer::sail(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	// ships are slow, so there is no hurry
	if (get_random(turns_between_sailing) != 0 || overview.docks.size() + overview.fishing_boats.size() + overview.warships.size() == 0) return;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::vector<Tech>& techs = world.get_rules().techs;
	const sim::NavGrid& grid = world.get_grid();
	const auto get_water = [&](Vec2 position)
	{
		const std::optional<sim::CellIndex> cell = grid.find_closest_of_kind(position, sim::Terrain::Water);
		return cell ? grid.get_area(*cell) : sim::NavGrid::no_area;
	};
	const auto find_closest = [&](Vec2 position, const auto& condition)
	{
		std::optional<EntityId> closest;
		Fixed closest_distance;
		for (EntityId id = 0; id < entities.size(); id++)
		{
			if (!entities[id].is_alive) continue;
			// the condition can take long
			const Fixed distance = sim::get_length(entities[id].position - position);
			if ((closest && distance >= closest_distance) || !condition(entities[id])) continue;
			closest = id;
			closest_distance = distance;
		}
		return closest;
	};
	const auto find_fish = [&](Vec2 position, uint32_t water)
	{
		return find_closest(position, [&](const Entity& entity)
		{
			const EntityType& type = types[entity.type];
			return type.resource && type.medium == sim::Medium::Water && entity.player == 0 && sim::get_length(entity.position - position) < max_fishing_distance && get_water(entity.position) == water;
		});
	};
	for (const EntityId boat : overview.fishing_boats)
	{
		if (entities[boat].order != Order::Idle) continue;
		if (const std::optional<EntityId> fish = find_fish(entities[boat].position, get_water(entities[boat].position))) commands.push_back(sim::InteractCommand{.player = player, .entities = {boat}, .target = *fish});
	}
	for (const EntityId dock : overview.docks)
	{
		if (!entities[dock].queue.empty()) continue;
		const bool wants_boats = overview.fishing_boats.size() < max_fishing_boat_count && find_fish(entities[dock].position, get_water(entities[dock].position));
		const bool wants_warships = overview.warships.size() < min_fleet_size + world.get_players()[player].epoch / 2;
		std::vector<uint32_t> choices;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (!techs[i].type || !world.is_available(player, techs[i], entities[dock].type) || !can_pay(techs[i])) continue;
			const EntityType& type = types[*techs[i].type];
			if (wants_boats ? type.is_worker : wants_warships && is_soldier(type)) choices.push_back(i);
		}
		if (choices.empty()) continue;
		const uint32_t choice = choices[get_random(uint32_t(choices.size()))];
		commands.push_back(sim::TrainCommand{.player = player, .building = dock, .tech = choice});
		pay(techs[choice]);
	}

	std::vector<EntityId> available;
	for (const EntityId id : overview.warships)
	{
		if (entities[id].order == Order::Idle) available.push_back(id);
	}
	if (available.size() < min_fleet_size) return;
	// ships, and whatever stands close enough to the coast
	const Vec2 fleet = entities[available[0]].position;
	const uint32_t water = get_water(fleet);
	const std::optional<EntityId> goal = find_closest(fleet, [&](const Entity& entity)
	{
		if (!world.are_enemies(player, entity.player)) return false;
		const EntityType& type = types[entity.type];
		if (type.medium == sim::Medium::Water) return get_water(entity.position) == water;
		if (!type.is_building) return false;
		const std::optional<sim::CellIndex> shore = grid.find_closest_in_area(entity.position, water);
		return shore && sim::get_length(grid.get_center(*shore) - entity.position) < max_shelling_distance;
	});
	if (goal) commands.push_back(sim::MoveCommand{.player = player, .entities = available, .target = entities[*goal].position, .attacks = true});
}

void ComputerPlayer::fight(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	if (overview.soldiers.empty()) return;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	const Vec2 town = entities[overview.center.value_or(overview.soldiers[0])].position;
	std::optional<EntityId> intruder;
	std::optional<EntityId> goal;
	Fixed intruder_distance = max_defense_distance;
	Fixed goal_distance;
	bool has_wonder = false;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& entity = entities[id];
		if (!entity.is_alive || !world.are_enemies(player, entity.player)) continue;
		const EntityType& type = types[entity.type];
		const Fixed distance = sim::get_length(entity.position - town);
		if (type.damage > 0 && type.speed > Fixed() && distance < intruder_distance)
		{
			intruder = id;
			intruder_distance = distance;
		}
		// Buildings matter most, and whatever is left in the end.
		Fixed weighted = type.is_building ? distance : distance + Fixed::from_int(1000);
		if (type.is_wonder)
		{
			// otherwise its owner wins
			weighted = distance - Fixed::from_int(1000);
			has_wonder = true;
		}
		if (type.medium == sim::Medium::Land && (!goal || weighted < goal_distance))
		{
			goal = id;
			goal_distance = weighted;
		}
	}
	std::vector<EntityId> available;
	for (const EntityId id : overview.soldiers)
	{
		if (entities[id].order == Order::Idle) available.push_back(id);
	}
	if (intruder)
	{
		if (!available.empty()) commands.push_back(sim::MoveCommand{.player = player, .entities = available, .target = entities[*intruder].position, .attacks = true});
		return;
	}
	const uint32_t usual_wave_size = difficulty == Difficulty::Easy ? 6 + 2 * wave_count : difficulty == Difficulty::Normal ? 10 + 4 * wave_count : 14 + 5 * wave_count;
	// enough against those who are weak already
	uint32_t enemy_count = 0;
	if (goal)
	{
		for (const Entity& entity : entities) enemy_count += entity.is_alive && entity.player == entities[*goal].player && is_soldier(types[entity.type]) ? 1 : 0;
	}
	const uint32_t wave_size = has_wonder ? min_wave_size : std::min(usual_wave_size, std::max(min_wave_size, enemy_count * 2));
	const uint64_t first_attack = (difficulty == Difficulty::Easy ? 12 : difficulty == Difficulty::Normal ? 7 : 5) * ticks_per_minute;
	const uint64_t tick = world.get_tick_count();
	if (!goal || tick < first_attack || available.size() < std::min(wave_size, 60u) || tick < last_attack_tick + ticks_per_minute) return;
	wave_count++;
	last_attack_tick = tick;
	commands.push_back(sim::MoveCommand{.player = player, .entities = available, .target = entities[*goal].position, .attacks = true});
}
} // namespace ai
