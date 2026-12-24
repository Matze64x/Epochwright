#include <algorithm>
#include <iterator>

#include "sim/mission.hpp"
#include "sim/world.hpp"

namespace sim
{
namespace
{
// Shorter ways aren't worth it, and markets that are close to each other would be a gold mine.
constexpr Fixed min_trade_distance = Fixed::from_int(10);
constexpr Fixed reach = Fixed::from_ratio(1, 2);
constexpr uint32_t ticks_to_load = 2 * uint32_t(ticks_per_second);
// how often those without anything to do look for a way to trade
constexpr uint32_t ticks_between_searches = 5 * uint32_t(ticks_per_second);
} // namespace

bool World::can_trade_at(const Entity& trader, const Entity& market) const
{
	const EntityType& type = get_type(market);
	return get_type(trader).gold_per_trip > 0 && type.is_market && market.is_alive && market.ticks_to_build == 0 && trader.player != 0 && market.player != 0 && are_friends(trader.player, market.player) && !are_enemies(market.player, trader.player);
}

uint32_t World::get_trade_gains(const Entity& trader, const Entity& start, const Entity& goal) const
{
	return uint32_t((get_length(start.position - goal.position) * Fixed::from_ratio(get_type(trader).gold_per_trip, 100)).floor());
}

// The other end of the way to a market: the one that is the farthest away, but own ones come first.
std::optional<EntityId> World::find_trade_partner(const Entity& trader, EntityId market) const
{
	std::optional<EntityId> best;
	const auto get_rank = [&](EntityId id) { return std::pair(entities[id].player == trader.player, get_length(entities[id].position - entities[market].position)); };
	for (const EntityId id : buildings)
	{
		if (id == market || !can_trade_at(trader, entities[id]) || get_length(entities[id].position - entities[market].position) < min_trade_distance) continue;
		if ((!best || get_rank(id) > get_rank(*best)) && can_reach(trader, entities[id])) best = id;
	}
	return best;
}

bool World::start_trade(EntityId id, EntityId market)
{
	Entity& entity = entities[id];
	if (!can_trade_at(entity, entities[market]) || !can_reach(entity, entities[market])) return false;
	const std::optional<EntityId> partner = find_trade_partner(entity, market);
	if (!partner) return false;
	set_order(entity, Order::Trade, market);
	entity.trade_partner = partner;
	return true;
}

// on its own, from the closest market that works
void World::look_for_trade(EntityId id)
{
	if ((tick_count + id) % ticks_between_searches != 0) return;
	std::vector<EntityId> markets;
	std::ranges::copy_if(buildings, std::back_inserter(markets), [&](EntityId market) { return can_trade_at(entities[id], entities[market]); });
	std::ranges::sort(markets, {}, [&](EntityId market) { return std::pair(get_length(entities[market].position - entities[id].position), market); });
	for (const EntityId market : markets)
	{
		if (start_trade(id, market)) return;
	}
}

void World::update_trade(EntityId id)
{
	Entity& entity = entities[id];
	if (!entity.trade_partner || !can_trade_at(entity, entities[entity.target]) || !can_trade_at(entity, entities[*entity.trade_partner]))
	{
		set_order(entity, Order::Idle);
		return;
	}
	if (!approach(entity, entities[entity.target], reach))
	{
		// it can't get there anymore
		if (entity.order != Order::Trade) entity.trade_partner.reset();
		return;
	}
	if (++entity.work_ticks < ticks_to_load) return;
	const EntityId market = entity.target;
	const EntityId partner = *entity.trade_partner;
	const PlayerId host = entities[market].player;
	// the first time, it hasn't brought anything yet
	if (entity.has_goods)
	{
		const uint32_t gold = get_trade_gains(entity, entities[partner], entities[market]) * (100 + civilizations[entity.player].trade) / 100;
		players[entity.player].resources[std::size_t(Resource::Gold)] += gold;
		if (host != entity.player) players[host].resources[std::size_t(Resource::Gold)] += gold / 2;
		if (mission) mission->count_trade(entity.player, entities[partner].player == entity.player ? host : entities[partner].player);
	}
	set_order(entity, Order::Trade, partner);
	entity.trade_partner = market;
	entity.has_goods = true;
}
} // namespace sim
