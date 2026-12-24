#include "ai/computer_player.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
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
constexpr std::array<uint32_t, sim::resource_count> usual_gatherer_weights{36, 26, 6, 18, 14, 14, 14, 14, 14};
// a resource is scarce below the first amount, and there is plenty of it above the second one
constexpr uint32_t scarce_amount = 100;
constexpr uint32_t plentiful_amount = 1000;
// it builds a storage when the way from a resource to the closest one is longer
constexpr Fixed max_storage_distance = Fixed::from_int(11);
constexpr uint32_t food_for_worker = 50;
// from one resource to another in a turn
constexpr int max_moved_workers = 3;
constexpr uint32_t min_worker_count = 14;
constexpr uint32_t max_robotic_farm_count = 8;
// each feeds one worker
constexpr uint32_t max_farm_count = 24;
// more of them don't raise the morale any further
constexpr uint32_t max_house_count = 5;
// it improves only types that it has at least this many of
constexpr uint32_t min_count_to_improve = 5;
constexpr uint32_t min_wave_size = 6;
constexpr std::size_t soldiers_per_transport = 15;
// transports don't wait any longer for those who can't get to them
constexpr uint64_t max_boarding_ticks = 45 * sim::ticks_per_second;
constexpr uint32_t dock_priority = 28;
constexpr uint32_t dock_priority_on_islands = 55;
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

// has powers, but can't fight, such as a prophet
bool is_caster(const EntityType& type)
{
	return type.speed > Fixed() && !type.powers.empty() && type.damage == 0 && !type.is_worker && type.medium == sim::Medium::Land;
}

// what most things cost, first of all workers
std::size_t get_main_resource(const sim::Rules& rules)
{
	return std::size_t(rules.is_unused[std::size_t(Resource::Food)] ? Resource::Wood : Resource::Food);
}

// of the land that somebody stands on
uint32_t get_land_area(const World& world, Vec2 position)
{
	const std::optional<sim::CellIndex> cell = world.get_grid().find_closest_of_kind(position, sim::Terrain::Land);
	return cell ? world.get_grid().get_area(*cell) : sim::NavGrid::no_area;
}

// such as swordsmen among tanks, which are only there for whoever wants them
bool is_outdated(const World& world, sim::PlayerId player, const Tech& tech)
{
	return world.get_players()[player].epoch > tech.last_epoch;
}

bool trains_soldiers(const World& world, uint32_t type, sim::PlayerId player)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	return std::ranges::any_of(techs, [&](const Tech& tech) { return tech.type && !is_outdated(world, player, tech) && is_soldier(world.get_rules().types[*tech.type]) && world.get_rules().types[*tech.type].medium == sim::Medium::Land && world.is_available(player, uint32_t(&tech - techs.data()), type); });
}

bool offers_research(const World& world, uint32_t type, sim::PlayerId player)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	return std::ranges::any_of(techs, [&](const Tech& tech) { return tech.research && world.is_available(player, uint32_t(&tech - techs.data()), type); });
}

bool trains_workers(const World& world, uint32_t type, sim::PlayerId player)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	return std::ranges::any_of(techs, [&](const Tech& tech) { return tech.type && world.get_rules().types[*tech.type].is_worker && world.get_rules().types[*tech.type].medium == sim::Medium::Land && world.is_available(player, uint32_t(&tech - techs.data()), type); });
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
	// In a mission, its script says who plays and who attacks when.
	if (world.get_script() && !world.get_script_state().players[player].is_active) return commands;
	const bool is_mission = world.get_script() && (!world.get_mission() || world.get_script_state().players[player].is_peaceful);

	budget = world.get_players()[player].resources;
	if (world.get_players()[player].epoch != known_epoch)
	{
		known_epoch = world.get_players()[player].epoch;
		last_epoch_tick = tick;
	}
	learn_roles(world);
	if (!world.get_script()) take_over(world, commands);
	Overview overview = look_around(world);
	train_workers(world, overview, commands);
	if (!is_mission) advance(world, overview, commands);
	upgrade(world, overview, commands);
	build(world, overview, commands);
	build_walls(world, overview, commands);
	rebalance(world, overview);
	assign_workers(world, overview, commands);
	train_aircraft(world, overview, commands);
	train_traders(world, overview, commands);
	train_casters(world, overview, commands);
	train_soldiers(world, overview, commands);
	improve_soldiers(world, overview, commands);
	if (is_mission) return commands;
	sail(world, overview, commands);
	fly(world, overview, commands);
	fight(world, overview, commands);
	trade(world, overview, commands);
	use_abilities(world, overview, commands);
	use_powers(world, overview, commands);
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
		if (!entity.is_alive || (entity.is_reserved && entity.player == player)) continue;
		const EntityType& type = types[entity.type];
		if (is_aircraft(type))
		{
			if (entity.player == player) overview.aircraft.push_back(id);
			else if (world.are_enemies(player, entity.player)) overview.enemy_aircraft_count++;
			continue;
		}
		if (!entity.is_on_map() || entity.player != player) continue;
		if (type.is_building)
		{
			overview.building_counts[entity.type]++;
			if (type.is_wall || type.is_gate)
			{
				(entity.ticks_to_build > 0 ? overview.unfinished_walls : overview.walls).push_back(id);
				continue;
			}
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
		else if (type.capacity > 0 && type.medium == sim::Medium::Water) overview.transports.push_back(id);
		else if (is_soldier(type)) (type.medium == sim::Medium::Water ? overview.warships : overview.soldiers).push_back(id);
	}
	std::optional<EntityId> resident = overview.center;
	if (!resident && !overview.workers.empty()) resident = overview.workers[0];
	if (!resident && !overview.soldiers.empty()) resident = overview.soldiers[0];
	if (!resident) return overview;
	// where most workers are, as some places in a town can be cut off by its buildings
	std::map<uint32_t, uint32_t> worker_counts;
	for (const EntityId id : overview.workers) worker_counts[get_land_area(world, entities[id].position)]++;
	if (worker_counts.empty()) overview.home_area = get_land_area(world, entities[*resident].position);
	else overview.home_area = std::ranges::max_element(worker_counts, {}, [](const auto& count) { return count.second; })->first;
	const auto at_home = std::ranges::find_if(overview.workers, [&](EntityId id) { return get_land_area(world, entities[id].position) == overview.home_area; });
	if (at_home != overview.workers.end()) resident = *at_home;
	const auto is_target = [&](const Entity& entity) { return entity.is_on_map() && world.are_enemies(player, entity.player) && types[entity.type].medium == sim::Medium::Land; };
	const std::optional<uint32_t> area = world.find_reachable_area(entities[*resident]);
	overview.needs_transports = std::ranges::any_of(entities, is_target) && std::ranges::none_of(entities, [&](const Entity& entity) { return is_target(entity) && world.can_reach_from(entities[*resident], area, entity.position, world.get_type(entity).size); });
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
	// what the next epoch costs comes on top
	const std::size_t resource_count = world.get_rules().resource_count;
	std::fill(weights.begin() + std::ptrdiff_t(resource_count), weights.end(), 0u);
	// whatever takes the place of food is needed as much, too
	if (const std::size_t main = get_main_resource(world.get_rules()); main != std::size_t(Resource::Food)) weights[main] += std::exchange(weights[std::size_t(Resource::Food)], 0u);
	sim::Resources goals;
	goals.fill(plentiful_amount);
	const uint32_t epoch = world.get_players()[player].epoch;
	for (const Tech& tech : world.get_rules().techs)
	{
		if (!tech.advances_epoch() || tech.first_epoch != epoch || epoch >= world.get_rules().last_epoch) continue;
		for (std::size_t i = 0; i < resource_count; i++) goals[i] += tech.costs[i];
		break;
	}
	for (std::size_t i = 0; i < resource_count; i++)
	{
		// a little before it is needed
		if (!world.get_rules().is_needed(i, epoch) && !world.get_rules().is_needed(i, epoch + 1))
		{
			weights[i] = 0;
			continue;
		}
		const uint32_t amount = world.get_players()[player].resources[i];
		// nothing needs much stone
		if (amount < scarce_amount && Resource(i) != Resource::Stone) weights[i] *= 3;
		else if (amount < goals[i]) weights[i] *= 2;
		// others can do more somewhere else
		else if (amount > 4 * goals[i]) weights[i] = 0;
		else if (amount > 2 * goals[i]) weights[i] /= 4;
	}
	// with only two of them, who has a lot of one could have had more of the other
	const std::size_t main = get_main_resource(world.get_rules());
	const sim::Resources& stock = world.get_players()[player].resources;
	if (main != std::size_t(Resource::Food) && stock[main] < 3 * scarce_amount)
	{
		for (std::size_t i = 0; i < resource_count; i++)
		{
			if (i != main && stock[i] > plentiful_amount / 2) weights[i] /= 4;
		}
	}
	// machines do it
	if (std::ranges::any_of(world.get_entities(), [&](const Entity& entity) { return entity.is_alive && entity.player == player && world.get_type(entity).ticks_per_food > 0; })) weights[std::size_t(Resource::Food)] = 0;
	return weights;
}

bool ComputerPlayer::can_pay(const World& world, const Tech& tech) const
{
	return std::ranges::equal(world.get_costs(player, tech), budget, std::less_equal());
}

void ComputerPlayer::pay(const World& world, const Tech& tech)
{
	const sim::Resources costs = world.get_costs(player, tech);
	for (std::size_t i = 0; i < sim::resource_count; i++) budget[i] -= costs[i];
}

void ComputerPlayer::use_abilities(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	constexpr Fixed danger_distance = Fixed::from_int(14);
	constexpr Fixed bomb_distance = Fixed::from_int(2);
	constexpr uint32_t plenty = 1500;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	std::vector<EntityId> users;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		if (entities[id].player == player && world.can_use_ability(entities[id])) users.push_back(id);
	}
	if (users.empty()) return;
	const auto is_enemy = [&](const Entity& entity) { return entity.is_on_map() && !entity.is_hidden && world.are_enemies(player, entity.player); };
	const bool is_in_danger = overview.center && std::ranges::any_of(entities, [&](const Entity& entity) { return is_enemy(entity) && is_soldier(types[entity.type]) && sim::get_length(entity.position - entities[*overview.center].position) < danger_distance; });
	for (const EntityId id : users)
	{
		const Entity& entity = entities[id];
		std::optional<Vec2> target;
		switch (world.get_type(entity).skills.ability)
		{
		case sim::Ability::None: break;
		case sim::Ability::Frenzy:
			if (entity.order == Order::Attack && entity.ticks_until_attack > 0) target = entity.position;
			break;
		// one at a time, as somebody has to work
		case sim::Ability::Draft:
			if (is_in_danger && overview.workers.size() > min_worker_count) target = entity.position;
			break;
		case sim::Ability::PlantBomb:
			if (std::ranges::any_of(entities, [&](const Entity& other) { return is_enemy(other) && types[other.type].is_building && world.get_distance(entity, other) < bomb_distance; })) target = entity.position;
			break;
		case sim::Ability::LaunchMissile:
		{
			// the middle of a town
			const auto center = std::ranges::find_if(entities, [&](const Entity& other) { return is_enemy(other) && types[other.type].is_building && std::ranges::all_of(types[other.type].accepts, std::identity()); });
			if (center != entities.end()) target = center->position;
			break;
		}
		case sim::Ability::Cloak:
			if (is_in_danger) target = entity.position;
			break;
		case sim::Ability::Hurry:
			if (is_in_danger || std::ranges::min(std::span(budget).first(world.get_rules().resource_count)) > plenty) target = entity.position;
			break;
		case sim::Ability::DropTroops:
		{
			// only a full plane, and if it can pay for all of them
			constexpr uint32_t enough = 600;
			constexpr Fixed drop_distance = Fixed::from_int(20);
			if (entity.order != Order::Idle || entity.attacks_left < world.get_type(entity).ammunition || std::min(budget[std::size_t(sim::Resource::Food)], budget[std::size_t(sim::Resource::Iron)]) < enough) break;
			const auto center = std::ranges::find_if(entities, [&](const Entity& other) { return is_enemy(other) && types[other.type].is_building && std::ranges::all_of(types[other.type].accepts, std::identity()); });
			if (center == entities.end()) break;
			// on its side of the town, outside of the reach of most that shoots at planes
			const Vec2 place = center->position + sim::normalize(entity.position - center->position) * drop_distance;
			const std::optional<sim::CellIndex> cell = world.get_grid().find_cell(place);
			if (cell && world.get_grid().get_terrain(*cell) == sim::Terrain::Land) target = place;
			break;
		}
		// it doesn't build any
		case sim::Ability::Teleport: break;
		}
		if (!target) continue;
		commands.push_back(sim::AbilityCommand{.player = player, .entities = {id}, .target = *target});
		if (world.get_type(entity).skills.ability == sim::Ability::Draft) break;
	}
}

std::optional<Vec2> ComputerPlayer::find_power_target(const World& world, const Overview& overview, EntityId user, uint32_t power_index) const
{
	using Kind = sim::Power::Kind;
	constexpr Fixed usual_distance = Fixed::from_int(14);
	// with an army that attacks, or for ships
	constexpr Fixed far_distance = Fixed::from_int(30);
	const std::span<const Entity> entities = world.get_entities();
	const sim::Power& power = world.get_rules().powers[power_index];
	const Entity& entity = entities[user];
	const auto is_around = [&](Vec2 place, const Entity& other, Fixed distance) { return sim::get_length(other.position - place) <= distance; };
	const auto is_enemy_soldier = [&](const Entity& other) { return other.is_on_map() && !other.is_hidden && world.are_enemies(player, other.player) && is_soldier(world.get_type(other)); };
	std::size_t min_count = 3;
	Fixed distance = usual_distance;
	switch (power.kind)
	{
	case Kind::BattleCry:
	case Kind::Shield:
	{
		const auto enemy_count = std::ranges::count_if(entities, [&](const Entity& other) { return is_enemy_soldier(other) && is_around(entity.position, other, power.radius); });
		const auto friend_count = std::ranges::count_if(overview.soldiers, [&](EntityId id) { return entities[id].is_on_map() && is_around(entity.position, entities[id], power.radius); });
		return enemy_count >= 3 && friend_count >= 3 ? std::optional(entity.position) : std::nullopt;
	}
	case Kind::Rally:
	{
		const auto hurt_count = std::ranges::count_if(overview.soldiers, [&](EntityId id) { return entities[id].is_on_map() && entities[id].hit_points < world.get_type(entities[id]).hit_points * 3 / 4 && is_around(entity.position, entities[id], power.radius); });
		return hurt_count >= 3 ? std::optional(entity.position) : std::nullopt;
	}
	case Kind::Construction:
	{
		const bool has_foundation = std::ranges::any_of(overview.unfinished_buildings, [&](EntityId id) { return is_around(entity.position, entities[id], power.radius); });
		return has_foundation ? std::optional(entity.position) : std::nullopt;
	}
	case Kind::Mobilization:
	{
		const auto busy_count = std::ranges::count_if(entities, [&](const Entity& other) { return other.is_alive && other.player == player && !other.queue.empty() && world.get_rules().techs[other.queue[0]].type && is_around(entity.position, other, power.radius); });
		return busy_count >= 2 ? std::optional(entity.position) : std::nullopt;
	}
	case Kind::Sabotage:
	case Kind::Theft:
		min_count = 1;
		distance = far_distance;
		break;
	// it has no use for it
	case Kind::Teleport: return std::nullopt;
	case Kind::Plague:
	case Kind::NanoVirus:
	case Kind::Malaria:
	case Kind::TimeWarp: break;
	case Kind::AntiMatterStorm: distance = far_distance; break;
	case Kind::Hurricane:
		min_count = 2;
		distance = far_distance;
		break;
	case Kind::Firestorm:
	case Kind::Earthquake:
	case Kind::Volcano:
	case Kind::MeteorStorm:
	{
		// it doesn't go to a town alone
		const bool has_company = std::ranges::any_of(overview.soldiers, [&](EntityId id) { return entities[id].is_on_map() && entities[id].order == Order::Attack && is_around(entity.position, entities[id], far_distance); });
		if (has_company) distance = far_distance;
		break;
	}
	}
	std::vector<EntityId> victims;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& other = entities[id];
		const EntityType& type = world.get_rules().types[other.type];
		if (!other.is_on_map() || other.is_hidden || type.hit_points == 0 || type.is_animal || !world.are_enemies(player, other.player) || !is_around(entity.position, other, distance)) continue;
		if (power.victims.empty() ? type.is_building : !power.victims[other.type]) continue;
		victims.push_back(id);
	}
	// where the most of them are
	std::optional<Vec2> best;
	for (const EntityId id : victims)
	{
		const Vec2 place = entities[id].position;
		const std::size_t count = std::size_t(std::ranges::count_if(victims, [&](EntityId other) { return is_around(place, entities[other], power.radius + Fixed::from_int(1)); }));
		if (count < min_count || !world.can_use_power_at(player, power_index, place)) continue;
		min_count = count + 1;
		best = place;
	}
	return best;
}

void ComputerPlayer::use_powers(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	if (world.get_rules().powers.empty()) return;
	for (EntityId id = 0; id < world.get_entities().size(); id++)
	{
		const Entity& entity = world.get_entities()[id];
		if (entity.player != player || !entity.is_on_map() || entity.order == Order::UsePower) continue;
		// another one each time
		const std::vector<uint32_t>& powers = world.get_type(entity).powers;
		if (powers.empty()) continue;
		const uint32_t first = get_random(uint32_t(powers.size()));
		for (std::size_t i = 0; i < powers.size(); i++)
		{
			const uint32_t power = powers[(first + i) % powers.size()];
			if (!world.can_use_power(entity, power)) continue;
			const std::optional<Vec2> target = find_power_target(world, overview, id, power);
			if (!target) continue;
			commands.push_back(sim::PowerCommand{.player = player, .entities = {id}, .power = power, .target = *target});
			break;
		}
	}
}

// turns what it has too much of into gold, and gold into what it lacks
void ComputerPlayer::take_over(const World& world, std::vector<Command>& commands) const
{
	const std::span<const Entity> entities = world.get_entities();
	std::vector<EntityId> locked_gates;
	std::vector<EntityId> others;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.player != player) continue;
		const EntityType& type = world.get_type(entity);
		if (type.is_gate && entity.is_locked) locked_gates.push_back(id);
		if (is_soldier(type) && entity.stance != sim::Stance::Guard) others.push_back(id);
		// it doesn't use those that fly
		if (type.medium == sim::Medium::Air && type.hangar_capacity == 0 && !entity.passengers.empty() && entity.order == Order::Idle) commands.push_back(sim::UnloadCommand{.player = player, .entities = {id}, .target = entity.position});
	}
	if (!locked_gates.empty()) commands.push_back(sim::LockCommand{.player = player, .entities = std::move(locked_gates), .is_locked = false});
	if (!others.empty()) commands.push_back(sim::StanceCommand{.player = player, .entities = std::move(others), .stance = sim::Stance::Guard});
}

void ComputerPlayer::trade(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	constexpr uint32_t plenty = 1500;
	constexpr uint32_t little = 300;
	constexpr std::size_t gold = std::size_t(sim::Resource::Gold);
	const auto market = std::ranges::find_if(overview.buildings, [&](EntityId id) { return world.get_rules().types[world.get_entities()[id].type].is_market; });
	if (market == overview.buildings.end()) return;
	const auto resources = std::span(budget).first(world.get_rules().resource_count);
	const std::array<bool, sim::resource_count>& is_unused = world.get_rules().is_unused;
	// what nobody needs is neither
	const auto most = std::ranges::max_element(resources, {}, [&](const uint32_t& amount) { return is_unused[std::size_t(&amount - resources.data())] ? 0 : amount; });
	const auto least = std::ranges::min_element(resources, {}, [&](const uint32_t& amount) { return is_unused[std::size_t(&amount - resources.data())] ? UINT32_MAX : amount; });
	const uint32_t resource = uint32_t(most - resources.begin());
	if (budget[gold] < plenty && resource != gold && *most > plenty) commands.push_back(sim::ExchangeCommand{.player = player, .market = *market, .resource = resource, .is_sale = true});
	else if (budget[gold] > little + sim::gold_per_purchase && *least < little) commands.push_back(sim::ExchangeCommand{.player = player, .market = *market, .resource = uint32_t(least - resources.begin()), .is_sale = false});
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
			if (!world.is_available(player, uint32_t(i), building.type) || !can_pay(world, techs[i])) continue;
			commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
			pay(world, techs[i]);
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
		if (!techs[i].advances_epoch()) continue;
		for (const EntityId id : overview.buildings)
		{
			const Entity& building = world.get_entities()[id];
			if (!world.is_available(player, uint32_t(i), building.type)) continue;
			if (std::ranges::contains(building.queue, i)) return;
			if (can_pay(world, techs[i]))
			{
				commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
				pay(world, techs[i]);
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

// One at a time: research, and upgrades of the soldiers that it trains and of what it has.
void ComputerPlayer::upgrade(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::span<const Entity> entities = world.get_entities();
	const auto is_upgrade = [&](uint32_t tech) { return !techs[tech].upgrades.empty() || techs[tech].research; };
	if (std::ranges::any_of(overview.buildings, [&](EntityId id) { return std::ranges::any_of(entities[id].queue, is_upgrade); })) return;
	const auto has_type = [&](uint32_t type) { return std::ranges::any_of(entities, [&](const Entity& entity) { return entity.is_alive && entity.player == player && entity.type == type; }); };
	const auto is_useful_research = [&](uint32_t index)
	{
		const sim::Research& research = world.get_rules().research[index];
		return research.types.empty() || std::ranges::any_of(research.types, [&](const auto& change) { return has_type(change.first); });
	};
	const auto is_useful = [&](const sim::Upgrade& upgrade)
	{
		const EntityType& type = world.get_rules().types[upgrade.new_type];
		return (is_soldier(type) && type.medium == sim::Medium::Land && !type.is_unique) || has_type(upgrade.old_type);
	};
	for (const EntityId id : overview.buildings)
	{
		if (!entities[id].queue.empty()) continue;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (!is_upgrade(i) || is_outdated(world, player, techs[i]) || !world.is_available(player, uint32_t(i), entities[id].type) || !can_pay(world, techs[i])) continue;
			if (techs[i].research ? !is_useful_research(*techs[i].research) : std::ranges::none_of(techs[i].upgrades, is_useful)) continue;
			commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
			pay(world, techs[i]);
			return;
		}
	}
}

void ComputerPlayer::build(const World& world, Overview& overview, std::vector<Command>& commands)
{
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::span<const Entity> entities = world.get_entities();
	const auto take_worker = [&](Vec2 position, const auto& can_get_there) -> std::optional<EntityId>
	{
		const bool has_idle = std::ranges::any_of(overview.idle_workers, can_get_there);
		std::vector<EntityId>& candidates = has_idle ? overview.idle_workers : overview.workers;
		std::optional<EntityId> closest;
		Fixed closest_distance;
		for (const EntityId id : candidates)
		{
			if (entities[id].order == Order::Build) continue;
			const Fixed distance = sim::get_length(entities[id].position - position);
			if ((closest && distance >= closest_distance) || !can_get_there(id)) continue;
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
	std::size_t unfinished_count = 0;
	for (const EntityId id : overview.unfinished_buildings)
	{
		const auto can_get_there = [&](EntityId worker) { return world.can_reach(entities[worker], entities[id]); };
		// some can't be reached anymore
		if (std::ranges::none_of(overview.workers, can_get_there)) continue;
		unfinished_count++;
		const bool has_builder = std::ranges::any_of(entities, [&](const Entity& entity) { return entity.is_on_map() && entity.player == player && entity.order == Order::Build && entity.target == id; });
		if (has_builder) continue;
		if (const std::optional<EntityId> worker = take_worker(entities[id].position, can_get_there)) commands.push_back(sim::InteractCommand{.player = player, .entities = {*worker}, .target = id});
	}
	if (overview.workers.empty() || unfinished_count >= 2) return;
	if (build_storage(world, overview, commands)) return;

	const uint32_t worker_type = entities[overview.workers[0]].type;
	const Vec2 town = entities[overview.center.value_or(overview.workers[0])].position;
	// the first thing that is missing; how many are enough depends on what it is for
	const uint32_t epoch = world.get_players()[player].epoch;
	uint32_t military_count = 0;
	uint32_t farm_count = 0;
	uint32_t tower_count = 0;
	uint32_t anti_air_count = 0;
	uint32_t hangar_count = 0;
	for (uint32_t type = 0; type < types.size(); type++)
	{
		if (overview.building_counts[type] == 0) continue;
		// centers only train heroes
		if (trains_soldiers(world, type, player) && !std::ranges::all_of(types[type].accepts, std::identity())) military_count += overview.building_counts[type];
		if (types[type].resource || types[type].ticks_per_food > 0) farm_count += overview.building_counts[type];
		if (roles[type] == Role::AntiAir) anti_air_count += overview.building_counts[type];
		else if (types[type].damage > 0 || types[type].converts) tower_count += overview.building_counts[type];
		if (types[type].hangar_capacity > 0) hangar_count += overview.building_counts[type];
	}
	const bool has_plenty = world.get_players()[player].resources[get_main_resource(world.get_rules())] > 2 * plentiful_amount;
	const uint32_t military_goal = std::min((has_plenty ? 3 : 1) + uint32_t(world.get_tick_count() / (4 * ticks_per_minute)), difficulty == Difficulty::Easy ? 3u : difficulty == Difficulty::Normal ? 6u : 9u);
	std::optional<uint32_t> best;
	std::optional<Vec2> dock_place;
	// such as on planets
	const bool needs_farms = !world.get_rules().is_unused[std::size_t(Resource::Food)] && farm_count < 2 && std::ranges::none_of(entities, [&](const Entity& entity) { return entity.is_alive && entity.player == 0 && types[entity.type].resource == sim::Resource::Food; });
	// with plenty of food, soldiers come first
	const uint32_t farm_goal = has_plenty ? 2 : std::min(4 + epoch * 3, max_farm_count);
	const bool looks_for_dock = get_random(turns_between_sailing) == 0;
	constexpr uint32_t turns_between_claims = 12;
	const bool looks_for_territory = world.has_territories() && get_random(turns_between_claims) == 0;
	std::optional<Vec2> territory_place;
	uint32_t best_priority = 0;
	for (uint32_t i = 0; i < techs.size(); i++)
	{
		if (!techs[i].type || !types[*techs[i].type].is_building || !world.is_available(player, uint32_t(i), worker_type)) continue;
		const EntityType& type = types[*techs[i].type];
		const uint32_t count = overview.building_counts[*techs[i].type];
		uint32_t priority = 0;
		if (type.medium != sim::Medium::Land)
		{
			const uint32_t usual_priority = overview.needs_transports ? dock_priority_on_islands : dock_priority;
			const bool is_time = military_count > (overview.needs_transports ? 0u : 1u);
			if (overview.docks.empty() && is_time && !dock_place && looks_for_dock && can_pay(world, techs[i]) && best_priority < usual_priority) dock_place = find_dock_place(world, type, town, overview.home_area);
			if (dock_place) priority = usual_priority;
		}
		else if (roles[*techs[i].type] == Role::AntiAir) priority = anti_air_count < get_anti_air_goal(overview) ? 45 : 0;
		else if (type.hangar_capacity > 0) priority = hangar_count >= get_hangar_goal() || military_count < 3 ? 0 : hangar_count == 0 ? 40 : 22;
		else if (type.claims_territory && overview.center && world.has_territories())
		{
			// not before there is somebody to defend them, and one after the other
			const bool is_time = military_count > 0 && count < 2 + epoch / 2 && overview.unfinished_buildings.empty();
			if (is_time && !territory_place && looks_for_territory && can_pay(world, techs[i])) territory_place = find_territory_place(world, type, town, overview.home_area);
			if (territory_place) priority = 55;
		}
		else if (!overview.center && std::ranges::all_of(type.accepts, std::identity()) && trains_workers(world, *techs[i].type, player)) priority = 100;
		else if (trains_soldiers(world, *techs[i].type, player) && !std::ranges::all_of(type.accepts, std::identity()))
		{
			// one of each kind first
			if (military_count < military_goal) priority = count == 0 ? 60 : 30;
		}
		else if ((type.resource || type.ticks_per_food > 0) && farm_count < (type.ticks_per_food > 0 ? max_robotic_farm_count : farm_goal)) priority = needs_farms ? 70 : 50;
		else if (type.is_market && count == 0 && military_count > 0) priority = 35;
		// the other end of a trade route
		else if (type.is_market && count == 1 && military_count > 2 && difficulty != Difficulty::Easy && std::ranges::any_of(types, [](const EntityType& other) { return other.gold_per_trip > 0; })) priority = 22;
		else if (type.is_house && count < max_house_count && military_count > 0) priority = 25;
		else if ((type.damage > 0 || type.converts) && !type.replaces_walls && tower_count < epoch) priority = 20;
		else if (type.skills.ability == sim::Ability::LaunchMissile && count == 0 && military_count > 0) priority = 18;
		else if (count == 0 && std::ranges::any_of(type.auras, [](const sim::Aura& aura) { return aura.kind == sim::Aura::Kind::Healing; })) priority = 15;
		else if (count == 0 && military_count > 0 && offers_research(world, *techs[i].type, player)) priority = 12;
		if (priority == 0 || priority < best_priority || (priority == best_priority && get_random(2) == 0)) continue;
		best = i;
		best_priority = priority;
	}
	if (!best || !can_pay(world, techs[*best])) return;
	const bool is_dock = types[*techs[*best].type].medium != sim::Medium::Land;
	const bool claims = types[*techs[*best].type].claims_territory && territory_place;
	std::optional<Vec2> place = is_dock ? dock_place : claims ? territory_place : std::nullopt;
	if (!is_dock && !claims)
	{
		const EntityType& type = types[*techs[*best].type];
		const auto market = type.is_market ? std::ranges::find_if(overview.buildings, [&](EntityId id) { return types[entities[id].type].is_market; }) : overview.buildings.end();
		if (market == overview.buildings.end()) place = find_place(world, type, town, min_town_radius, overview.home_area);
		// as far away from the first one as the town allows
		for (int attempt = 0; attempt < 8 && market != overview.buildings.end(); attempt++)
		{
			constexpr int64_t min_radius = 14;
			const std::optional<Vec2> other = find_place(world, type, town, min_radius, overview.home_area);
			const auto get_gap = [&](Vec2 position) { return sim::get_length(position - entities[*market].position); };
			if (other && (!place || get_gap(*other) > get_gap(*place))) place = other;
		}
	}
	if (!place) return;
	const std::optional<EntityId> worker = take_worker(*place, [&](EntityId id) { return get_land_area(world, entities[id].position) == overview.home_area; });
	if (!worker) return;
	commands.push_back(sim::BuildCommand{.player = player, .entities = {*worker}, .tech = *best, .position = *place});
	pay(world, techs[*best]);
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
			const auto accepts = [&](EntityId id) { return types[entities[id].type].accepts[i]; };
			// without any, they stand around with a full hand
			const bool has_storage = std::ranges::any_of(overview.buildings, accepts) || std::ranges::any_of(overview.unfinished_buildings, accepts);
			if (!types[resource.type].resource || (entities[worker].is_returning && has_storage)) continue;
			const auto is_close = [&](EntityId id) { return types[entities[id].type].accepts[i] && sim::get_length(entities[id].position - resource.position) < max_storage_distance; };
			if (std::ranges::any_of(overview.buildings, is_close) || std::ranges::any_of(overview.unfinished_buildings, is_close)) continue;
			std::optional<uint32_t> cheapest;
			const auto get_cost = [&](uint32_t tech) { return std::ranges::fold_left(world.get_costs(player, techs[tech]), 0u, std::plus()); };
			for (uint32_t tech = 0; tech < techs.size(); tech++)
			{
				if (!techs[tech].type || !types[*techs[tech].type].is_building || !types[*techs[tech].type].accepts[i] || types[*techs[tech].type].medium != sim::Medium::Land) continue;
				if (world.is_available(player, uint32_t(tech), entities[worker].type) && (!cheapest || get_cost(tech) < get_cost(*cheapest))) cheapest = tech;
			}
			if (!cheapest || !can_pay(world, techs[*cheapest])) return false;
			const std::optional<Vec2> place = find_place(world, types[*techs[*cheapest].type], resource.position, 2, get_land_area(world, entities[worker].position));
			// in the territory of somebody else, it can only be too far away
			if (!place || (world.has_territories() && sim::get_length(*place - resource.position) >= max_storage_distance)) continue;
			commands.push_back(sim::BuildCommand{.player = player, .entities = {worker}, .tech = *cheapest, .position = *place});
			pay(world, techs[*cheapest]);
			std::erase(overview.workers, worker);
			std::erase(overview.gatherers[i], worker);
			return true;
		}
	}
	return false;
}

std::optional<Vec2> ComputerPlayer::find_territory_place(const World& world, const EntityType& type, Vec2 town, uint32_t area)
{
	constexpr Fixed max_distance = Fixed::from_int(80);
	const std::vector<EntityType>& types = world.get_rules().types;
	std::optional<Vec2> closest;
	Fixed closest_distance = max_distance;
	for (const Entity& entity : world.get_entities())
	{
		const std::optional<Resource> resource = types[entity.type].resource;
		if (!entity.is_alive || entity.player != 0 || !resource || *resource == Resource::Wood || *resource == Resource::Food) continue;
		const Fixed distance = sim::get_length(entity.position - town);
		if (distance >= closest_distance || world.check_territory(player, type, entity.position) != World::TerritoryCheck::Allowed) continue;
		closest = entity.position;
		closest_distance = distance;
	}
	constexpr int64_t min_radius = 4;
	return closest ? find_place(world, type, *closest, min_radius, area) : std::nullopt;
}

std::optional<Vec2> ComputerPlayer::find_place(const World& world, const EntityType& type, Vec2 around, int64_t min_radius, uint32_t area)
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
			const std::optional<sim::CellIndex> cell = world.get_grid().find_cell(position);
			if (cell && world.get_grid().get_area(*cell) == area && world.can_build_at(wide_type, position) && world.check_territory(player, type, position) == World::TerritoryCheck::Allowed) return position;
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
	for (int moved = 0; moved < max_moved_workers; moved++)
	{
		std::size_t most = 0;
		int64_t lowest_surplus = get_surplus(0);
		for (std::size_t i = 1; i < sim::resource_count; i++)
		{
			if (get_surplus(i) > get_surplus(most)) most = i;
			lowest_surplus = std::min(lowest_surplus, get_surplus(i));
		}
		if (get_surplus(most) < 2 * int64_t(total_weight) || lowest_surplus > -2 * int64_t(total_weight)) return;
		// what they carry would be lost
		const auto worker = std::ranges::find_if(overview.gatherers[most], [&](EntityId id) { return world.get_entities()[id].carried_amount == 0 && !std::ranges::contains(overview.idle_workers, id); });
		if (worker == overview.gatherers[most].end()) return;
		overview.idle_workers.push_back(*worker);
		overview.gatherer_counts[most]--;
	}
}

void ComputerPlayer::assign_workers(const World& world, Overview& overview, std::vector<Command>& commands)
{
	if (overview.idle_workers.empty()) return;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	// Those in one place at a time, as others may not get to the same resources. Nobody waits for somebody who is locked in.
	const auto get_area = [&](EntityId id) { return get_land_area(world, entities[id].position); };
	const bool has_home = std::ranges::any_of(overview.idle_workers, [&](EntityId id) { return get_area(id) == overview.home_area; });
	const uint32_t area = has_home ? overview.home_area : get_area(overview.idle_workers[get_random(uint32_t(overview.idle_workers.size()))]);
	std::erase_if(overview.idle_workers, [&](EntityId id) { return get_area(id) != area; });
	const std::array<uint32_t, sim::resource_count> gatherer_weights = get_gatherer_weights(world);
	const Vec2 town = entities[overview.center.value_or(overview.idle_workers[0])].position;
	// with room for more, the closest ones to the town first
	struct Source
	{
		Fixed distance;
		EntityId id;
		uint32_t room;
	};
	std::array<std::vector<Source>, sim::resource_count> sources;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& entity = entities[id];
		const EntityType& type = types[entity.type];
		if (!type.resource || !entity.is_alive || entity.ticks_to_build > 0 || type.medium != sim::Medium::Land || (entity.player != 0 && entity.player != player)) continue;
		std::vector<Source>& others = sources[std::size_t(*type.resource)];
		const Fixed distance = sim::get_length(entity.position - town);
		// one with endless room is enough
		if (distance >= max_resource_distance || std::ranges::any_of(others, [&](const Source& other) { return other.room == UINT32_MAX && other.distance <= distance; })) continue;
		const uint32_t worker_count = type.max_workers > 0 ? world.count_workers(id) : 0;
		if ((type.max_workers > 0 && worker_count >= type.max_workers) || !world.can_reach(entities[overview.idle_workers[0]], entity)) continue;
		// others may defend theirs, and there is no storage
		constexpr Fixed foreign_distance = Fixed::from_int(12);
		const std::optional<uint32_t> territory = world.get_territory(entity.position);
		const bool is_foreign = territory && world.get_territory_owners()[*territory] != player;
		others.push_back({.distance = is_foreign ? distance + foreign_distance : distance, .id = id, .room = type.max_workers > 0 ? type.max_workers - worker_count : UINT32_MAX});
	}
	for (std::vector<Source>& others : sources) std::ranges::stable_sort(others, {}, &Source::distance);
	for (const EntityId worker : overview.idle_workers)
	{
		std::optional<std::size_t> best;
		for (std::size_t i = 0; i < sim::resource_count; i++)
		{
			if (sources[i].empty()) continue;
			// the fewest workers for how much it matters
			if (!best || (overview.gatherer_counts[i] + 1) * gatherer_weights[*best] < (overview.gatherer_counts[*best] + 1) * gatherer_weights[i]) best = i;
		}
		if (!best) return;
		overview.gatherer_counts[*best]++;
		Source& source = sources[*best].front();
		commands.push_back(sim::InteractCommand{.player = player, .entities = {worker}, .target = source.id});
		if (source.room != UINT32_MAX && --source.room == 0) sources[*best].erase(sources[*best].begin());
	}
	overview.idle_workers.clear();
}

// How much a soldier does for its price against these enemies: twice as many are four times as strong, so the price counts twice.
uint64_t ComputerPlayer::get_worth(const World& world, const Tech& tech, const std::map<uint32_t, uint32_t>& enemy_counts) const
{
	const sim::Rules& rules = world.get_rules();
	const EntityType& type = rules.types[*tech.type];
	uint64_t percentages = 0;
	uint64_t count = 0;
	for (const auto& [enemy, enemy_count] : enemy_counts)
	{
		percentages += uint64_t(get_damage_percentage(rules, type, rules.types[enemy])) * enemy_count;
		count += enemy_count;
	}
	const uint64_t percentage = count > 0 ? percentages / count : 100;
	const uint64_t costs = std::max<uint64_t>(std::ranges::fold_left(world.get_costs(player, tech), uint64_t(0), std::plus()), 1);
	// whoever shoots hits first, and splashes hit some more
	constexpr uint64_t cells_for_double = 12;
	const uint64_t range = uint64_t(std::max<int64_t>(type.attack_range.get_raw() >> Fixed::fraction_bits, 0));
	const uint64_t splash = uint64_t(std::max<int64_t>(type.splash_radius.get_raw() >> Fixed::fraction_bits, 0));
	constexpr uint64_t precision = 1000000;
	const uint64_t strength = uint64_t(type.hit_points) * type.damage * percentage / std::max(type.ticks_between_attacks, 1u);
	return strength * (cells_for_double + range) / cells_for_double * (1 + splash) * precision / (costs * costs);
}

void ComputerPlayer::train_soldiers(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::vector<EntityType>& types = world.get_rules().types;
	// workers first
	const std::size_t worker_count = overview.workers.size();
	if (worker_count < 6) return;
	// whom they will meet
	std::map<uint32_t, uint32_t> enemy_counts;
	for (const Entity& entity : world.get_entities())
	{
		if (entity.is_on_map() && entity.player != 0 && !world.are_friends(player, entity.player) && is_soldier(types[entity.type]) && types[entity.type].medium == sim::Medium::Land) enemy_counts[entity.type]++;
	}
	const std::size_t food = get_main_resource(world.get_rules());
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
			if (techs[i].type && !is_outdated(world, player, techs[i]) && is_soldier(types[*techs[i].type]) && types[*techs[i].type].medium == sim::Medium::Land && world.is_available(player, uint32_t(i), building.type) && can_pay(world, techs[i])) choices.push_back(i);
		}
		// those against aircraft only if there are some
		std::vector<uint32_t> anti_air;
		std::ranges::copy_if(choices, std::back_inserter(anti_air), [&](uint32_t i) { return roles[*techs[i].type] == Role::AntiAir; });
		if (overview.enemy_aircraft_count == 0) std::erase_if(choices, [&](uint32_t i) { return std::ranges::contains(anti_air, i); });
		else if (!anti_air.empty() && get_random(3) == 0) choices = anti_air;
		// a few of these are enough for the buildings of an enemy
		constexpr std::size_t soldiers_per_siege_weapon = 6;
		const std::size_t siege_count = std::size_t(std::ranges::count_if(overview.soldiers, [&](EntityId soldier) { return roles[world.get_entities()[soldier].type] == Role::Siege; }));
		if ((siege_count + 1) * soldiers_per_siege_weapon > overview.soldiers.size()) std::erase_if(choices, [&](uint32_t i) { return roles[*techs[i].type] == Role::Siege; });
		if (choices.empty()) continue;
		// mostly the newest ones
		const std::size_t skipped = choices.size() > 3 ? choices.size() - 3 : 0;
		uint32_t choice = choices[skipped + get_random(uint32_t(choices.size() - skipped))];
		if (difficulty != Difficulty::Easy)
		{
			// better ones more often, but not always, so that the enemy can't prepare for a single kind
			std::vector<uint64_t> worths;
			for (const uint32_t i : choices) worths.push_back(get_worth(world, techs[i], enemy_counts));
			const uint64_t best = std::ranges::max(worths);
			uint32_t sum = 0;
			// in percent of the best one
			for (uint64_t& worth : worths) sum += uint32_t(worth = best > 0 ? 1 + worth * 100 / best : 1);
			uint32_t number = get_random(sum);
			for (std::size_t i = 0; i < choices.size(); i++)
			{
				choice = choices[i];
				if (number < worths[i]) break;
				number -= uint32_t(worths[i]);
			}
		}
		commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = choice});
		pay(world, techs[choice]);
	}
}

void ComputerPlayer::train_traders(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::size_t goal = difficulty == Difficulty::Easy ? 0 : difficulty == Difficulty::Normal ? 4 : 8;
	std::size_t count = 0;
	for (const Entity& entity : world.get_entities())
	{
		if (entity.player != player || !entity.is_alive) continue;
		count += types[entity.type].gold_per_trip > 0 ? 1 : 0;
		count += std::size_t(std::ranges::count_if(entity.queue, [&](uint32_t tech) { return techs[tech].type && types[*techs[tech].type].gold_per_trip > 0; }));
	}
	if (count >= goal) return;
	for (const EntityId id : overview.buildings)
	{
		const Entity& building = world.get_entities()[id];
		if (!types[building.type].is_market || !building.queue.empty()) continue;
		// somewhere to go to
		constexpr Fixed min_distance = Fixed::from_int(10);
		const bool has_partner = std::ranges::any_of(world.get_entities(), [&](const Entity& other) { return other.is_alive && other.ticks_to_build == 0 && types[other.type].is_market && other.player != 0 && world.are_friends(player, other.player) && sim::get_length(other.position - building.position) >= min_distance; });
		if (!has_partner) continue;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (!techs[i].type || types[*techs[i].type].gold_per_trip == 0 || !world.is_available(player, i, building.type) || !can_pay(world, techs[i])) continue;
			commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
			pay(world, techs[i]);
			return;
		}
	}
}

void ComputerPlayer::train_casters(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	constexpr std::size_t min_army_size = 8;
	const std::size_t goal = difficulty == Difficulty::Easy ? 0 : difficulty == Difficulty::Normal ? 1 : 2;
	if (overview.soldiers.size() < min_army_size) return;
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::vector<EntityType>& types = world.get_rules().types;
	std::size_t count = 0;
	for (const Entity& entity : world.get_entities())
	{
		if (entity.player != player || !entity.is_alive) continue;
		count += is_caster(types[entity.type]) ? 1 : 0;
		count += std::size_t(std::ranges::count_if(entity.queue, [&](uint32_t tech) { return techs[tech].type && is_caster(types[*techs[tech].type]); }));
	}
	if (count >= goal) return;
	for (const EntityId id : overview.buildings)
	{
		const Entity& building = world.get_entities()[id];
		if (!building.queue.empty()) continue;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (!techs[i].type || !is_caster(types[*techs[i].type]) || !world.is_available(player, i, building.type) || !can_pay(world, techs[i])) continue;
			commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = i});
			pay(world, techs[i]);
			return;
		}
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
std::optional<Vec2> ComputerPlayer::find_dock_place(const World& world, const EntityType& type, Vec2 around, uint32_t land_area)
{
	const sim::NavGrid& grid = world.get_grid();
	for (int attempt = 0; attempt < 40; attempt++)
	{
		const int64_t x = int64_t(get_random(uint32_t(2 * max_dock_distance + 1))) - max_dock_distance;
		const int64_t y = int64_t(get_random(uint32_t(2 * max_dock_distance + 1))) - max_dock_distance;
		const Vec2 position = World::align_building(type, around + Vec2{Fixed::from_int(x), Fixed::from_int(y)});
		const std::optional<sim::CellIndex> cell = grid.find_cell(position);
		if (!cell || grid.get_terrain(*cell) != sim::Terrain::Water || !world.can_build_at(type, position)) continue;
		// at the own coast
		if (get_land_area(world, position) != land_area) continue;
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
	if (get_random(turns_between_sailing) != 0 || overview.docks.size() + overview.fishing_boats.size() + overview.warships.size() + overview.transports.size() == 0) return;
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
			if (!entities[id].is_on_map()) continue;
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
		const std::size_t transport_goal = std::min(1 + overview.soldiers.size() / soldiers_per_transport, difficulty == Difficulty::Easy ? std::size_t(2) : std::size_t(4));
		const bool wants_transports = overview.needs_transports && overview.transports.size() < transport_goal;
		std::vector<uint32_t> choices;
		bool is_saving_for_transport = false;
		for (uint32_t i = 0; i < techs.size(); i++)
		{
			if (!techs[i].type || !world.is_available(player, uint32_t(i), entities[dock].type)) continue;
			const EntityType& type = types[*techs[i].type];
			if (wants_transports && type.capacity > 0)
			{
				// nothing else until it can pay for one
				choices.assign(1, i);
				is_saving_for_transport = true;
				continue;
			}
			if (is_saving_for_transport || !can_pay(world, techs[i])) continue;
			if (wants_boats ? type.is_worker : wants_warships && is_soldier(type)) choices.push_back(i);
		}
		if (choices.empty()) continue;
		const uint32_t choice = choices[get_random(uint32_t(choices.size()))];
		if (!can_pay(world, techs[choice])) continue;
		commands.push_back(sim::TrainCommand{.player = player, .building = dock, .tech = choice});
		pay(world, techs[choice]);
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

void ComputerPlayer::invade(const World& world, const Overview& overview, std::vector<EntityId> soldiers, EntityId goal, std::vector<Command>& commands)
{
	const std::span<const Entity> entities = world.get_entities();
	for (const EntityId id : overview.transports)
	{
		const Entity& transport = entities[id];
		const std::size_t capacity = world.get_type(transport).capacity;
		if (soldiers.empty()) return;
		if (transport.order != Order::Idle || transport.passengers.size() >= capacity) continue;
		const std::size_t count = std::min(capacity - transport.passengers.size(), soldiers.size());
		commands.push_back(sim::InteractCommand{.player = player, .entities = {soldiers.end() - std::ptrdiff_t(count), soldiers.end()}, .target = id});
		soldiers.resize(soldiers.size() - count);
	}
	invasion_target = entities[goal].position;
	invasion_tick = world.get_tick_count();
}

void ComputerPlayer::send_transports(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::span<const Entity> entities = world.get_entities();
	std::vector<EntityId> ready;
	for (const EntityId id : overview.transports)
	{
		if (entities[id].order != Order::Idle || entities[id].passengers.empty()) continue;
		// all of them leave at the same time
		if (world.get_tick_count() < invasion_tick + max_boarding_ticks && std::ranges::any_of(overview.soldiers, [&](EntityId soldier) { return entities[soldier].order == Order::Board; })) return;
		ready.push_back(id);
	}
	if (ready.empty()) return;
	// a person has left them; they come home before they go anywhere
	const Vec2 home = entities[overview.center.value_or(ready[0])].position;
	commands.push_back(sim::UnloadCommand{.player = player, .entities = ready, .target = invasion_target.value_or(home)});
}

void ComputerPlayer::fight(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	send_transports(world, overview, commands);
	if (overview.soldiers.empty()) return;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	const Vec2 town = entities[overview.center.value_or(overview.soldiers[0])].position;
	const auto is_at_home = [&](Vec2 position) { return get_land_area(world, position) == overview.home_area; };
	const auto can_be_hit = [&](const Entity& target) { return std::ranges::any_of(overview.soldiers, [&](EntityId id) { return world.can_attack(entities[id], target); }); };
	std::optional<EntityId> intruder;
	std::optional<EntityId> goal;
	Fixed intruder_distance = max_defense_distance;
	Fixed goal_distance;
	bool has_wonder = false;
	const auto resident = std::ranges::find_if(overview.soldiers, [&](EntityId id) { return is_at_home(entities[id].position); });
	const std::optional<uint32_t> area = resident == overview.soldiers.end() ? std::nullopt : world.find_reachable_area(entities[*resident]);
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.is_hidden || !world.are_enemies(player, entity.player)) continue;
		const EntityType& type = types[entity.type];
		const Fixed distance = sim::get_length(entity.position - town);
		// soldiers can't do much against ships, and planes are gone before they get there
		const bool can_be_stopped = (type.medium == sim::Medium::Air && !type.is_plane && can_be_hit(entity)) || (type.medium == sim::Medium::Land && is_at_home(entity.position));
		if (type.damage > 0 && type.speed > Fixed() && distance < intruder_distance && can_be_stopped)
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
		if (world.get_script())
		{
			constexpr Fixed goal_radius = Fixed::from_int(20);
			for (const sim::ScriptState::Player::Goal& other : world.get_script_state().players[player].goals)
			{
				if (sim::get_length(entity.position - other.position) <= goal_radius) weighted -= other.bonus;
			}
		}
		// docks can be reached from the land
		if (type.medium == sim::Medium::Water) weighted += Fixed::from_int(500);
		// only if there is nobody else, and then ships are needed
		if (!overview.needs_transports && resident != overview.soldiers.end() && !world.can_reach_from(entities[*resident], area, entity.position, world.get_type(entity).size)) weighted += Fixed::from_int(5000);
		if ((type.medium == sim::Medium::Land || (type.medium == sim::Medium::Water && type.is_building)) && (!goal || weighted < goal_distance))
		{
			goal = id;
			goal_distance = weighted;
		}
	}
	std::vector<EntityId> available;
	std::map<uint32_t, std::vector<EntityId>> landed;
	for (const EntityId id : overview.soldiers)
	{
		if (entities[id].order != Order::Idle) continue;
		if (is_at_home(entities[id].position)) available.push_back(id);
		else landed[get_land_area(world, entities[id].position)].push_back(id);
	}
	for (const auto& [island, soldiers] : landed)
	{
		// whatever is left on that island, the closest first
		std::optional<EntityId> target;
		Fixed target_distance;
		for (EntityId id = 0; id < entities.size(); id++)
		{
			const Entity& entity = entities[id];
			if (!entity.is_on_map() || !world.are_enemies(player, entity.player) || types[entity.type].medium != sim::Medium::Land) continue;
			const Fixed distance = sim::get_length(entity.position - entities[soldiers[0]].position);
			if ((target && distance >= target_distance) || !world.can_reach(entities[soldiers[0]], entity)) continue;
			target = id;
			target_distance = distance;
		}
		if (target) commands.push_back(sim::MoveCommand{.player = player, .entities = soldiers, .target = entities[*target].position, .attacks = true});
		else if (goal) invade(world, overview, soldiers, *goal, commands);
	}
	if (intruder)
	{
		if (types[entities[*intruder].type].medium == sim::Medium::Air) std::erase_if(available, [&](EntityId id) { return !world.can_attack(entities[id], entities[*intruder]); });
		if (!available.empty()) commands.push_back(sim::MoveCommand{.player = player, .entities = available, .target = entities[*intruder].position, .attacks = true});
		return;
	}
	const uint32_t usual_wave_size = difficulty == Difficulty::Easy ? 6 + 2 * wave_count : difficulty == Difficulty::Normal ? 10 + 4 * wave_count : 14 + 5 * wave_count;
	// enough against those who are weak already
	uint32_t enemy_count = 0;
	if (goal)
	{
		for (const Entity& entity : entities) enemy_count += entity.is_on_map() && entity.player == entities[*goal].player && is_soldier(types[entity.type]) ? 1 : 0;
	}
	const uint32_t wave_size = has_wonder ? min_wave_size : std::min(usual_wave_size, std::max(min_wave_size, enemy_count * 2));
	const uint64_t first_attack = (difficulty == Difficulty::Easy ? 12 : difficulty == Difficulty::Normal ? 7 : 5) * ticks_per_minute;
	const uint64_t tick = world.get_tick_count();
	uint32_t seat_count = 0;
	for (const EntityId id : overview.transports) seat_count += entities[id].order == Order::Idle && entities[id].passengers.empty() ? world.get_type(entities[id]).capacity : 0;
	if (overview.needs_transports && seat_count == 0) return;
	const uint32_t max_wave_size = overview.needs_transports ? seat_count : 60;
	if (!goal || tick < first_attack || available.size() < std::min(wave_size, max_wave_size) || tick < last_attack_tick + ticks_per_minute) return;
	wave_count++;
	last_attack_tick = tick;
	if (overview.needs_transports)
	{
		invade(world, overview, available, *goal, commands);
		return;
	}
	// those who can't fight come along
	for (EntityId id = 0; id < entities.size(); id++)
	{
		if (entities[id].player == player && entities[id].is_on_map() && entities[id].order == Order::Idle && is_caster(types[entities[id].type])) available.push_back(id);
	}
	commands.push_back(sim::MoveCommand{.player = player, .entities = available, .target = entities[*goal].position, .attacks = true});
}
} // namespace ai
