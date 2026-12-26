#include <algorithm>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "sim/world.hpp"

namespace sim
{
namespace
{
// how close a worker gets to what it works on, and how far it can be pushed away until it steps closer again
// however much is researched, in percent
constexpr uint32_t max_time_reduction = 80;
constexpr Fixed contact_range = Fixed::from_ratio(1, 10);
constexpr Fixed max_contact_range = Fixed::from_ratio(35, 100);
// where it works if others are in the way
constexpr Fixed work_range = Fixed::from_ratio(8, 5);
constexpr uint32_t ticks_until_crowded = 10;
// what a place next to a target costs, in cells of additional way, if it is at a corner or taken
constexpr Fixed corner_cost = Fixed::from_ratio(7, 10);
constexpr Fixed taken_cost = Fixed::from_int(2);
// how far it looks for more of the same, or for the next building
constexpr Fixed search_range = Fixed::from_int(16);
// looking around is spread over the ticks
constexpr uint64_t ticks_between_looks = 10;
constexpr uint64_t ticks_between_paths = 8;
// until it gives up on something that it can't reach
constexpr uint32_t max_approach_attempts = 8;
// how far a target can move until it is worth a new path
constexpr Fixed chase_tolerance = Fixed::from_int(1);
// armor never takes away more than this part of the damage
constexpr uint32_t min_damage_divisor = 5;
// how long a unit goes after somebody far away who has hit it
constexpr uint32_t revenge_ticks = 12 * ticks_per_second;
// how far from its place a guarding unit fights, and when it is back
constexpr Fixed guard_range = Fixed::from_int(10);
constexpr Fixed guard_tolerance = Fixed::from_int(1);
// who comes to help somebody that is attacked
constexpr Fixed alarm_range = Fixed::from_int(6);
constexpr uint64_t ticks_between_alarms = ticks_per_second;
// what is closer is hit at once
constexpr Fixed min_shot_distance = Fixed::from_ratio(3, 10);
// how high aircraft are, as their bombs have to fall
constexpr Fixed flight_height = Fixed::from_int(2);
// between a transport and who boards it, and how far away from it its passengers can land
constexpr Fixed boarding_range = Fixed::from_int(2);
constexpr Fixed landing_range = Fixed::from_int(4);
// a unit on the way to a transport looks that often where it is
constexpr uint64_t ticks_between_boarding_paths = 2 * ticks_per_second;
// how much higher one has to stand than the other for it to matter
constexpr Fixed high_ground_difference = Fixed::from_ratio(1, 4);
constexpr uint32_t ticks_to_convert = 6 * ticks_per_second;
constexpr uint32_t ticks_between_conversions = 30 * ticks_per_second;
// how much longer it takes for the center of a town
constexpr uint32_t town_conversion_factor = 4;
constexpr uint32_t frenzy_damage = 150;
// how long a building burns after it was hit, and what that takes away per second
constexpr uint32_t ticks_to_burn = 10 * ticks_per_second;
constexpr uint32_t burning_damage = 5;
constexpr uint32_t ticks_disabled = 20 * ticks_per_second;
// every that many of those that a recruiter defeats
constexpr uint64_t defeated_per_recruit = 3;
constexpr uint64_t ticks_between_hiding_checks = 10;
constexpr uint32_t ticks_until_hidden = 5 * ticks_per_second;
// from where enemies notice what is hidden
constexpr Fixed notice_range = Fixed::from_int(3);
constexpr Fixed cloak_range = Fixed::from_int(10);
} // namespace

void World::set_order(Entity& entity, Order order, EntityId target)
{
	stop(entity);
	entity.order = order;
	entity.target = target;
	entity.is_target_automatic = false;
	entity.guard_position.reset();
	entity.guarded.reset();
	entity.pace = Fixed();
	entity.aim.reset();
	entity.attack_move_destination.reset();
	entity.work_ticks = 0;
	entity.next_path_tick = 0;
	entity.approach_attempts = 0;
	entity.revenge_ticks = 0;
	entity.is_going_home = false;
	// where a plane waits
	if (get_type(entity).is_plane) entity.destination = entity.position;
	if (order != Order::Gather) entity.is_returning = false;
}

void World::update_unit(EntityId id)
{
	Entity& entity = entities[id];
	if (entity.is_frozen || entity.warp_ticks > 0) return;
	const EntityType& type = get_type(entity);
	if (type.is_plane)
	{
		update_plane(id);
		return;
	}
	if (entity.ticks_until_attack > 0) entity.ticks_until_attack--;
	if (entity.revenge_ticks > 0) entity.revenge_ticks--;
	if (entity.ability_ticks > 0) entity.ability_ticks--;
	if (entity.effect_ticks > 0) entity.effect_ticks--;
	if (!type.auras.empty() && (tick_count + id) % ticks_per_second == 0) heal_around(entity);
	const bool looks_around = type.damage > 0 && (tick_count + id) % ticks_between_looks == 0;
	switch (entity.order)
	{
	case Order::Idle:
		// workers mind their own business
		if (looks_around && !type.is_worker) look_for_enemy(entity, get_look_range(entity));
		if (type.gold_per_trip > 0) look_for_trade(id);
		break;
	case Order::Move:
		if (!entity.is_moving) set_order(entity, Order::Idle);
		else if (type.fires_on_the_move && type.damage > 0) fire_on_the_move(id);
		break;
	case Order::AttackMove:
		if (!entity.is_moving) set_order(entity, Order::Idle);
		else if (looks_around) look_for_enemy(entity, get_look_range(entity));
		break;
	case Order::Attack:
		// those that fight back come before buildings
		if (looks_around && entity.is_target_automatic && !type.converts && get_type(entities[entity.target]).is_building) look_for_enemy(entity, get_look_range(entity), true);
		update_attack(entity);
		break;
	case Order::Gather:
		update_gathering(entity);
		break;
	case Order::Build:
		update_construction(id);
		break;
	case Order::Board:
		update_boarding(id);
		break;
	case Order::Unload:
		update_unloading(id);
		break;
	case Order::UsePower:
		update_power_use(id);
		break;
	case Order::Guard:
		update_guard(id);
		break;
	case Order::Scout:
		update_scout(id);
		break;
	case Order::Trade:
		update_trade(id);
		break;
	}
}

bool World::give_up_lost_target(Entity& entity)
{
	const Entity& target = entities[entity.target];
	// it may have been converted meanwhile
	const auto is_too_far = [&]
	{
		if (!entity.is_target_automatic) return false;
		if (!has_free_hand(entity)) return !fits_stance(entity, target);
		return entity.revenge_ticks == 0 && get_distance(entity, target) > get_look_range(entity) + Fixed::from_int(3);
	};
	const bool is_hostile = !target.is_hidden && (are_enemies(entity.player, target.player) || can_hurt(entity, target));
	if (target.is_on_map() && is_hostile && !is_too_far()) return false;
	// it has something else to do
	if (!entity.is_target_automatic && !entity.get_pending_orders().empty())
	{
		set_order(entity, Order::Idle);
		return true;
	}
	if (look_for_enemy(entity, get_look_range(entity))) return true;
	go_on(entity);
	return true;
}

// with what it did before it attacked somebody on its own
void World::go_on(Entity& entity)
{
	const std::optional<Vec2> guard_position = entity.guard_position;
	const std::optional<Vec2> destination = guard_position ? guard_position : entity.attack_move_destination;
	const std::optional<EntityId> guarded = entity.guarded;
	const Fixed pace = entity.pace;
	if (guarded)
	{
		set_order(entity, Order::Guard, *guarded);
		entity.guarded = guarded;
		return;
	}
	set_order(entity, Order::Idle);
	if (!destination || (guard_position && get_length(*guard_position - entity.position) <= guard_tolerance)) return;
	entity.order = Order::AttackMove;
	entity.attack_move_destination = destination;
	entity.guard_position = guard_position;
	entity.pace = pace;
	move_to(entity, *destination);
}

Fixed World::get_look_range(const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	// some shoot farther than they see
	return std::max(type.sight_range, type.attack_range);
}

// whether its stance doesn't matter, as it was sent to attack, or is a building or a plane
bool World::has_free_hand(const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	if (type.speed == Fixed() || type.is_plane || type.is_animal || (entity.attack_move_destination && !entity.guard_position)) return true;
	return entity.stance == Stance::Aggressive && !entity.guarded;
}

// whether a unit without an order may attack it
bool World::fits_stance(const Entity& entity, const Entity& target) const
{
	if (has_free_hand(entity)) return true;
	const EntityType& type = get_type(entity);
	const Fixed range = type.attack_range + type.radius + get_type(target).radius;
	if (entity.guarded) return get_distance(entities[*entity.guarded], target) <= guard_range;
	switch (entity.stance)
	{
	case Stance::Hold: return is_in_range(entity, target);
	case Stance::Guard: return get_length(target.position - entity.guard_position.value_or(entity.position)) <= guard_range + range + Fixed::from_ratio(get_type(target).size, 2);
	default: return false;
	}
}

void World::attack_on_its_own(Entity& entity, EntityId target)
{
	const std::optional<Vec2> destination = entity.attack_move_destination;
	std::optional<Vec2> guard_position = entity.guard_position;
	const std::optional<EntityId> guarded = entity.guarded;
	const Fixed pace = entity.pace;
	if (!guard_position && !guarded && !has_free_hand(entity) && entity.stance == Stance::Guard) guard_position = entity.position;
	set_order(entity, Order::Attack, target);
	entity.is_target_automatic = true;
	entity.attack_move_destination = destination;
	entity.guard_position = guard_position;
	entity.guarded = guarded;
	entity.pace = pace;
}

// by somebody else, for those that shoot farther than they see
bool World::is_seen_by_team(PlayerId player, const Entity& target) const
{
	const auto sees = [&](EntityId id)
	{
		const Entity& entity = entities[id];
		return entity.is_on_map() && entity.player != 0 && are_friends(player, entity.player) && get_distance(entity, target) <= get_type(entity).sight_range;
	};
	return std::ranges::any_of(movable_entities, sees) || std::ranges::any_of(buildings, sees);
}

// Those around it that have nothing to do help it.
void World::call_for_help(const Entity& victim, EntityId attacker)
{
	const int64_t reach = alarm_range.floor() + 1;
	const int64_t last = int64_t(grid.get_size()) - 1;
	const int64_t cell_x = victim.position.x.floor();
	const int64_t cell_y = victim.position.y.floor();
	for (int64_t y = std::max<int64_t>(cell_y - reach, 0); y <= std::min(cell_y + reach, last); y++)
	{
		for (int64_t x = std::max<int64_t>(cell_x - reach, 0); x <= std::min(cell_x + reach, last); x++)
		{
			for (const EntityId id : get_movable_in_cell(grid.get_index(uint32_t(x), uint32_t(y))))
			{
				Entity& entity = entities[id];
				const EntityType& type = get_type(entity);
				if (!entity.is_on_map() || entity.player == 0 || !are_friends(victim.player, entity.player)) continue;
				const bool guards_victim = entity.order == Order::Guard && &entities[entity.target] == &victim;
				if ((entity.order != Order::Idle && !guards_victim) || type.is_worker || type.is_plane || type.converts || !can_hurt(entity, entities[attacker]) || !fits_stance(entity, entities[attacker]) || !can_get_in_range(entity, entities[attacker])) continue;
				attack_on_its_own(entity, attacker);
				entity.revenge_ticks = revenge_ticks;
			}
		}
	}
}

void World::update_attack(Entity& entity)
{
	if (give_up_lost_target(entity)) return;
	const EntityType& type = get_type(entity);
	const Entity& target = entities[entity.target];
	if (!approach(entity, target, type.attack_range)) return;
	const Vec2 direction = normalize(target.position - entity.position);
	if (direction != Vec2()) entity.facing = direction;
	if (entity.ticks_until_attack > 0) return;
	if (type.converts) work_on_conversion(entity);
	else strike(entity, entity.target);
}

void World::update_gathering(Entity& entity)
{
	const Entity* resource = &entities[entity.target];
	// it may only bring something to a building
	const bool has_resource = get_type(*resource).resource.has_value();
	if (!has_resource && (!entity.is_returning || !entity.carried_resource))
	{
		set_order(entity, Order::Idle);
		return;
	}
	const Resource kind = has_resource ? *get_type(*resource).resource : *entity.carried_resource;
	if (entity.carried_resource != kind)
	{
		entity.carried_resource = kind;
		entity.carried_amount = 0;
	}
	if (!resource->is_alive && !entity.is_returning)
	{
		if (const std::optional<EntityId> next = find_closest_resource(entity, kind, resource->position))
		{
			entity.target = *next;
			entity.approach_attempts = 0;
			stop(entity);
			return;
		}
		if (entity.carried_amount == 0)
		{
			set_order(entity, Order::Idle);
			return;
		}
		entity.is_returning = true;
		entity.approach_attempts = 0;
	}
	if (entity.carried_amount >= rules.carried_amount && !entity.is_returning)
	{
		entity.is_returning = true;
		entity.approach_attempts = 0;
	}
	if (entity.is_returning)
	{
		const std::optional<EntityId> storage = entity.carried_amount > 0 ? find_closest_storage(entity, kind) : std::nullopt;
		if (entity.carried_amount > 0 && !storage)
		{
			// with a full hand, until there is one
			stop(entity);
			return;
		}
		if (storage && !approach_work(entity, entities[*storage])) return;
		players[entity.player].resources[std::size_t(kind)] += entity.carried_amount;
		players[entity.player].statistics.gathered[std::size_t(kind)] += entity.carried_amount;
		entity.carried_amount = 0;
		entity.is_returning = false;
		entity.approach_attempts = 0;
		stop(entity);
		if (!has_resource || !entity.get_pending_orders().empty()) set_order(entity, Order::Idle);
		return;
	}
	if (get_type(*resource).is_animal && !resource->is_carcass && can_hurt(entity, *resource))
	{
		if (!approach(entity, *resource, get_type(entity).attack_range)) return;
		const Vec2 way = normalize(resource->position - entity.position);
		if (way != Vec2()) entity.facing = way;
		if (entity.ticks_until_attack == 0) strike(entity, entity.target);
		return;
	}
	if (!approach_work(entity, *resource)) return;
	const Vec2 direction = normalize(resource->position - entity.position);
	if (direction != Vec2()) entity.facing = direction;
	// in percent of a tick, for those who work faster
	const uint32_t work = rules.ticks_per_resource * 100;
	entity.work_ticks += get_gathering_rate(entity, *resource);
	if (entity.work_ticks < work) return;
	entity.work_ticks -= work;
	entity.carried_amount++;
	// animals don't walk away from it
	Entity& source = entities[entity.target];
	if (source.is_moving) set_order(source, Order::Idle);
	if (get_type(source).resource_amount == 0) source.gathered_amount++;
	else if (--source.resource_left == 0) remove_entity(entity.target);
}

uint32_t World::get_gathering_rate(const Entity& worker, const Entity& resource) const
{
	const EntityType& type = get_type(resource);
	Work work = Work::Hunting;
	switch (*type.resource)
	{
	case Resource::Food:
		if (type.is_building) work = Work::Farming;
		else if (type.medium == Medium::Water) work = Work::Fishing;
		break;
	case Resource::Wood: work = Work::Woodcutting; break;
	case Resource::Stone: work = Work::StoneMining; break;
	case Resource::Gold: work = Work::GoldMining; break;
	case Resource::Iron: work = Work::IronMining; break;
	case Resource::Tin: work = Work::TinMining; break;
	case Resource::Saltpeter: work = Work::SaltpeterMining; break;
	case Resource::Oil: work = Work::OilPumping; break;
	case Resource::Uranium: work = Work::UraniumMining; break;
	}
	uint32_t reduction = 0;
	for (const uint32_t research : players[worker.player].research) reduction += rules.research[research].gathering_time_reduction[std::size_t(work)];
	uint32_t help = 0;
	for (const EntityId id : gathering_helpers)
	{
		if (entities[id].player != worker.player || !entities[id].is_on_map()) continue;
		for (const Aura& aura : get_type(entities[id]).auras)
		{
			if (aura.kind == Aura::Kind::Gathering && get_distance(worker, entities[id]) <= aura.range) help = std::max(help, aura.amount);
		}
	}
	return (100 + civilizations[worker.player].gathering[std::size_t(work)] + help) * 100 / (100 - std::min(reduction, max_time_reduction));
}

void World::update_construction(EntityId id)
{
	Entity& entity = entities[id];
	Entity& building = entities[entity.target];
	const EntityType& type = get_type(building);
	if (building.is_alive && (building.ticks_to_build > 0 || building.hit_points < type.hit_points))
	{
		if (!approach_work(entity, building)) return;
		const Vec2 direction = normalize(building.position - entity.position);
		if (direction != Vec2()) entity.facing = direction;
		const uint32_t total = std::max(building.total_ticks_to_build, uint32_t(30 * ticks_per_second));
		// the parts of a hit point add up over the ticks
		const auto get_part = [&](uint32_t tick) { return uint32_t(uint64_t(type.hit_points) * tick / total); };
		if (type.is_road && (building.ticks_to_build <= 1 || players[building.player].works_fast))
		{
			add_road(*grid.find_cell(building.position));
			remove_entity(entity.target);
			update_construction(id);
			return;
		}
		if (building.ticks_to_build > 0)
		{
			const auto get_built = [&] { return uint32_t(uint64_t(type.hit_points) * (building.total_ticks_to_build - building.ticks_to_build) / building.total_ticks_to_build); };
			const uint32_t before = get_built();
			building.ticks_to_build = players[building.player].works_fast ? 0 : building.ticks_to_build - 1;
			building.hit_points = std::min(building.hit_points + get_built() - before, type.hit_points);
			if (building.ticks_to_build == 0) players[building.player].statistics.buildings_built++;
			if (building.ticks_to_build == 0 && type.is_bridge) open_bridge(building, true);
			if (building.ticks_to_build == 0 && type.is_wonder) reward_wonder(building.player);
		}
		else
		{
			entity.work_ticks = entity.work_ticks % total + 1;
			building.hit_points = std::min(building.hit_points + get_part(entity.work_ticks) - get_part(entity.work_ticks - 1), type.hit_points);
		}
		update_gate(entity.target);
		return;
	}
	// what to do next
	const bool is_complete = building.is_alive;
	const Vec2 position = building.position;
	const EntityId finished = entity.target;
	if (!entity.get_pending_orders().empty())
	{
		set_order(entity, Order::Idle);
		return;
	}
	std::optional<EntityId> next;
	Fixed closest = search_range;
	for (const EntityId other_id : buildings)
	{
		const Entity& other = entities[other_id];
		const Fixed distance = get_length(other.position - position);
		if (!other.is_alive || other.player != entity.player || other.ticks_to_build == 0 || distance >= closest) continue;
		next = other_id;
		closest = distance;
	}
	if (next) set_order(entity, Order::Build, *next);
	else if (is_complete && type.resource)
	{
		if (!start_gathering(id, finished)) set_order(entity, Order::Idle);
	}
	else
	{
		set_order(entity, Order::Idle);
		if (!is_complete) return;
		// next to a new storage there is usually something to bring there
		std::optional<EntityId> best;
		for (std::size_t i = 0; i < resource_count; i++)
		{
			if (!type.accepts[i]) continue;
			const std::optional<EntityId> resource = find_closest_resource(entity, Resource(i), position);
			if (resource && (!best || get_length(entities[*resource].position - position) < get_length(entities[*best].position - position))) best = resource;
		}
		if (best) set_order(entity, Order::Gather, *best);
	}
}

void World::update_boarding(EntityId id)
{
	Entity& entity = entities[id];
	Entity& transport = entities[entity.target];
	const bool has_left = transport.order == Order::Unload;
	if (!transport.is_on_map() || has_left || transport.player != entity.player || transport.passengers.size() >= get_type(transport).capacity)
	{
		set_order(entity, Order::Idle);
		return;
	}
	// it waits at the coast as long as the ship is on its way
	if (transport.is_moving) entity.approach_attempts = 0;
	const Fixed reach = boarding_range + get_type(entity).radius + get_type(transport).radius;
	if (get_distance(entity, transport) > reach && entity.is_moving && (tick_count + id) % ticks_between_boarding_paths != 0) return;
	if (!approach(entity, transport, boarding_range)) return;
	const EntityId carrier = entity.target;
	forget_orders(entity);
	set_order(entity, Order::Idle);
	entity.carrier = carrier;
	transport.passengers.push_back(id);
}

void World::update_unloading(EntityId id)
{
	Entity& transport = entities[id];
	if (transport.is_moving) return;
	const std::optional<CellIndex> landing = grid.find_closest_of_kind(transport.position, Terrain::Land);
	if (!landing || get_length(grid.get_center(*landing) - transport.position) > landing_range + get_type(transport).radius)
	{
		set_order(transport, Order::Idle);
		return;
	}
	// what was built or destroyed in this tick changes the areas
	const uint32_t area = grid.get_area(*landing);
	if (area == NavGrid::no_area) return;
	const std::vector<EntityId> passengers = std::exchange(transport.passengers, {});
	for (const EntityId passenger : passengers)
	{
		Entity& entity = entities[passenger];
		entity.carrier.reset();
		entity.position = grid.get_center(*landing);
		entity.previous_position = entity.position;
		entity.facing = transport.facing;
		entity.previous_facing = entity.facing;
		set_order(entity, get_type(entity).damage > 0 && !get_type(entity).is_worker ? Order::AttackMove : Order::Move);
		// it is still there if it boarded in this tick
		if (!std::ranges::contains(movable_entities, passenger)) movable_entities.push_back(passenger);
	}
	const Vec2 target = transport.unload_target;
	set_order(transport, Order::Idle);
	if (passengers.empty()) return;
	const std::vector<Vec2> starts(passengers.size(), grid.get_center(*landing));
	send_group(passengers, find_places(passengers, starts, grid, area, target, Formation()), grid, area);
	for (const EntityId passenger : passengers)
	{
		if (entities[passenger].order == Order::AttackMove) entities[passenger].attack_move_destination = entities[passenger].destination;
	}
}

void World::update_building(EntityId id)
{
	// towers
	{
		Entity& building = entities[id];
		const EntityType& type = get_type(building);
		if (building.ticks_to_build > 0 || building.is_frozen) return;
		if (building.burning_ticks > 0 && !burn(id)) return;
		if (building.ability_ticks > 0) building.ability_ticks--;
		if (building.effect_ticks > 0) building.effect_ticks--;
		if (building.disabled_ticks > 0)
		{
			building.disabled_ticks--;
			return;
		}
		if (building.ticks_until_attack > 0) building.ticks_until_attack--;
		if (!type.auras.empty() && (tick_count + id) % ticks_per_second == 0) heal_around(building);
		if ((type.damage > 0 || type.converts) && building.ticks_until_attack == 0)
		{
			const bool has_target = building.order == Order::Attack && can_attack(building, entities[building.target]) && is_in_range(building, entities[building.target]);
			if (has_target && type.converts) work_on_conversion(building);
			else if (has_target) strike(building, building.target);
			else if ((tick_count + id) % ticks_between_looks == 0 && !look_for_enemy(building, type.attack_range)) building.order = Order::Idle;
		}
	}
	if (get_type(entities[id]).hangar_capacity > 0) update_hangar(id);
	const uint32_t ticks_per_food = get_type(entities[id]).ticks_per_food;
	uint32_t& food = players[entities[id].player].resources[std::size_t(Resource::Food)];
	if (ticks_per_food > 0 && (tick_count + id) % ticks_per_food == 0 && entities[id].player != 0 && food < max_resources)
	{
		food++;
		players[entities[id].player].statistics.gathered[std::size_t(Resource::Food)]++;
	}
	update_production(id);
}

void World::update_production(EntityId id)
{
	if (entities[id].queue.empty()) return;
	const Tech& tech = rules.techs[entities[id].queue.front()];
	const PlayerId player_id = entities[id].player;
	Player& player = players[player_id];
	const uint32_t ticks = get_ticks(player_id, tech, entities[id].type);
	if (entities[id].queue_ticks > 0 && entities[id].total_queue_ticks > 0) entities[id].queue_ticks = uint32_t(uint64_t(entities[id].queue_ticks) * ticks / entities[id].total_queue_ticks);
	entities[id].total_queue_ticks = ticks;
	if (player.works_fast) entities[id].queue_ticks = ticks;
	else if (entities[id].queue_ticks < ticks) entities[id].queue_ticks++;
	if (entities[id].queue_ticks < ticks) return;
	if (tech.advances_epoch()) advance_epoch(player_id);
	else if (tech.research) finish_research(player_id, *tech.research);
	else if (!tech.type) do_upgrades(player_id, tech);
	else
	{
		// it may have been upgraded meanwhile
		const uint32_t type_index = get_current_type(player_id, *tech.type);
		const EntityType& type = rules.types[type_index];
		if (player.population + type.population > get_max_population(player_id))
		{
			// what needs no room goes first
			std::vector<uint32_t>& queue = entities[id].queue;
			const auto next = std::ranges::find_if(queue, [&](uint32_t other) { return !rules.techs[other].type; });
			if (next == queue.end()) return;
			std::rotate(queue.begin(), next, next + 1);
			entities[id].queue_ticks = 0;
			return;
		}
		if (type.is_plane && get_type(entities[id]).hangar_capacity > 0)
		{
			// it waits until there is room
			if (entities[id].passengers.size() >= get_type(entities[id]).hangar_capacity) return;
			const EntityId plane = add_entity(type_index, player_id, entities[id].position, entities[id].facing);
			park(plane, id);
			player.statistics.units_trained++;
			if (mission) mission->count_training(entities[plane]);
			if (const std::optional<Vec2> rally_point = entities[id].rally_point)
			{
				set_order(entities[plane], Order::Move);
				move_to(entities[plane], *rally_point);
			}
			entities[id].queue.erase(entities[id].queue.begin());
			entities[id].queue_ticks = 0;
			return;
		}
		// next to the building, on the side where they go
		const Entity& building = entities[id];
		const Vec2 target = building.rally_point.value_or(building.position - Vec2{Fixed(), Fixed::from_int(get_type(building).size)});
		const Fixed distance = Fixed::from_ratio(get_type(building).size, 2) + Fixed::from_ratio(1, 2);
		const Vec2 direction = normalize(target - building.position);
		Vec2 position = building.position + direction * distance;
		if (type.medium != Medium::Air)
		{
			const std::optional<CellIndex> cell = grid.find_closest_of_kind(position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
			if (!cell) return;
			position = grid.get_center(*cell);
		}
		else if (!grid.find_cell(position)) position = building.position;
		const EntityId unit = add_entity(type_index, player_id, position, direction == Vec2() ? Vec2{Fixed::from_int(1), Fixed()} : direction);
		player.statistics.units_trained++;
		if (mission) mission->count_training(entities[unit]);
		go_to_rally_point(unit, id);
	}
	entities[id].queue.erase(entities[id].queue.begin());
	entities[id].queue_ticks = 0;
}

std::optional<EntityId> World::find_enemy(const Entity& entity, Fixed range, bool only_units) const
{
	if (get_type(entity).ammunition > 0 && entity.attacks_left == 0) return std::nullopt;
	if (get_type(entity).is_animal || (!has_free_hand(entity) && !entity.guarded && entity.stance == Stance::Peaceful)) return std::nullopt;
	const Fixed sight = get_type(entity).sight_range;
	const bool needs_help = range > sight && get_type(entity).speed > Fixed();
	std::optional<EntityId> best;
	Fixed closest = range;
	// units first, as they fight back
	const auto visit = [&](EntityId id)
	{
		const Entity& other = entities[id];
		if (!other.is_alive || !can_attack(entity, other)) return;
		// between their edges, as for attacks
		const Fixed distance = std::max(get_distance(entity, other) - get_type(entity).radius - get_type(other).radius, Fixed());
		if (distance > closest || (best && distance == closest) || !fits_stance(entity, other) || !can_get_in_range(entity, other)) return;
		if (needs_help && distance > sight && !is_seen_by_team(entity.player, other)) return;
		best = id;
		closest = distance;
	};
	constexpr int64_t largest_radius = 2;
	const int64_t reach = (range + get_type(entity).radius).floor() + 1 + largest_radius + int64_t(get_type(entity).size / 2);
	const int64_t last = int64_t(grid.get_size()) - 1;
	const int64_t cell_x = entity.position.x.floor();
	const int64_t cell_y = entity.position.y.floor();
	for (int64_t y = std::max<int64_t>(cell_y - reach, 0); y <= std::min(cell_y + reach, last); y++)
	{
		for (int64_t x = std::max<int64_t>(cell_x - reach, 0); x <= std::min(cell_x + reach, last); x++)
		{
			for (const EntityId id : get_movable_in_cell(grid.get_index(uint32_t(x), uint32_t(y)))) visit(id);
		}
	}
	if (!best && !only_units)
	{
		for (const EntityId id : buildings) visit(id);
	}
	return best;
}

bool World::is_in_range(const Entity& entity, const Entity& target) const
{
	const EntityType& type = get_type(entity);
	return get_distance(entity, target) <= type.attack_range + type.radius + get_type(target).radius;
}

bool World::look_for_enemy(Entity& entity, Fixed range, bool only_units)
{
	const std::optional<EntityId> enemy = find_enemy(entity, range, only_units);
	if (enemy) attack_on_its_own(entity, *enemy);
	return enemy.has_value();
}

void World::fire_on_the_move(EntityId id)
{
	Entity& entity = entities[id];
	const EntityType& type = get_type(entity);
	if (entity.aim && (!can_attack(entity, entities[*entity.aim]) || !is_in_range(entity, entities[*entity.aim]))) entity.aim.reset();
	if ((tick_count + id) % ticks_between_looks == 0) entity.aim = find_enemy(entity, type.attack_range, false);
	if (entity.aim && entity.ticks_until_attack == 0) strike(entity, *entity.aim);
}

bool World::can_attack(const Entity& attacker, const Entity& target) const
{
	const EntityType& type = get_type(attacker);
	const EntityType& target_type = get_type(target);
	if (!target.is_on_map() || target.is_hidden || !are_enemies(attacker.player, target.player)) return false;
	if (type.converts)
	{
		if (!target.passengers.empty() || is_protected(target)) return false;
		if (target_type.speed > Fixed()) return !target_type.is_unique && (!target_type.converts || type.converts_priests);
		// but not what holds a town together
		const bool is_center = std::ranges::all_of(target_type.accepts, std::identity());
		if (is_center && type.skills.takes_towns && target_type.is_building) return target.ticks_to_build == 0;
		return type.converts_buildings && target_type.is_building && target.ticks_to_build == 0 && !is_center && !target_type.is_wonder && !target_type.is_wall && !target_type.is_gate && !target_type.is_bridge && !target.gate_group;
	}
	if (type.damage == 0 || target_type.hit_points == 0) return false;
	if (target_type.family >= rules.family_percentages.size()) return true;
	const std::vector<uint32_t>& percentages = rules.family_percentages[target_type.family];
	return type.attack_class >= percentages.size() || percentages[type.attack_class] > 0;
}

bool World::can_hurt(const Entity& attacker, const Entity& target) const
{
	if (can_attack(attacker, target)) return true;
	const EntityType& type = get_type(attacker);
	const EntityType& target_type = get_type(target);
	if (!target.is_on_map() || type.damage == 0 || type.converts || attacker.is_carcass || target.is_carcass) return false;
	const bool is_hunt = attacker.player != 0 && target_type.is_animal;
	const bool is_defense = type.is_animal && target.player != 0 && !target_type.is_animal;
	if (!is_hunt && !is_defense) return false;
	if (target_type.family >= rules.family_percentages.size()) return true;
	const std::vector<uint32_t>& percentages = rules.family_percentages[target_type.family];
	return type.attack_class >= percentages.size() || percentages[type.attack_class] > 0;
}

void World::strike(Entity& attacker, EntityId target_id)
{
	const EntityType& type = get_type(attacker);
	attacker.ticks_until_attack = std::max(type.ticks_between_attacks, 1u);
	if (attacker.attacks_left > 0) attacker.attacks_left--;
	Shot shot{.attacker = EntityId(&attacker - entities.data()), .target = target_id, .target_position = entities[target_id].position, .hits_place = type.splash_radius > Fixed()};
	const Fixed distance = get_distance(attacker, entities[target_id]) + (type.medium == Medium::Air ? flight_height : Fixed());
	if (type.shot_speed > Fixed() && distance > min_shot_distance)
	{
		shot.total_ticks = std::max(uint32_t((distance / type.shot_speed).floor()), 1u);
		shot.ticks_left = shot.total_ticks;
		shots.push_back(shot);
	}
	else land(shot);
}

void World::update_shots()
{
	for (Shot& shot : shots)
	{
		shot.ticks_left--;
		if (!shot.hits_place && entities[shot.target].is_on_map()) shot.target_position = entities[shot.target].position;
	}
	// in the order in which they were shot
	std::vector<Shot> landing;
	std::ranges::copy_if(shots, std::back_inserter(landing), [](const Shot& shot) { return shot.ticks_left == 0; });
	std::erase_if(shots, [](const Shot& shot) { return shot.ticks_left == 0; });
	for (const Shot& shot : landing) land(shot);
}

void World::land(const Shot& shot)
{
	const Entity& attacker = entities[shot.attacker];
	const EntityType& type = shot.weapon_type ? rules.types[*shot.weapon_type] : get_type(attacker);
	if (!shot.hits_place)
	{
		if (can_hurt(attacker, entities[shot.target])) hurt(attacker, type, shot.target);
		return;
	}
	std::vector<EntityId> hit;
	const Medium medium = get_type(entities[shot.target]).medium;
	const auto visit = [&](EntityId id)
	{
		const Entity& other = entities[id];
		const bool is_target = shot.weapon_type ? other.is_on_map() && get_type(other).hit_points > 0 && are_enemies(attacker.player, other.player) : can_attack(attacker, other);
		// missiles and bombs were not aimed at anybody, and hit whatever isn't in the air
		const bool is_in_reach = shot.weapon_type ? get_type(other).medium != Medium::Air : get_type(other).medium == medium;
		if (!is_target || !is_in_reach) return;
		const Fixed extent = get_type(other).size > 0 ? Fixed::from_ratio(get_type(other).size, 2) : get_type(other).radius;
		if (get_length(other.position - shot.target_position) <= type.splash_radius + extent) hit.push_back(id);
	};
	for (const EntityId id : movable_entities) visit(id);
	for (const EntityId id : buildings) visit(id);
	// the parts of a gate share their hit points
	std::vector<EntityId> hit_gates;
	for (const EntityId id : hit)
	{
		if (const std::optional<EntityId> gate = entities[id].gate_group)
		{
			if (std::ranges::contains(hit_gates, *gate)) continue;
			hit_gates.push_back(*gate);
		}
		hurt(attacker, type, id);
	}
}

void World::hurt(const Entity& attacker, const EntityType& type, EntityId target_id)
{
	Entity& target = entities[target_id];
	if (target.warp_ticks > 0 || target.is_invincible) return;
	const EntityType& target_type = get_type(target);
	uint64_t percentage = 100;
	if (target_type.family < rules.family_percentages.size() && type.attack_class < rules.family_percentages[target_type.family].size()) percentage = rules.family_percentages[target_type.family][type.attack_class];
	percentage *= rules.weapon_percentages[target_type.weapon][type.weapon];
	uint64_t full_damage = type.damage * percentage / 10000;
	// buildings don't care
	const uint32_t attacker_morale = type.speed > Fixed() ? get_morale(attacker) : 0;
	const uint32_t target_morale = target_type.speed > Fixed() ? get_morale(target) : 0;
	if (attacker_morale != target_morale) full_damage = full_damage * (10 + attacker_morale) / (10 + target_morale);
	if (stands_higher(attacker, target)) full_damage = full_damage * (100 + civilizations[attacker.player].high_ground) / 100;
	if (attacker.effect_ticks > 0 && type.skills.ability == Ability::Frenzy) full_damage = full_damage * frenzy_damage / 100;
	if (attacker.fear_ticks > 0) full_damage = full_damage * fear_damage / 100;
	if (target.fear_ticks > 0) full_damage = full_damage * 100 / fear_damage;
	if (target.shield_ticks > 0) full_damage = full_damage * shield_damage / 100;
	full_damage = full_damage * players[attacker.player].damage_percentage / 100;
	const uint32_t damage = uint32_t(full_damage);
	const uint32_t armor = std::min(target_type.armor[type.weapon], damage - damage / min_damage_divisor);
	const uint32_t taken = std::max(damage - armor, 1u);
	if (target.hit_points <= taken && target_type.is_animal)
	{
		// it stays there until everything is taken
		set_order(target, Order::Idle);
		target.is_carcass = true;
		target.hit_points = target_type.hit_points;
		return;
	}
	if (target.hit_points <= taken && mission && attacker.player != 0 && target_type.claims_territory && mission->is_captured(attacker.player, target_id, target.player))
	{
		constexpr uint32_t captured_part = 4;
		change_owner(target_id, attacker.player);
		target.hit_points = std::max(target_type.hit_points / captured_part, 1u);
		return;
	}
	if (target.hit_points <= taken)
	{
		target.hit_points = 0;
		count_kill(attacker.player, target);
		if (are_enemies(attacker.player, target.player)) apply_kill(attacker, target);
		remove_entity(target_id);
		return;
	}
	target.hit_points -= taken;
	if (target_type.is_building && type.skills.sets_on_fire) target.burning_ticks = ticks_to_burn;
	if (target_type.is_building && type.skills.disables_buildings) target.disabled_ticks = ticks_disabled;
	update_gate(target_id);
	// Whoever has nothing better to do defends itself. Workers go on.
	const EntityId attacker_id = EntityId(&attacker - entities.data());
	if (attacker.is_on_map() && tick_count >= target.next_alarm_tick)
	{
		target.next_alarm_tick = tick_count + ticks_between_alarms;
		call_for_help(target, attacker_id);
	}
	if (target_type.speed == Fixed() || target.is_going_home || !can_hurt(target, attacker) || !can_get_in_range(target, attacker)) return;
	const bool attacks_building = target.order == Order::Attack && target.is_target_automatic && get_type(entities[target.target]).is_building;
	if (target.order != Order::Idle && target.order != Order::AttackMove && target.order != Order::Guard && !attacks_building) return;
	if (!fits_stance(target, attacker)) return;
	attack_on_its_own(target, attacker_id);
	target.revenge_ticks = revenge_ticks;
}

void World::apply_kill(const Entity& attacker, const Entity& victim)
{
	const EntityType& type = get_type(victim);
	if (type.is_worker && type.medium == Medium::Land && civilizations[attacker.player].enslaves_workers) defectors.push_back({.type = victim.type, .player = attacker.player, .position = std::nullopt});
	const bool can_change_sides = type.speed > Fixed() && type.medium == Medium::Land && !type.is_unique && !type.converts && victim.passengers.empty();
	if (can_change_sides && get_type(attacker).skills.recruits_defeated && (tick_count + EntityId(&victim - entities.data())) % defeated_per_recruit == 0) defectors.push_back({.type = victim.type, .player = attacker.player, .position = victim.position});
	const uint32_t refund = civilizations[victim.player].refund;
	if (refund == 0 || type.is_building) return;
	const auto origin = std::ranges::find(rules.techs, std::optional(victim.type), &Tech::type);
	if (origin == rules.techs.end()) return;
	const Resources costs = get_costs(victim.player, *origin);
	for (std::size_t i = 0; i < resource_count; i++) players[victim.player].resources[i] += costs[i] * refund / 100;
}

void World::add_defectors()
{
	for (const auto& [type, player, position] : std::exchange(defectors, {}))
	{
		if (players[player].population + rules.types[type].population > get_max_population(player)) continue;
		if (position)
		{
			const EntityId id = add_entity(type, player, *position, get_building_facing(0));
			entities[id].hit_points = std::max(entities[id].hit_points / 3, 1u);
			continue;
		}
		// the first center of a town
		const auto center = std::ranges::find_if(buildings, [&, owner = player](EntityId id)
		{
			const Entity& building = entities[id];
			return building.player == owner && building.is_alive && building.ticks_to_build == 0 && std::ranges::all_of(get_type(building).accepts, std::identity());
		});
		if (center == buildings.end()) continue;
		const Entity& building = entities[*center];
		const std::optional<CellIndex> cell = grid.find_closest_of_kind(building.position - Vec2{Fixed(), Fixed::from_int(get_type(building).size)}, Terrain::Land);
		if (cell) add_entity(type, player, grid.get_center(*cell), get_building_facing(0));
	}
}

bool World::burn(EntityId id)
{
	Entity& building = entities[id];
	building.burning_ticks--;
	if (building.burning_ticks % ticks_per_second != 0) return true;
	if (building.hit_points <= burning_damage)
	{
		remove_entity(id);
		return false;
	}
	building.hit_points -= burning_damage;
	update_gate(id);
	return true;
}

bool World::can_hide(const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	const bool is_attacking = entity.order == Order::Attack || entity.ticks_until_attack > 0;
	if (type.skills.is_cloaked && !is_attacking) return true;
	if (type.skills.hides_when_idle && entity.quiet_ticks >= ticks_until_hidden) return true;
	if (!type.is_building || entity.ticks_to_build > 0) return false;
	return std::ranges::any_of(buildings, [&](EntityId id)
	{
		const Entity& other = entities[id];
		return other.is_alive && other.player == entity.player && other.effect_ticks > 0 && get_type(other).skills.ability == Ability::Cloak && get_distance(entity, other) <= cloak_range;
	});
}

bool World::is_enemy_close(const Entity& entity) const
{
	const Fixed range = notice_range + Fixed::from_ratio(get_type(entity).size, 2);
	const int64_t reach = range.floor() + 1;
	const int64_t last = int64_t(grid.get_size()) - 1;
	const int64_t cell_x = entity.position.x.floor();
	const int64_t cell_y = entity.position.y.floor();
	for (int64_t y = std::max<int64_t>(cell_y - reach, 0); y <= std::min(cell_y + reach, last); y++)
	{
		for (int64_t x = std::max<int64_t>(cell_x - reach, 0); x <= std::min(cell_x + reach, last); x++)
		{
			const auto is_close = [&](EntityId id) { return entities[id].is_on_map() && are_enemies(entities[id].player, entity.player) && get_length(entities[id].position - entity.position) <= range; };
			if (std::ranges::any_of(get_movable_in_cell(grid.get_index(uint32_t(x), uint32_t(y))), is_close)) return true;
		}
	}
	return std::ranges::any_of(buildings, [&](EntityId id)
	{
		const Fixed detection_range = get_type(entities[id]).detection_range;
		return detection_range > Fixed() && entities[id].is_alive && entities[id].ticks_to_build == 0 && are_enemies(entities[id].player, entity.player) && get_length(entities[id].position - entity.position) <= detection_range;
	});
}

void World::update_hiding()
{
	const auto update = [&](EntityId id)
	{
		Entity& entity = entities[id];
		if (!entity.is_on_map()) return;
		if (get_type(entity).skills.hides_when_idle)
		{
			const bool is_quiet = entity.order == Order::Idle && !entity.is_moving && entity.ticks_until_attack == 0;
			entity.quiet_ticks = is_quiet ? std::min(entity.quiet_ticks + 1, ticks_until_hidden) : 0;
		}
		// it shows itself at once, but hides later
		if (entity.is_hidden && !can_hide(entity)) entity.is_hidden = false;
		else if ((tick_count + id) % ticks_between_hiding_checks == 0) entity.is_hidden = can_hide(entity) && !is_enemy_close(entity);
	};
	for (const EntityId id : movable_entities) update(id);
	for (const EntityId id : buildings) update(id);
}

bool World::stands_higher(const Entity& entity, const Entity& other) const
{
	if (heights.empty() || get_type(entity).medium != Medium::Land || get_type(other).medium != Medium::Land) return false;
	const auto get_height = [&](const Entity& e)
	{
		const std::optional<CellIndex> cell = grid.find_cell(e.position);
		return cell ? heights[*cell] : Fixed();
	};
	return get_height(entity) - get_height(other) >= high_ground_difference;
}

// whether there is a place from which it could hit the target
bool World::can_get_in_range(const Entity& entity, const Entity& target) const
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	const Fixed range = type.attack_range + type.radius + get_type(target).radius;
	if (type.medium == Medium::Air || get_distance(entity, target) <= range) return true;
	if (type.speed == Fixed()) return false;
	if (can_reach(entity, target)) return true;
	const std::optional<CellIndex> start = nav.find_closest_of_kind(entity.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
	if (!start || nav.get_area(*start) == NavGrid::no_area) return false;
	const std::optional<CellIndex> closest = nav.find_closest_in_area(target.position, nav.get_area(*start));
	if (!closest) return false;
	const Fixed extent = Fixed::from_ratio(get_type(target).size, 2);
	return get_length(nav.get_center(*closest) - target.position) <= range + extent;
}

void World::heal_around(const Entity& healer)
{
	for (const Aura& aura : get_type(healer).auras)
	{
		if (aura.kind != Aura::Kind::Healing) continue;
		for (const EntityId id : movable_entities)
		{
			Entity& entity = entities[id];
			const EntityType& type = get_type(entity);
			if (!entity.is_on_map() || entity.hit_points >= type.hit_points || type.medium != aura.medium || entity.player == 0 || !are_friends(healer.player, entity.player)) continue;
			if (get_distance(entity, healer) <= aura.range) entity.hit_points = std::min(entity.hit_points + aura.amount, type.hit_points);
		}
	}
}

void World::work_on_conversion(Entity& entity)
{
	Entity& target = entities[entity.target];
	if (!can_attack(entity, target))
	{
		set_order(entity, Order::Idle);
		return;
	}
	const bool is_center = get_type(target).is_building && std::ranges::all_of(get_type(target).accepts, std::identity());
	if (++entity.work_ticks < (is_center ? town_conversion_factor : 1) * ticks_to_convert * (100 + civilizations[target.player].conversion_resistance) / 100) return;
	const uint32_t population = rules.types[target.type].population;
	players[target.player].population -= population;
	if (get_type(target).is_building)
	{
		// nobody goes on working there
		for (Entity& worker : entities)
		{
			if (worker.is_alive && worker.player == target.player && worker.target == entity.target && (worker.order == Order::Gather || worker.order == Order::Build)) set_order(worker, Order::Idle);
		}
	}
	// also of carriers
	for (const uint32_t tech : target.queue)
	{
		const Resources costs = get_costs(target.player, rules.techs[tech]);
		for (std::size_t i = 0; i < resource_count; i++) players[target.player].resources[i] += costs[i];
	}
	target.queue.clear();
	target.queue_ticks = 0;
	target.rally_point.reset();
	target.rally_target.reset();
	forget_orders(target);
	if (is_center)
	{
		const std::set<uint32_t> known = players[target.player].research;
		for (const uint32_t research : known)
		{
			// the crowns stay where they are
			if (!std::ranges::contains(rules.crowns, research, &Crown::gift)) finish_research(entity.player, research);
		}
	}
	if (mission) mission->count_conversion(entity.player, target);
	for (std::size_t i = 0; i < resource_count; i++) players[entity.player].resources[i] += civilizations[entity.player].conversion_reward[i];
	target.player = entity.player;
	players[target.player].population += population;
	target.hit_points = std::min(target.hit_points, get_type(target).hit_points);
	target.carried_resource.reset();
	target.carried_amount = 0;
	set_order(target, Order::Idle);
	set_order(entity, Order::Idle);
	entity.ticks_until_attack = ticks_between_conversions * 100 / (100 + get_type(entity).recharge_rate);
}

bool World::is_protected(const Entity& entity) const
{
	const auto protects = [&](EntityId id)
	{
		const Entity& building = entities[id];
		if (!building.is_on_map() || building.ticks_to_build > 0 || !are_friends(entity.player, building.player)) return false;
		return std::ranges::any_of(get_type(building).auras, [&](const Aura& aura) { return aura.kind == Aura::Kind::Protection && get_distance(entity, building) <= aura.range; });
	};
	return std::ranges::any_of(buildings, protects) || std::ranges::any_of(movable_entities, protects);
}

std::optional<EntityId> World::find_closest_storage(const Entity& entity, Resource resource) const
{
	std::optional<EntityId> best;
	Fixed closest;
	for (const EntityId id : buildings)
	{
		const Entity& building = entities[id];
		if (!building.is_alive || building.player != entity.player || building.ticks_to_build > 0 || !get_type(building).accepts[std::size_t(resource)]) continue;
		// ships unload at docks, and others don't swim
		if ((get_type(building).medium == Medium::Water) != (get_type(entity).medium == Medium::Water)) continue;
		const Fixed distance = get_length(building.position - entity.position);
		if ((best && distance >= closest) || !can_reach(entity, building)) continue;
		best = id;
		closest = distance;
	}
	return best;
}

std::optional<EntityId> World::find_closest_resource(const Entity& entity, Resource resource, Vec2 around) const
{
	std::optional<EntityId> best;
	Fixed closest = search_range;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		const Entity& other = entities[id];
		const EntityType& type = get_type(other);
		if (type.resource != resource || !other.is_alive || other.ticks_to_build > 0 || (other.player != 0 && other.player != entity.player)) continue;
		// workers on land don't fish, and the other way around
		if ((type.medium == Medium::Water) != (get_type(entity).medium == Medium::Water)) continue;
		const Fixed distance = get_length(other.position - around);
		if (distance >= closest || !can_reach(entity, other) || !has_room_for_worker(id, EntityId(&entity - entities.data()))) continue;
		best = id;
		closest = distance;
	}
	return best;
}

uint32_t World::count_workers(EntityId target) const
{
	return uint32_t(std::ranges::count_if(movable_entities, [&](EntityId id) { return entities[id].is_on_map() && entities[id].order == Order::Gather && entities[id].target == target; }));
}

bool World::has_room_for_worker(EntityId target, EntityId worker) const
{
	const uint32_t max_workers = get_type(entities[target]).max_workers;
	if (max_workers == 0 || (entities[worker].order == Order::Gather && entities[worker].target == target)) return true;
	return count_workers(target) < max_workers;
}

bool World::start_gathering(EntityId worker, EntityId target)
{
	Entity& entity = entities[worker];
	const std::optional<EntityId> place = has_room_for_worker(target, worker) ? target : find_closest_resource(entity, *get_type(entities[target]).resource, entities[target].position);
	if (place) set_order(entity, Order::Gather, *place);
	return place.has_value();
}

bool World::approach(Entity& entity, const Entity& target, Fixed range)
{
	const EntityType& type = get_type(entity);
	const EntityType& target_type = get_type(target);
	const Fixed reach = range + type.radius + (target_type.size > 0 ? Fixed() : target_type.radius);
	if (get_distance(entity, target) <= reach)
	{
		entity.approach_attempts = 0;
		if (entity.is_moving) stop(entity);
		return true;
	}
	const Vec2 place = get_place_of(target, entity);
	const bool has_moved = get_length(place - entity.destination) > chase_tolerance + Fixed::from_int(target_type.size);
	if (type.speed == Fixed() || (entity.is_moving && !has_moved) || tick_count < entity.next_path_tick) return false;
	if (!entity.is_moving && ++entity.approach_attempts > max_approach_attempts)
	{
		go_on(entity);
		return false;
	}
	entity.next_path_tick = tick_count + ticks_between_paths;
	move_to(entity, target_type.size > 0 && !target_type.is_bridge ? find_place_next_to(entity, target) : place);
	return false;
}

// like approach(), but right up to it if there is room
bool World::approach_work(Entity& entity, const Entity& target)
{
	const EntityType& target_type = get_type(target);
	const Fixed distance = get_distance(entity, target) - get_type(entity).radius - (target_type.size > 0 ? Fixed() : target_type.radius);
	// farms are worked on from within
	const bool is_field = target_type.size > 0 && !target_type.is_obstacle && !target_type.is_gate && !target_type.is_bridge;
	const Fixed inside = -get_type(entity).radius;
	if (!entity.is_moving && distance <= (is_field ? inside : max_contact_range)) return true;
	const bool has_tried = entity.is_moving ? entity.ticks_since_closest > ticks_until_crowded : entity.approach_attempts > 0;
	if (has_tried && distance <= work_range)
	{
		if (entity.is_moving) stop(entity);
		return true;
	}
	return approach(entity, target, is_field ? inside - contact_range : contact_range);
}

// the closest point at the side of something that takes up cells, or on it if it isn't in the way, where nobody stands yet
Vec2 World::find_place_next_to(const Entity& entity, const Entity& target) const
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	const std::optional<CellIndex> start = type.medium == Medium::Air ? std::nullopt : nav.find_closest_of_kind(entity.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
	if (!start) return target.position;
	const uint32_t area = nav.get_area(*start);
	const int64_t size = get_type(target).size;
	const bool is_obstacle = get_type(target).is_obstacle || get_type(target).is_gate;
	const Vec2 corner = get_first_cell(target.position, uint32_t(size));
	const int64_t first_x = corner.x.floor();
	const int64_t first_y = corner.y.floor();
	const Fixed margin = is_obstacle ? std::min(type.radius, Fixed::from_ratio(1, 2)) : Fixed::from_ratio(3, 10);
	const auto clamp_to = [](Fixed value, int64_t first, int64_t end, Fixed inset) { return std::clamp(value, Fixed::from_int(first) + inset, Fixed::from_int(end) - inset); };
	// where others stand or are about to
	std::vector<CellIndex> taken_cells;
	for (const EntityId id : movable_entities)
	{
		const Entity& other = entities[id];
		if (&other == &entity || !other.is_on_map() || get_type(other).medium != type.medium) continue;
		const Vec2 place = other.is_moving ? other.destination : other.position;
		const int64_t x = place.x.floor();
		const int64_t y = place.y.floor();
		if (x >= first_x - 1 && x <= first_x + size && y >= first_y - 1 && y <= first_y + size && nav.is_inside(x, y)) taken_cells.push_back(nav.get_index(uint32_t(x), uint32_t(y)));
	}
	std::optional<Vec2> best;
	Fixed lowest_cost;
	for (int64_t y = first_y - 1; y <= first_y + size; y++)
	{
		for (int64_t x = first_x - 1; x <= first_x + size; x++)
		{
			const bool is_beside_x = x < first_x || x >= first_x + size;
			const bool is_beside_y = y < first_y || y >= first_y + size;
			if ((is_beside_x || is_beside_y) != is_obstacle || !nav.is_inside(x, y)) continue;
			const CellIndex cell = nav.get_index(uint32_t(x), uint32_t(y));
			if (nav.get_area(cell) != area) continue;
			const Vec2 side{clamp_to(entity.position.x, first_x, first_x + size, Fixed()), clamp_to(entity.position.y, first_y, first_y + size, Fixed())};
			const Vec2 place{clamp_to(side.x, x, x + 1, margin), clamp_to(side.y, y, y + 1, margin)};
			Fixed cost = get_length(place - entity.position);
			if (is_beside_x && is_beside_y) cost += corner_cost;
			cost += taken_cost * Fixed::from_int(std::ranges::count(taken_cells, cell));
			if (best && cost >= lowest_cost) continue;
			best = place;
			lowest_cost = cost;
		}
	}
	return best.value_or(target.position);
}
} // namespace sim
