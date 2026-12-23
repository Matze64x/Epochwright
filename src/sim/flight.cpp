// Planes live in hangars, which are airports and aircraft carriers. In the air they never stop.
#include <algorithm>
#include <optional>
#include <vector>

#include "sim/turn.hpp"
#include "sim/world.hpp"

namespace sim
{
namespace
{
constexpr Fixed half = Fixed::from_ratio(1, 2);
constexpr Fixed one = Fixed::from_int(1);
constexpr uint64_t ticks_between_decisions = 10;
// how far a plane rolls until it lifts off, and until it is as high as it gets
constexpr Fixed roll_distance = Fixed::from_int(3);
constexpr Fixed climb_distance = Fixed::from_int(4);
constexpr Fixed slowest = Fixed::from_ratio(3, 10);
// where it starts to land, behind the end of the runway or around a carrier
constexpr Fixed approach_distance = Fixed::from_int(4);
constexpr Fixed carrier_approach_distance = Fixed::from_int(6);
constexpr Fixed parking_distance = Fixed::from_ratio(6, 10);
constexpr uint32_t ticks_to_fall = 16;
// of its speed, that a bomb keeps on average while it falls
constexpr Fixed bomb_drift = half;
// how far around the middle of a small target it drops them
constexpr Fixed min_bombing_radius = one;
// guns only shoot ahead, as the cosine of the angle
constexpr Fixed aim = Fixed::from_ratio(9, 10);
constexpr Fixed arrival_distance = Fixed::from_int(2);
// between two planes that leave the same hangar
constexpr uint32_t ticks_between_launches = 3 * ticks_per_second;
constexpr uint32_t ticks_to_refuel = 15 * ticks_per_second;
constexpr uint32_t seconds_to_repair = 60;

Fixed clamp_to_unit(Fixed value)
{
	return std::clamp(value, Fixed(), one);
}

Fixed get_turn_radius(const EntityType& type)
{
	return type.speed / std::max(type.turn_rate, Fixed::from_ratio(1, 1000));
}
} // namespace

bool World::is_hangar_for(const Entity& plane, EntityId id) const
{
	const Entity& hangar = entities[id];
	return hangar.is_on_map() && hangar.player == plane.player && hangar.ticks_to_build == 0 && hangar.passengers.size() < get_type(hangar).hangar_capacity;
}

std::optional<EntityId> World::find_hangar(const Entity& plane) const
{
	std::optional<EntityId> best;
	Fixed closest;
	const auto visit = [&](EntityId id)
	{
		if (!is_hangar_for(plane, id)) return;
		const Fixed distance = get_length(entities[id].position - plane.position);
		if (best && distance >= closest) return;
		best = id;
		closest = distance;
	};
	for (const EntityId id : buildings) visit(id);
	for (const EntityId id : movable_entities) visit(id);
	return best;
}

bool World::has_hangar(PlayerId player) const
{
	return std::ranges::any_of(entities, [&](const Entity& entity) { return entity.is_on_map() && entity.player == player && entity.ticks_to_build == 0 && get_type(entity).hangar_capacity > 0; });
}

void World::park(EntityId plane_id, EntityId hangar_id)
{
	Entity& plane = entities[plane_id];
	plane.carrier = hangar_id;
	plane.position = entities[hangar_id].position;
	plane.previous_position = plane.position;
	plane.altitude = Fixed();
	plane.previous_altitude = Fixed();
	plane.flight_phase = FlightPhase::Flying;
	plane.is_going_home = false;
	plane.is_breaking_off = false;
	plane.rearm_ticks = 0;
	entities[hangar_id].passengers.push_back(plane_id);
}

// what those inside need, and whoever has an order leaves
void World::update_hangar(EntityId id)
{
	Entity& hangar = entities[id];
	if (hangar.launch_ticks > 0) hangar.launch_ticks--;
	std::optional<EntityId> next;
	for (const EntityId plane_id : hangar.passengers)
	{
		Entity& plane = entities[plane_id];
		const EntityType& type = get_type(plane);
		plane.position = hangar.position;
		plane.flight_ticks_left = std::min(plane.flight_ticks_left + type.flight_ticks / ticks_to_refuel + 1, type.flight_ticks);
		if (plane.attacks_left < type.ammunition && ++plane.rearm_ticks >= type.ticks_to_rearm)
		{
			plane.rearm_ticks = 0;
			plane.attacks_left++;
		}
		if ((tick_count + plane_id) % ticks_per_second == 0) plane.hit_points = std::min(plane.hit_points + std::max(type.hit_points / seconds_to_repair, 1u), type.hit_points);
		if (plane.order == Order::Attack && !can_attack(plane, entities[plane.target])) set_order(plane, Order::Idle);
		const bool is_ready = plane.flight_ticks_left >= type.flight_ticks / 4 * 3 && plane.attacks_left == type.ammunition;
		if (!next && is_ready && plane.order != Order::Idle) next = plane_id;
	}
	if (!next || hangar.launch_ticks > 0) return;
	hangar.launch_ticks = ticks_between_launches;
	std::erase(hangar.passengers, *next);
	Entity& plane = entities[*next];
	plane.carrier.reset();
	prepare_for_takeoff(plane, hangar);
	plane.previous_position = plane.position;
	plane.previous_facing = plane.facing;
	// it is still there if it came back in this tick
	if (!std::ranges::contains(movable_entities, *next)) movable_entities.push_back(*next);
}

void World::prepare_for_takeoff(Entity& plane, const Entity& hangar) const
{
	plane.position = hangar.position;
	plane.flight_phase = FlightPhase::TakingOff;
	plane.phase_distance = Fixed();
	plane.facing = get_type(hangar).runway_length > 0 ? get_runway_direction(hangar.facing) : hangar.facing;
}

void World::fly_ahead(Entity& plane, Fixed speed_factor) const
{
	const Vec2 position = plane.position + plane.facing * (get_type(plane).speed * speed_factor);
	const Fixed largest = Fixed::from_int(grid.get_size()) - Fixed::from_raw(1);
	plane.position = {std::clamp(position.x, Fixed(), largest), std::clamp(position.y, Fixed(), largest)};
	// it has to turn at the edge of the map
	if (plane.position != position) plane.is_breaking_off = false;
}

// over it and back again, for as long as this is called
void World::fly_to(Entity& plane, Vec2 target) const
{
	const EntityType& type = get_type(plane);
	const Vec2 offset = target - plane.position;
	const Fixed distance = get_length(offset);
	const Vec2 direction = normalize(offset);
	const Fixed turn_radius = get_turn_radius(type);
	// What is close and not ahead can't be reached by turning, so it gets away from it first.
	if (plane.is_breaking_off) plane.is_breaking_off = distance <= turn_radius * Fixed::from_ratio(5, 2) + one;
	else plane.is_breaking_off = dot(plane.facing, direction) < half && distance < turn_radius * Fixed::from_int(2);
	if (!plane.is_breaking_off && direction != Vec2()) plane.facing = turn(plane.facing, direction, type.turn_rate);
	plane.altitude = std::min(plane.altitude + type.speed / climb_distance, one);
	fly_ahead(plane, one);
}

void World::take_off(Entity& plane) const
{
	const Fixed factor = std::min(slowest + plane.phase_distance / roll_distance * (one - slowest), one);
	plane.phase_distance += get_type(plane).speed * factor;
	plane.altitude = clamp_to_unit((plane.phase_distance - roll_distance) / climb_distance);
	fly_ahead(plane, factor);
	if (plane.altitude >= one) plane.flight_phase = FlightPhase::Flying;
}

Vec2 World::get_landing_start(const Entity& hangar) const
{
	const EntityType& type = get_type(hangar);
	if (type.runway_length == 0) return hangar.position;
	const Fixed largest = Fixed::from_int(grid.get_size()) - half;
	const Vec2 start = hangar.position + get_runway_direction(hangar.facing) * (Fixed::from_ratio(type.size, 2) + Fixed::from_int(type.runway_length) + approach_distance);
	return {std::clamp(start.x, half, largest), std::clamp(start.y, half, largest)};
}

Fixed World::get_landing_reach(const EntityType& plane_type, const Entity& hangar) const
{
	return get_type(hangar).runway_length > 0 ? std::max(one, get_turn_radius(plane_type) * Fixed::from_ratio(7, 10)) : carrier_approach_distance;
}

// by flying there with a copy
std::vector<Vec2> World::get_flight_path(const Entity& entity) const
{
	constexpr uint32_t max_ticks = 90 * ticks_per_second;
	constexpr uint32_t ticks_between_points = 4;
	const bool is_inside = is_in_hangar(entity);
	if (!entity.is_on_map() && !is_inside) return {};
	const bool is_landing = entity.is_going_home && entity.home;
	Vec2 goal;
	Fixed reach = one;
	if (is_landing)
	{
		goal = get_landing_start(entities[*entity.home]);
		reach = get_landing_reach(get_type(entity), entities[*entity.home]);
	}
	else if (entity.order == Order::Attack) goal = entities[entity.target].position;
	else if (entity.order == Order::Move || entity.order == Order::Unload) goal = entity.destination;
	// it only waits there after it has arrived
	else if (entity.order == Order::AttackMove && entity.is_moving) goal = entity.attack_move_destination.value_or(entity.destination);
	else return {};
	std::vector<Vec2> path;
	Entity plane = entity;
	if (is_inside) prepare_for_takeoff(plane, entities[*entity.carrier]);
	for (uint32_t i = 0; i < max_ticks && plane.flight_phase != FlightPhase::Landing && get_length(goal - plane.position) > reach; i++)
	{
		if (plane.flight_phase == FlightPhase::TakingOff) take_off(plane);
		else fly_to(plane, goal);
		if (i % ticks_between_points == 0) path.push_back(plane.position);
	}
	path.push_back(is_landing ? entities[*entity.home].position : goal);
	return path;
}

void World::fly_home(EntityId id)
{
	Entity& plane = entities[id];
	const EntityType& type = get_type(plane);
	const Entity& hangar = entities[*plane.home];
	const Fixed runway_length = Fixed::from_int(get_type(hangar).runway_length);
	const Fixed extent = Fixed::from_ratio(get_type(hangar).size, 2);
	const Fixed turn_radius = get_turn_radius(type);
	const Fixed distance = get_length(hangar.position - plane.position);
	const bool has_runway = runway_length > Fixed();
	const Vec2 runway = get_runway_direction(hangar.facing);
	const Fixed length = has_runway ? extent + runway_length : carrier_approach_distance;
	if (plane.flight_phase != FlightPhase::Landing)
	{
		const Vec2 start = get_landing_start(hangar);
		fly_to(plane, start);
		if (get_length(start - plane.position) <= get_landing_reach(type, hangar)) plane.flight_phase = FlightPhase::Landing;
		return;
	}
	// along the middle of the runway, and down on its first half
	const Vec2 goal = has_runway ? hangar.position + runway * std::max(distance - Fixed::from_int(3), Fixed()) : hangar.position;
	const Fixed touchdown = has_runway ? extent + runway_length * half : one;
	plane.altitude = std::min(plane.altitude, clamp_to_unit((distance - touchdown) / (length - touchdown + (has_runway ? approach_distance : Fixed()))));
	const Vec2 direction = normalize(goal - plane.position);
	if (direction != Vec2()) plane.facing = turn(plane.facing, direction, type.turn_rate * Fixed::from_int(3));
	fly_ahead(plane, std::clamp(distance / length, slowest, one));
	const Fixed left = get_length(hangar.position - plane.position);
	if (left <= std::max(parking_distance, turn_radius * Fixed::from_ratio(1, 3))) park(id, *plane.home);
	// something went wrong
	else if (left > length + approach_distance + turn_radius * Fixed::from_int(4)) plane.flight_phase = FlightPhase::Flying;
}

// if it has nothing to do, or can't do it anymore
void World::consider_going_home(EntityId id)
{
	Entity& plane = entities[id];
	const EntityType& type = get_type(plane);
	const bool has_no_bombs = type.ammunition > 0 && plane.attacks_left == 0 && (plane.order == Order::Attack || plane.order == Order::AttackMove);
	const bool has_no_fuel = type.flight_ticks > 0 && plane.flight_ticks_left == 0;
	const std::optional<EntityId> hangar = find_hangar(plane);
	if (!hangar)
	{
		// it circles until there is room
		if (has_no_fuel && !has_hangar(plane.player))
		{
			remove_entity(id);
			return;
		}
		// nobody gives it new ones
		if (has_no_bombs && plane.order == Order::Attack) set_order(plane, Order::Idle);
		return;
	}
	if (plane.order != Order::Idle && !has_no_bombs && !has_no_fuel) return;
	// afterwards it goes on with what the player wanted, but doesn't return to where it only waited
	if (plane.order == Order::Attack && plane.is_target_automatic)
	{
		const std::optional<Vec2> destination = plane.attack_move_destination;
		set_order(plane, Order::Idle);
		if (destination)
		{
			plane.order = Order::AttackMove;
			plane.attack_move_destination = destination;
			move_to(plane, *destination);
		}
	}
	if (has_no_fuel && plane.order != Order::Attack) set_order(plane, Order::Idle);
	plane.is_going_home = true;
	plane.home = hangar;
}

void World::attack_from_air(Entity& plane)
{
	if (give_up_lost_target(plane))
	{
		fly_ahead(plane, one);
		return;
	}
	const EntityType& type = get_type(plane);
	const Entity& target = entities[plane.target];
	if (type.ammunition > 0)
	{
		drop_bombs(plane);
		return;
	}
	const Vec2 target_position = target.position;
	const Fixed distance = get_distance(plane, target) - get_type(target).radius;
	if (distance <= type.attack_range && dot(plane.facing, normalize(target_position - plane.position)) >= aim && plane.ticks_until_attack == 0) strike(plane, plane.target);
	fly_to(plane, target_position);
}

// Straight over the target, with one bomb after the other from its beginning to its end, and then back for the next time.
void World::drop_bombs(Entity& plane)
{
	const EntityType& type = get_type(plane);
	const Vec2 target_position = entities[plane.target].position;
	const Vec2 impact = plane.position + plane.facing * (type.speed * Fixed::from_int(ticks_to_fall) * bomb_drift);
	const Vec2 way = target_position - impact;
	const bool is_over = get_length(way) <= std::max(Fixed::from_ratio(get_type(entities[plane.target]).size, 2), min_bombing_radius) && plane.altitude >= one;
	// a single one is for the middle
	const bool is_time = type.ammunition > 1 || dot(plane.facing, way) <= type.speed;
	if (is_over && is_time && plane.ticks_until_attack == 0 && plane.attacks_left > 0 && grid.find_cell(impact))
	{
		plane.ticks_until_attack = std::max(type.ticks_between_attacks, 1u);
		plane.attacks_left--;
		shots.push_back({.attacker = EntityId(&plane - entities.data()), .target = plane.target, .target_position = impact, .ticks_left = ticks_to_fall, .total_ticks = ticks_to_fall, .hits_place = true, .start = plane.position});
	}
	if (is_over) fly_ahead(plane, one);
	else fly_to(plane, target_position);
}

void World::drop_troops(EntityId id)
{
	set_order(entities[id], Order::Idle);
	const PlayerId player = entities[id].player;
	const uint32_t type_index = get_current_type(player, get_type(entities[id]).skills.ability_type);
	const EntityType& type = get_type(player, type_index);
	const auto tech = std::ranges::find(rules.techs, std::optional(type_index), &Tech::type);
	const uint32_t count = entities[id].attacks_left;
	entities[id].attacks_left = 0;
	if (tech == rules.techs.end()) return;
	const Vec2 middle = entities[id].position;
	const Vec2 facing = entities[id].facing;
	for (uint32_t i = 0; i < count; i++)
	{
		const Resources costs = get_costs(player, *tech);
		if (!can_afford(player, costs) || players[player].population + type.population > get_max_population(player)) return;
		// in two rows along its way
		const Vec2 place = middle - facing * Fixed::from_int(i / 2) + Vec2{-facing.y, facing.x} * (i % 2 == 0 ? half : -half);
		const std::optional<CellIndex> cell = grid.find_closest_of_kind(place, Terrain::Land);
		if (!cell || get_length(grid.get_center(*cell) - place) > Fixed::from_int(3)) continue;
		pay(player, costs);
		add_entity(type_index, player, grid.find_cell(place) == cell ? place : grid.get_center(*cell), facing);
	}
}

void World::update_plane(EntityId id)
{
	Entity& plane = entities[id];
	const EntityType& type = get_type(plane);
	if (plane.ticks_until_attack > 0) plane.ticks_until_attack--;
	if (plane.revenge_ticks > 0) plane.revenge_ticks--;
	if (plane.flight_ticks_left > 0) plane.flight_ticks_left--;
	if (plane.flight_phase == FlightPhase::TakingOff)
	{
		take_off(plane);
		return;
	}
	const bool decides = (tick_count + id) % ticks_between_decisions == 0;
	if (plane.is_going_home && !is_hangar_for(plane, *plane.home))
	{
		plane.home = find_hangar(plane);
		plane.is_going_home = plane.home.has_value();
		plane.flight_phase = FlightPhase::Flying;
	}
	if (!plane.is_going_home && decides) consider_going_home(id);
	if (!plane.is_alive) return;
	if (plane.is_going_home)
	{
		fly_home(id);
		return;
	}
	plane.flight_phase = FlightPhase::Flying;
	switch (plane.order)
	{
	case Order::Move:
	case Order::AttackMove:
	{
		const Vec2 destination = plane.order == Order::Move ? plane.destination : plane.attack_move_destination.value_or(plane.destination);
		fly_to(plane, destination);
		if (get_length(destination - plane.position) <= arrival_distance)
		{
			// it stays there and attacks who comes close
			plane.order = Order::AttackMove;
			plane.attack_move_destination = destination;
			plane.is_moving = false;
		}
		if (plane.order == Order::AttackMove && decides && type.damage > 0) look_for_enemy(plane, type.sight_range);
		break;
	}
	case Order::Attack: attack_from_air(plane); break;
	case Order::Unload:
		fly_to(plane, plane.unload_target);
		if (get_length(plane.unload_target - plane.position) <= one && plane.altitude >= one) drop_troops(id);
		break;
	default: fly_to(plane, plane.destination); break;
	}
}
} // namespace sim
