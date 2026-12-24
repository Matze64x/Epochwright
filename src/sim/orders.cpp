#include <algorithm>
#include <optional>

#include "sim/world.hpp"

namespace sim
{
namespace
{
// how far those that guard something let it get away, and how close they come to it then
constexpr Fixed follow_range = Fixed::from_int(4);
constexpr Fixed guard_distance = Fixed::from_int(2);
constexpr uint64_t ticks_between_looks = 10;
// what a scout has to see of the map is divided into squares of this size
constexpr uint32_t scouted_cells = 6;
constexpr uint64_t ticks_between_marks = ticks_per_second / 2;
} // namespace

void World::forget_orders(Entity& entity)
{
	entity.orders.clear();
	entity.has_started_orders = false;
}

void World::add_order(EntityId id, const QueuedOrder& order, bool is_queued)
{
	Entity& entity = entities[id];
	if (is_queued && is_busy(entity))
	{
		if (entity.orders.size() >= max_order_count) return;
		// a new place of a patrol comes before the way back, unless it is on that already
		auto place = entity.orders.end();
		if (order.kind == QueuedOrder::Kind::Patrol)
		{
			const auto origin = std::ranges::find(entity.orders, true, &QueuedOrder::is_origin);
			if (origin != entity.orders.end() && !(entity.has_started_orders && origin == entity.orders.begin())) place = origin;
		}
		entity.orders.insert(place, order);
		return;
	}
	forget_orders(entity);
	if (order.kind == QueuedOrder::Kind::Patrol)
	{
		QueuedOrder origin = order;
		origin.position = entity.position;
		origin.is_origin = true;
		entity.orders = {order, origin};
		entity.has_started_orders = true;
	}
	begin_order(id, order);
}

void World::go_to_next_order(EntityId id)
{
	Entity& entity = entities[id];
	const auto is_patrol = [](const QueuedOrder& order) { return order.kind == QueuedOrder::Kind::Patrol; };
	if (entity.has_started_orders)
	{
		const QueuedOrder finished = entity.orders.front();
		entity.orders.erase(entity.orders.begin());
		entity.has_started_orders = false;
		// it goes on forever
		if (is_patrol(finished) && std::ranges::any_of(entity.orders, is_patrol)) entity.orders.push_back(finished);
		if (entity.orders.empty()) return;
	}
	const QueuedOrder next = entity.orders.front();
	if (is_patrol(next) && std::ranges::count_if(entity.orders, is_patrol) == 1)
	{
		QueuedOrder origin = next;
		origin.position = entity.position;
		origin.is_origin = true;
		entity.orders.push_back(origin);
	}
	entity.has_started_orders = true;
	begin_order(id, next);
}

void World::begin_order(EntityId id, const QueuedOrder& order)
{
	Entity& entity = entities[id];
	using Kind = QueuedOrder::Kind;
	switch (order.kind)
	{
	case Kind::Move:
	case Kind::AttackMove:
	case Kind::Patrol:
	{
		const bool attacks = order.kind != Kind::Move && get_type(entity).damage > 0;
		set_order(entity, attacks ? Order::AttackMove : Order::Move);
		move_to(entity, order.position);
		if (attacks) entity.attack_move_destination = entity.destination;
		entity.pace = order.pace;
		break;
	}
	case Kind::Interact: interact(id, order.target); break;
	case Kind::Unload: unload(id, order.position); break;
	case Kind::Guard:
		if (!can_guard(entity) || order.target >= entities.size() || order.target == id) break;
		set_order(entity, Order::Guard, order.target);
		entity.guarded = order.target;
		break;
	case Kind::Scout:
	{
		if (get_type(entity).is_plane) break;
		set_order(entity, Order::Scout);
		Player& player = players[entity.player];
		if (!player.scouted.empty()) break;
		const std::size_t width = (grid.get_size() + scouted_cells - 1) / scouted_cells;
		player.scouted.assign(width * width, false);
		for (const Entity& other : entities)
		{
			if (other.is_on_map() && other.player == entity.player) mark_scouted(player, other);
		}
		break;
	}
	}
}

void World::interact(EntityId id, EntityId target_id)
{
	if (target_id >= entities.size() || !entities[target_id].is_on_map() || id == target_id) return;
	Entity& entity = entities[id];
	Entity& target = entities[target_id];
	const EntityType& type = get_type(entity);
	const EntityType& target_type = get_type(target);
	if (can_attack(entity, target)) set_order(entity, Order::Attack, target_id);
	else if (!type.is_worker && can_hurt(entity, target)) set_order(entity, Order::Attack, target_id);
	else if (target_type.capacity > 0 && target.player == entity.player && type.medium == Medium::Land)
	{
		if (target.passengers.size() >= target_type.capacity) return;
		set_order(entity, Order::Board, target_id);
		// ships come to the coast
		if (target.order != Order::Idle || target.is_frozen || target.warp_ticks > 0) return;
		set_order(target, Order::Move);
		move_to(target, entity.position);
	}
	else if (type.is_plane)
	{
		if (is_in_hangar(entity) || !is_hangar_for(entity, target_id)) return;
		set_order(entity, Order::Idle);
		entity.is_going_home = true;
		entity.home = target_id;
	}
	else if (type.gold_per_trip > 0)
	{
		if (can_trade_at(entity, target)) start_trade(id, target_id);
	}
	else if (!type.is_worker) return;
	else if (target.player == entity.player && target_type.is_building && (target.ticks_to_build > 0 || target.hit_points < target_type.hit_points)) set_order(entity, Order::Build, target_id);
	else if (target_type.resource && (target_type.medium == Medium::Water) == (type.medium == Medium::Water) && (target.player == 0 || target.player == entity.player)) start_gathering(id, target_id);
	else if (target.player == entity.player && entity.carried_resource && entity.carried_amount > 0 && target_type.accepts[std::size_t(*entity.carried_resource)])
	{
		// afterwards it goes on with what it did
		if (entity.order != Order::Gather) set_order(entity, Order::Gather, target_id);
		entity.approach_attempts = 0;
		entity.is_returning = true;
		stop(entity);
	}
}

void World::unload(EntityId id, Vec2 target)
{
	Entity& entity = entities[id];
	if (entity.passengers.empty() || get_type(entity).hangar_capacity > 0) return;
	set_order(entity, Order::Unload);
	entity.unload_target = target;
	const std::optional<CellIndex> landing = grid.find_closest_of_kind(target, Terrain::Land);
	if (landing) move_to(entity, grid.get_center(*landing));
}

Vec2 World::get_last_position(const Entity& entity) const
{
	for (std::size_t i = entity.orders.size(); i-- > 0;)
	{
		const QueuedOrder& order = entity.orders[i];
		if (!order.is_origin && order.kind != QueuedOrder::Kind::Scout) return order.position;
	}
	return entity.is_moving ? entity.destination : entity.position;
}

void World::go_to_rally_point(EntityId id, EntityId building_id)
{
	const Entity& building = entities[building_id];
	if (!building.rally_point) return;
	const Vec2 position = *building.rally_point;
	if (building.rally_target)
	{
		const EntityId target_id = *building.rally_target;
		const Entity& target = entities[target_id];
		const EntityType& target_type = get_type(target);
		if (target.is_on_map()) interact(id, target_id);
		// another one like that if it is used up
		else if (get_type(entities[id]).is_worker && target_type.resource)
		{
			if (const std::optional<EntityId> other = find_closest_resource(entities[id], *target_type.resource, position)) interact(id, *other);
		}
		if (entities[id].order != Order::Idle) return;
	}
	begin_order(id, {.kind = QueuedOrder::Kind::Move, .position = position});
}

bool World::can_guard(const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	return type.speed > Fixed() && type.damage > 0 && !type.is_worker && !type.is_plane && !type.is_animal;
}

void World::execute(const GuardCommand& command)
{
	if (command.target >= entities.size() || command.player >= players.size()) return;
	const Entity& target = entities[command.target];
	if (!target.is_on_map() || target.player == 0 || !are_friends(command.player, target.player)) return;
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		if (id != command.target && can_guard(entities[id])) add_order(id, {.kind = QueuedOrder::Kind::Guard, .position = target.position, .target = command.target}, command.is_queued);
	}
}

void World::execute(const ScoutCommand& command)
{
	if (command.player == 0) return;
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		if (!get_type(entities[id]).is_plane) add_order(id, {.kind = QueuedOrder::Kind::Scout}, command.is_queued);
	}
}

void World::update_guard(EntityId id)
{
	Entity& entity = entities[id];
	const Entity& target = entities[entity.target];
	if (!target.is_on_map() || !are_friends(entity.player, target.player))
	{
		set_order(entity, Order::Idle);
		return;
	}
	if ((tick_count + id) % ticks_between_looks == 0 && look_for_enemy(entity, get_look_range(entity))) return;
	if (!entity.is_moving && get_distance(entity, target) <= follow_range) return;
	approach(entity, target, guard_distance);
	// it tries again when the other one has moved on
	if (!entity.is_moving) entity.approach_attempts = 0;
}

void World::mark_scouted(Player& player, const Entity& entity) const
{
	const Fixed sight = std::max(get_type(entity).sight_range, Fixed::from_int(scouted_cells / 2));
	const int64_t width = int64_t((grid.get_size() + scouted_cells - 1) / scouted_cells);
	const auto get_square = [&](Fixed position) { return std::clamp<int64_t>(position.floor() / int64_t(scouted_cells), 0, width - 1); };
	for (int64_t y = get_square(entity.position.y - sight); y <= get_square(entity.position.y + sight); y++)
	{
		for (int64_t x = get_square(entity.position.x - sight); x <= get_square(entity.position.x + sight); x++)
		{
			const Vec2 middle{Fixed::from_ratio((2 * x + 1) * int64_t(scouted_cells), 2), Fixed::from_ratio((2 * y + 1) * int64_t(scouted_cells), 2)};
			if (get_length(middle - entity.position) <= sight) player.scouted[std::size_t(y * width + x)] = true;
		}
	}
}

void World::update_scout(EntityId id)
{
	Entity& entity = entities[id];
	Player& player = players[entity.player];
	// others have seen everything meanwhile
	if (player.scouted.empty())
	{
		set_order(entity, Order::Idle);
		return;
	}
	if ((tick_count + id) % ticks_between_marks == 0) mark_scouted(player, entity);
	if (entity.is_moving) return;
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	const bool is_flying = type.medium == Medium::Air;
	uint32_t area = NavGrid::no_area;
	if (!is_flying)
	{
		const std::optional<CellIndex> cell = nav.find_closest_of_kind(entity.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
		if (cell) area = nav.get_area(*cell);
		// something was built around it in this tick
		if (area == NavGrid::no_area) return;
	}
	const std::size_t width = (grid.get_size() + scouted_cells - 1) / scouted_cells;
	std::optional<std::size_t> best;
	Fixed closest;
	Vec2 destination;
	for (std::size_t i = 0; i < player.scouted.size(); i++)
	{
		if (player.scouted[i]) continue;
		const Vec2 middle{Fixed::from_ratio(int64_t((2 * (i % width) + 1) * scouted_cells), 2), Fixed::from_ratio(int64_t((2 * (i / width) + 1) * scouted_cells), 2)};
		const std::optional<CellIndex> cell = nav.find_cell(middle);
		if (!cell || (!is_flying && nav.get_area(*cell) != area)) continue;
		const Fixed distance = get_length(middle - entity.position);
		if (best && distance >= closest) continue;
		best = i;
		closest = distance;
		destination = middle;
	}
	if (!best)
	{
		// the next time it starts over
		player.scouted.clear();
		set_order(entity, Order::Idle);
		return;
	}
	// others go somewhere else
	player.scouted[*best] = true;
	move_to(entity, destination);
}
} // namespace sim
