// How the computer uses aircraft: what it trains, its raids, and what it does against those of others.
#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <span>

#include "ai/computer_player.hpp"

namespace ai
{
using sim::Command;
using sim::Entity;
using sim::EntityId;
using sim::EntityType;
using sim::Fixed;
using sim::Order;
using sim::Tech;
using sim::Vec2;
using sim::World;

namespace
{
constexpr uint64_t ticks_per_minute = 60 * sim::ticks_per_second;
// soldiers on the ground come first
constexpr std::size_t min_soldier_count = 6;
constexpr Fixed max_defense_distance = Fixed::from_int(28);
// how many fighters it sends against each intruder
constexpr std::size_t fighters_per_intruder = 2;
// how close to a target something that can shoot down planes makes it dangerous
constexpr Fixed danger_distance = Fixed::from_int(9);
constexpr int64_t danger_weight = 6;
// how close units stand to each other to be a group
constexpr Fixed group_distance = Fixed::from_int(4);
constexpr int64_t min_group_size = 3;
constexpr int64_t max_group_size = 8;
constexpr int64_t cells_per_point = 10;
// hangars are only left by who is in good shape
constexpr uint32_t min_hit_points_percentage = 60;

// such as nuclear ones, which are expensive
bool has_one_bomb(const EntityType& type)
{
	return type.is_plane && type.ammunition == 1;
}
} // namespace

uint32_t get_damage_percentage(const sim::Rules& rules, const EntityType& attacker, const EntityType& target)
{
	if (target.family >= rules.family_percentages.size()) return 100;
	const std::vector<uint32_t>& percentages = rules.family_percentages[target.family];
	return attacker.attack_class < percentages.size() ? percentages[attacker.attack_class] : 100;
}

bool is_aircraft(const EntityType& type)
{
	return type.medium == sim::Medium::Air && type.speed > Fixed() && (type.damage > 0 || type.skills.ability == sim::Ability::DropTroops);
}

void ComputerPlayer::learn_roles(const World& world)
{
	const sim::Rules& rules = world.get_rules();
	if (roles.size() == rules.types.size()) return;
	roles.assign(rules.types.size(), Role::Other);
	const auto can_hit = [&](const EntityType& type, const auto& is_target)
	{
		return type.damage > 0 && !type.converts && std::ranges::any_of(rules.types, [&](const EntityType& target) { return is_target(target) && get_damage_percentage(rules, type, target) >= 100; });
	};
	const auto is_bomber = [](const EntityType& type) { return type.is_plane && type.ammunition > 0; };
	const auto is_building = [](const EntityType& type) { return type.is_building && type.hit_points > 0; };
	const auto is_soldier = [](const EntityType& type) { return type.medium == sim::Medium::Land && type.speed > Fixed() && type.damage > 0; };
	for (std::size_t i = 0; i < roles.size(); i++)
	{
		const EntityType& type = rules.types[i];
		if (type.is_plane && type.skills.ability == sim::Ability::DropTroops) roles[i] = Role::Paratroopers;
		else if (is_bomber(type) && type.damage > 0) roles[i] = Role::Bomber;
		else if (can_hit(type, is_bomber)) roles[i] = is_aircraft(type) ? Role::Fighter : Role::AntiAir;
		else if (is_aircraft(type) && (can_hit(type, is_building) || can_hit(type, is_soldier))) roles[i] = type.is_plane ? Role::Bomber : Role::Helicopter;
	}
	// a fifth of the usual damage is as good as nothing
	constexpr uint32_t useless_percentage = 20;
	for (std::size_t i = 0; i < roles.size(); i++)
	{
		const EntityType& type = rules.types[i];
		if (roles[i] != Role::Other || !is_soldier(type) || type.converts || type.is_worker) continue;
		const bool hits_buildings = can_hit(type, is_building);
		const bool hits_soldiers = std::ranges::any_of(rules.types, [&](const EntityType& target) { return is_soldier(target) && !target.is_worker && get_damage_percentage(rules, type, target) > useless_percentage; });
		if (hits_buildings && !hits_soldiers) roles[i] = Role::Siege;
	}
}

uint32_t ComputerPlayer::get_anti_air_goal(const Overview& overview) const
{
	if (overview.enemy_aircraft_count == 0) return 0;
	const uint32_t limit = difficulty == Difficulty::Easy ? 1 : difficulty == Difficulty::Normal ? 3 : 5;
	return std::min(1 + overview.enemy_aircraft_count / 3, limit);
}

uint32_t ComputerPlayer::get_hangar_goal() const
{
	return difficulty == Difficulty::Hard ? 2 : 1;
}

void ComputerPlayer::train_aircraft(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	const std::vector<Tech>& techs = world.get_rules().techs;
	const std::vector<EntityType>& types = world.get_rules().types;
	const std::span<const Entity> entities = world.get_entities();
	if (overview.soldiers.size() < min_soldier_count) return;
	static constexpr std::array<Role, 4> aircraft_roles{Role::Bomber, Role::Fighter, Role::Helicopter, Role::Paratroopers};
	std::array<uint32_t, aircraft_roles.size()> counts{};
	uint32_t plane_count = 0;
	uint32_t plane_limit = 0;
	const auto add = [&](uint32_t type)
	{
		const auto role = std::ranges::find(aircraft_roles, roles[type]);
		if (role == aircraft_roles.end()) return;
		counts[std::size_t(role - aircraft_roles.begin())]++;
		plane_count += types[type].is_plane ? 1 : 0;
	};
	for (const EntityId id : overview.aircraft) add(entities[id].type);
	for (const EntityId id : overview.buildings)
	{
		plane_limit += types[entities[id].type].hangar_capacity;
		for (const uint32_t tech : entities[id].queue)
		{
			if (techs[tech].type) add(*techs[tech].type);
		}
	}
	std::array<uint32_t, aircraft_roles.size()> goals = difficulty == Difficulty::Easy ? std::array<uint32_t, 4>{1, 1, 0, 0} : difficulty == Difficulty::Normal ? std::array<uint32_t, 4>{3, 2, 2, 1} : std::array<uint32_t, 4>{5, 3, 4, 2};
	// against those of others
	if (difficulty != Difficulty::Easy) goals[1] += std::min(overview.enemy_aircraft_count / 2, 4u);
	for (const EntityId id : overview.buildings)
	{
		if (!entities[id].queue.empty()) continue;
		std::optional<std::size_t> best_role;
		std::vector<uint32_t> choices;
		for (std::size_t role = 0; role < aircraft_roles.size(); role++)
		{
			// what is missing most in relation to what it wants
			if (counts[role] >= goals[role] || (best_role && counts[role] * goals[*best_role] >= counts[*best_role] * goals[role])) continue;
			std::vector<uint32_t> role_choices;
			for (uint32_t i = 0; i < techs.size(); i++)
			{
				if (!techs[i].type || roles[*techs[i].type] != aircraft_roles[role] || !world.is_available(player, uint32_t(i), entities[id].type) || !can_pay(world, techs[i])) continue;
				const EntityType& type = types[*techs[i].type];
				if ((type.is_plane && plane_count >= plane_limit) || (has_one_bomb(type) && difficulty != Difficulty::Hard)) continue;
				role_choices.push_back(i);
			}
			if (role_choices.empty()) continue;
			best_role = role;
			choices = std::move(role_choices);
		}
		if (!best_role) continue;
		// one of the two newest ones
		const std::size_t skipped = choices.size() > 2 ? choices.size() - 2 : 0;
		const uint32_t choice = choices[skipped + get_random(uint32_t(choices.size() - skipped))];
		commands.push_back(sim::TrainCommand{.player = player, .building = id, .tech = choice});
		pay(world, techs[choice]);
		add(*techs[choice].type);
	}
}

// what is worth it, and not too well defended
std::optional<EntityId> ComputerPlayer::find_raid_target(const World& world, Vec2 start, std::span<const EntityId> attackers)
{
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	std::vector<EntityId> enemies;
	for (EntityId id = 0; id < entities.size(); id++)
	{
		if (entities[id].is_on_map() && world.are_enemies(player, entities[id].player) && types[entities[id].type].medium != sim::Medium::Air) enemies.push_back(id);
	}
	// there can be thousands, so what is counted often is sorted out first
	std::vector<Vec2> units;
	std::vector<Vec2> soldiers;
	std::vector<Vec2> defenses;
	for (const EntityId id : enemies)
	{
		const Entity& entity = entities[id];
		const EntityType& type = types[entity.type];
		if (type.speed > Fixed()) units.push_back(entity.position);
		if (type.speed > Fixed() && type.damage > 0 && !type.is_worker) soldiers.push_back(entity.position);
		if (roles[entity.type] == Role::AntiAir && entity.ticks_to_build == 0) defenses.push_back(entity.position);
	}
	const auto count_around = [](Vec2 center, Fixed distance, const std::vector<Vec2>& positions)
	{
		// the same as comparing the length, which is rounded down, but without a root
		const int64_t limit = (distance.get_raw() + 1) * (distance.get_raw() + 1);
		int64_t count = 0;
		for (const Vec2 position : positions)
		{
			const int64_t x = (position.x - center.x).get_raw();
			const int64_t y = (position.y - center.y).get_raw();
			count += x * x + y * y < limit ? 1 : 0;
		}
		return count;
	};
	std::vector<bool> is_producer(types.size());
	for (const Tech& tech : world.get_rules().techs)
	{
		for (const uint32_t producer : tech.producers) is_producer[producer] = is_producer[producer] || tech.type.has_value();
	}
	std::optional<EntityId> best;
	int64_t best_score = 0;
	for (const EntityId id : enemies)
	{
		const Entity& entity = entities[id];
		const EntityType& type = types[entity.type];
		if (type.is_wall || type.is_gate || std::ranges::none_of(attackers, [&](EntityId attacker) { return world.can_attack(entities[attacker], entity); })) continue;
		int64_t value = 0;
		if (type.is_wonder) value = 40;
		else if (type.is_building)
		{
			value = type.hangar_capacity > 0 ? 14 : is_producer[entity.type] ? 10 : 6;
			// rather something that doesn't survive it
			uint64_t damage = 0;
			for (const EntityId attacker : attackers)
			{
				const EntityType& attacker_type = world.get_type(entities[attacker]);
				damage += uint64_t(attacker_type.damage) * attacker_type.ammunition * get_damage_percentage(world.get_rules(), attacker_type, type) / 100;
			}
			if (damage >= entity.hit_points) value += 8;
		}
		else
		{
			const int64_t group_size = count_around(entity.position, group_distance, units);
			if (group_size < min_group_size) continue;
			// an army is worth more than those who gather
			const int64_t soldier_count = count_around(entity.position, group_distance, soldiers);
			value = std::min(group_size, max_group_size) + 2 * std::min(soldier_count, max_group_size);
		}
		int64_t score = value - (sim::get_length(entity.position - start).floor()) / cells_per_point + get_random(8);
		// beginners don't think of that
		if (difficulty != Difficulty::Easy && !type.is_wonder) score -= count_around(entity.position, danger_distance, defenses) * danger_weight;
		if (score <= best_score) continue;
		best = id;
		best_score = score;
	}
	return best;
}

void ComputerPlayer::fly(const World& world, const Overview& overview, std::vector<Command>& commands)
{
	if (overview.aircraft.empty()) return;
	const std::span<const Entity> entities = world.get_entities();
	const std::vector<EntityType>& types = world.get_rules().types;
	std::vector<EntityId> bombers;
	std::vector<EntityId> fighters;
	std::vector<EntityId> helicopters;
	for (const EntityId id : overview.aircraft)
	{
		const Entity& entity = entities[id];
		const EntityType& type = world.get_type(entity);
		if (entity.order != Order::Idle || uint64_t(entity.hit_points) * 100 < uint64_t(type.hit_points) * min_hit_points_percentage) continue;
		// planes come home on their own, and are refueled there
		if (type.is_plane && (!entity.carrier || entity.attacks_left < type.ammunition || entity.flight_ticks_left < type.flight_ticks / 4 * 3)) continue;
		if (roles[entity.type] == Role::Bomber) bombers.push_back(id);
		else if (roles[entity.type] == Role::Fighter) fighters.push_back(id);
		// see use_abilities
		else if (roles[entity.type] != Role::Paratroopers) helicopters.push_back(id);
	}
	const Vec2 town = entities[overview.center.value_or(overview.aircraft[0])].position;

	// whoever comes close
	for (EntityId id = 0; id < entities.size() && !fighters.empty(); id++)
	{
		const Entity& intruder = entities[id];
		if (!intruder.is_on_map() || !world.are_enemies(player, intruder.player) || !is_aircraft(types[intruder.type]) || sim::get_length(intruder.position - town) > max_defense_distance) continue;
		std::size_t count = std::size_t(std::ranges::count_if(overview.aircraft, [&](EntityId own) { return entities[own].order == Order::Attack && entities[own].target == id; }));
		while (count < fighters_per_intruder && !fighters.empty() && world.can_attack(entities[fighters.back()], intruder))
		{
			commands.push_back(sim::InteractCommand{.player = player, .entities = {fighters.back()}, .target = id});
			fighters.pop_back();
			count++;
		}
	}

	const uint64_t tick = world.get_tick_count();
	std::vector<EntityId> attackers = bombers;
	std::ranges::copy(helicopters, std::back_inserter(attackers));
	// who can't afford more attacks with less after a while
	const bool has_waited = tick >= next_raid_tick + 3 * ticks_per_minute;
	const std::size_t raid_size = difficulty == Difficulty::Easy || has_waited ? 1 : difficulty == Difficulty::Normal ? 2 : 3;
	if (tick >= next_raid_tick && attackers.size() >= raid_size)
	{
		if (const std::optional<EntityId> target = find_raid_target(world, town, attackers))
		{
			const uint64_t minutes = difficulty == Difficulty::Easy ? 6 : difficulty == Difficulty::Normal ? 4 : 2;
			next_raid_tick = tick + minutes * ticks_per_minute;
			std::vector<EntityId> group;
			for (const EntityId id : attackers)
			{
				if (world.can_attack(entities[id], entities[*target])) commands.push_back(sim::InteractCommand{.player = player, .entities = {id}, .target = *target});
				else group.push_back(id);
			}
			if (difficulty != Difficulty::Easy)
			{
				// somebody stays at home if others have aircraft
				if (overview.enemy_aircraft_count > 0 && !fighters.empty()) fighters.pop_back();
				std::ranges::copy(fighters, std::back_inserter(group));
			}
			if (!group.empty()) commands.push_back(sim::MoveCommand{.player = player, .entities = group, .target = entities[*target].position, .attacks = true});
			return;
		}
		// it is too dangerous everywhere, or there is nothing left
		next_raid_tick = tick + ticks_per_minute;
	}
	// helicopters don't come home on their own
	std::vector<EntityId> strays;
	for (const EntityId id : overview.aircraft)
	{
		if (!types[entities[id].type].is_plane && entities[id].order == Order::Idle && sim::get_length(entities[id].position - town) > max_defense_distance) strays.push_back(id);
	}
	if (!strays.empty()) commands.push_back(sim::MoveCommand{.player = player, .entities = strays, .target = town, .attacks = false});
}
} // namespace ai
