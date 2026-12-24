#include <algorithm>
#include <functional>
#include <numeric>

#include "sim/world.hpp"

namespace sim
{
namespace
{
bool is_soldier(const EntityType& type)
{
	return type.speed > Fixed() && type.damage > 0 && !type.is_worker && !type.is_animal;
}
} // namespace

std::array<uint32_t, resource_count> World::count_gatherers(PlayerId player) const
{
	std::array<uint32_t, resource_count> counts{};
	for (const EntityId id : movable_entities)
	{
		const Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.player != player || entity.order != Order::Gather) continue;
		// whoever only brings something to a building may not have a resource as target
		const std::optional<Resource> kind = get_type(entities[entity.target]).resource ? get_type(entities[entity.target]).resource : entity.carried_resource;
		if (kind) counts[std::size_t(*kind)]++;
	}
	return counts;
}

void World::count_loss(const Entity& entity)
{
	const EntityType& type = get_type(entity);
	// a gate has several parts
	if (entity.player == 0 || (entity.gate_group && *entity.gate_group != EntityId(&entity - entities.data()))) return;
	Statistics& statistics = players[entity.player].statistics;
	if (type.is_building) statistics.buildings_lost++;
	else if (type.speed > Fixed()) statistics.units_lost++;
}

void World::count_kill(PlayerId player, const Entity& victim)
{
	if (player == 0 || victim.player == 0 || victim.ticks_to_build > 0 || !are_enemies(player, victim.player)) return;
	if (mission) mission->count_kill(player, victim);
	Statistics& statistics = players[player].statistics;
	if (get_type(victim).is_building) statistics.buildings_destroyed++;
	else statistics.units_killed++;
	// they go down with it
	statistics.units_killed += uint32_t(victim.passengers.size());
}

void World::update_statistics()
{
	std::vector<Statistics::Sample> samples(players.size());
	const auto count = [&](EntityId id)
	{
		const Entity& entity = entities[id];
		if (!entity.is_alive) return;
		if (get_type(entity).is_worker) samples[entity.player].workers++;
		else if (is_soldier(get_type(entity))) samples[entity.player].soldiers++;
	};
	for (const EntityId id : movable_entities)
	{
		count(id);
		std::ranges::for_each(entities[id].passengers, count);
	}
	// planes in hangars
	for (const EntityId id : buildings) std::ranges::for_each(entities[id].passengers, count);
	for (std::size_t i = 1; i < players.size(); i++)
	{
		Statistics& statistics = players[i].statistics;
		samples[i].gathered = std::accumulate(statistics.gathered.begin(), statistics.gathered.end(), uint64_t(0));
		samples[i].epoch = players[i].epoch;
		statistics.largest_army = std::max(statistics.largest_army, samples[i].soldiers);
		if (tick_count % Statistics::ticks_between_samples == 0) statistics.samples.push_back(samples[i]);
	}
}
} // namespace sim
