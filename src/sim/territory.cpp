#include <algorithm>
#include <stdexcept>

#include "sim/world.hpp"

namespace sim
{
void World::start_territories(const Setup& setup)
{
	if (setup.territories.empty()) return;
	if (setup.territories.size() != grid.get_cell_count()) throw std::invalid_argument("The territories don't fit to the map");
	territories = setup.territories;
	uint32_t count = 0;
	for (const uint16_t territory : territories)
	{
		if (territory != no_territory) count = std::max(count, uint32_t(territory) + 1);
	}
	territory_owners.assign(count, 0);
	update_territories();
}

std::optional<uint32_t> World::get_territory(Vec2 position) const
{
	const std::optional<CellIndex> cell = territories.empty() ? std::nullopt : grid.find_cell(position);
	return cell && territories[*cell] != no_territory ? std::optional<uint32_t>(territories[*cell]) : std::nullopt;
}

void World::update_territories()
{
	// Whoever has a center there keeps it. Otherwise, it is the one that was started first.
	std::vector<PlayerId> new_owners(territory_owners.size(), 0);
	for (const EntityId id : buildings)
	{
		const Entity& entity = entities[id];
		if (!entity.is_alive || entity.player == 0 || entity.ticks_to_build > 0 || !rules.types[entity.type].claims_territory) continue;
		const std::optional<uint32_t> territory = get_territory(entity.position);
		if (territory && (new_owners[*territory] == 0 || entity.player == territory_owners[*territory])) new_owners[*territory] = entity.player;
	}
	for (const auto& [territory, player] : given_territories)
	{
		if (new_owners[territory] == 0) new_owners[territory] = player;
	}
	territory_owners = std::move(new_owners);
}

World::TerritoryCheck World::check_territory(PlayerId player, const EntityType& type, Vec2 position) const
{
	if (territories.empty()) return TerritoryCheck::Allowed;
	const std::optional<uint32_t> territory = get_territory(position);
	const PlayerId owner = territory ? territory_owners[*territory] : PlayerId(0);
	const bool is_friendly = owner != 0 && are_friends(player, owner);
	if (type.claims_territory)
	{
		if (!territory) return TerritoryCheck::Unclaimable;
		if (owner != 0) return TerritoryCheck::Claimed;
		const bool is_held = std::ranges::any_of(buildings, [&](EntityId id)
		{
			const Entity& other = entities[id];
			return other.is_alive && other.ticks_to_build == 0 && rules.types[other.type].holds_territory && are_enemies(other.player, player) && get_territory(other.position) == territory;
		});
		if (is_held) return TerritoryCheck::Held;
		// somebody may be about to claim it
		const bool is_taken = std::ranges::any_of(buildings, [&](EntityId id) { return entities[id].is_alive && rules.types[entities[id].type].claims_territory && get_territory(entities[id].position) == territory; });
		return is_taken ? TerritoryCheck::Claimed : TerritoryCheck::Allowed;
	}
	if (owner != 0) return is_friendly ? TerritoryCheck::Allowed : TerritoryCheck::Foreign;
	// the coast is open to everybody, and roads may lead anywhere
	return type.medium == Medium::Water || type.is_road || type.is_bridge || (type.holds_territory && territory) ? TerritoryCheck::Allowed : territory ? TerritoryCheck::Unclaimed : TerritoryCheck::Unclaimable;
}
} // namespace sim
