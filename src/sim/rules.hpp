#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "sim/fixed.hpp"

namespace sim
{
constexpr int64_t ticks_per_second = 20;

enum class Medium : uint8_t
{
	Land,
	Water,
	Air
};

enum class Resource : uint8_t
{
	Food,
	Wood,
	Stone,
	Gold,
	Iron,
	// only in the second game
	Tin,
	Saltpeter,
	Oil,
	Uranium
};

constexpr std::size_t resource_count = 9;
// how many of them the first game has
constexpr std::size_t first_resource_count = 5;
// by Resource
using Resources = std::array<uint32_t, resource_count>;

constexpr std::size_t weapon_count = 6;

// what a player can improve for a type of unit
enum class Stat : uint8_t
{
	Damage,
	HitPoints,
	Speed,
	Range,
	// the first of those against each weapon
	Armor,
	// how fast a building trains, upgrades and researches
	Training = Armor + 6
};
constexpr std::size_t stat_count = std::size_t(Stat::Training) + 1;
static_assert(std::size_t(Stat::Training) == std::size_t(Stat::Armor) + weapon_count);

struct Improvement
{
	// How much is added per level, in percent. 0 can't be improved.
	std::array<uint32_t, stat_count> gains{};
	// for the first level, in percent of what the unit costs; the second one costs twice as much, and so on
	std::array<uint32_t, stat_count> costs{};
};

// something that is done with an AbilityCommand and then has to recharge
enum class Ability : uint8_t
{
	None,
	// does more damage for a while, for some of its hit points
	Frenzy,
	// a worker becomes a soldier
	Draft,
	// it explodes after a while
	PlantBomb,
	// hits any place on the map
	LaunchMissile,
	// hides the buildings around for a while
	Cloak,
	// completes the first unit in its queue at once for half its price
	Hurry,
	// a plane lets soldiers jump off at a place; each one costs what he usually does
	DropTroops,
	// a building sends the units around it to another place
	Teleport
};

// whether its target is a place that somebody chooses
constexpr bool has_target(Ability ability)
{
	return ability == Ability::LaunchMissile || ability == Ability::DropTroops || ability == Ability::Teleport;
}

// what only some civilizations and units can do
struct Skills
{
	Ability ability = Ability::None;
	// what the soldier becomes, or whose damage the bomb or missile does
	uint32_t ability_type = 0;
	Resources ability_costs{};
	// the epochs in which it can be used
	uint32_t first_ability_epoch = 0;
	uint32_t last_ability_epoch = UINT32_MAX;
	// only for teleporting: how many units, and how far
	uint32_t teleported_units = 0;
	Fixed teleport_range{};
	// enemies can't see it, unless they are close or it attacks
	bool is_cloaked = false;
	// the same, but only after it hasn't done anything for a while
	bool hides_when_idle = false;
	bool passes_forests = false;
	// converts the centers of towns as well, and learns what their owner knows
	bool takes_towns = false;
	// some of those that it defeats change sides
	bool recruits_defeated = false;
	bool sets_on_fire = false;
	// they don't work for a while after it hits them
	bool disables_buildings = false;

	bool operator==(const Skills&) const = default;
};

// what a civilization does better than others with a type of unit or building, in percent
struct Bonus
{
	// by Stat
	std::array<uint32_t, stat_count> gains{};
	uint32_t attack_rate = 0;
	uint32_t splash_radius = 0;
	// attacks until it has to go back, and how fast it gets them again
	uint32_t ammunition = 0;
	uint32_t cost_reduction = 0;
	uint32_t time_reduction = 0;
	uint32_t sight = 0;
	// not in percent: how many more can work there
	uint32_t workers = 0;
	// how much faster the energy for its powers comes back
	uint32_t energy_rate = 0;
	// adds to those of the type
	Skills skills{};
};

// what workers do to get resources
enum class Work : uint8_t
{
	// and collecting what grows on its own
	Hunting,
	Farming,
	Fishing,
	Woodcutting,
	StoneMining,
	GoldMining,
	IronMining,
	TinMining,
	SaltpeterMining,
	OilPumping,
	UraniumMining
};
constexpr std::size_t work_count = 11;
constexpr std::size_t first_work_count = 7;

// all of it in percent; without any, a player is like everybody else
struct Civilization
{
	// by type
	std::map<uint32_t, Bonus> types;
	// by Work, how much faster it goes
	std::array<uint32_t, work_count> gathering{};
	uint32_t population = 0;
	// how much longer it takes to convert its units
	uint32_t conversion_resistance = 0;
	// more damage for units on land that stand higher than their target
	uint32_t high_ground = 0;
	// what it belongs to, such as a part of the world; see Tech::group
	std::vector<uint32_t> groups{};
	// what it can do that others can't, see Tech::power
	std::optional<uint32_t> power{};
	// gets a worker for each one of the enemies on land that it kills
	bool enslaves_workers = false;
	// of what a unit cost, when an enemy kills it
	uint32_t refund = 0;
	// can pay with either of them for the other one
	bool swaps_gold_and_iron = false;
	// how much less of a resource everything costs
	std::array<uint32_t, resource_count> resource_reduction{};
	// how much more its traders earn
	uint32_t trade = 0;
	// what it gets for converting somebody, not in percent
	Resources conversion_reward{};
	// for a wonder: of what the next epoch costs
	uint32_t wonder_reward = 0;
	// some research of each new epoch is done at once
	bool has_free_research = false;
};

// EntityType::max_energy is in points, but it comes back in smaller parts
constexpr uint32_t energy_unit = 1000;

// What some units do with their energy. Unlike an Ability, a unit can have several.
struct Power
{
	enum class Kind : uint8_t
	{
		// go from one to another
		Plague,
		NanoVirus,
		// hurt everybody at a place for a while
		Malaria,
		Firestorm,
		Earthquake,
		// as well, but they go to where the victims are
		Hurricane,
		AntiMatterStorm,
		// hit one place after another in an area
		Volcano,
		MeteorStorm,
		// the enemies around fight worse
		BattleCry,
		// friends around take less damage
		Shield,
		// takes enemies out of the game for a while
		TimeWarp,
		// sends the units around to another place
		Teleport,
		// heals the friends around, for the damage in percent of their hit points
		Rally,
		// nearly completes what its player builds around, except wonders and what claims territory
		Construction,
		// completes what is first in the queues of its player's buildings around, if it is a unit
		Mobilization,
		// a building doesn't work for a while and loses the damage in percent of its hit points
		Sabotage,
		// takes the damage in percent of all resources from the owner of a building
		Theft
	};
	Kind kind = Kind::Plague;
	// what it needs
	uint32_t energy = 100;
	// how far away the target can be
	Fixed range;
	Fixed radius;
	// how long it, or its effect on each of them, lasts
	uint32_t ticks = 0;
	// between the times that it hurts somebody, and how many hit points it takes then
	uint32_t interval = 20;
	uint32_t damage = 0;
	// for diseases: how close others have to be, and how likely it is each time, in percent
	Fixed spread_radius;
	uint32_t spread_chance = 0;
	// of those that move, in cells per tick
	Fixed speed;
	// by type, whom it is for; empty for all units
	std::vector<bool> victims;
};

// in percent of the usual damage: of those who are afraid, and against those behind a shield
constexpr uint32_t fear_damage = 75;
constexpr uint32_t shield_damage = 50;

// whether somebody has to choose a place for it
constexpr bool has_target(Power::Kind kind)
{
	using enum Power::Kind;
	return kind != BattleCry && kind != Shield && kind != Rally && kind != Construction && kind != Mobilization;
}

// whether it is for a single building of an enemy
constexpr bool needs_building(Power::Kind kind)
{
	return kind == Power::Kind::Sabotage || kind == Power::Kind::Theft;
}
// of each resource
constexpr uint32_t max_theft = 300;

constexpr bool is_disease(Power::Kind kind)
{
	return kind == Power::Kind::Plague || kind == Power::Kind::NanoVirus;
}

// what something does to those around it
struct Aura
{
	enum class Kind : uint8_t
	{
		// the amount is in hit points per second
		Healing,
		// in levels, for friendly units
		Morale,
		// as well, but as many as there are houses around
		TownMorale,
		// nobody can be converted
		Protection,
		// calamities can't start there and don't do anything to friends
		Sanctuary,
		// workers of the same player gather faster, in percent
		Gathering
	};
	Kind kind = Kind::Healing;
	Fixed range;
	uint32_t amount = 0;
	// whom it heals
	Medium medium = Medium::Land;
};

struct EntityType
{
	Medium medium = Medium::Land;
	// cells per tick; 0 for what never moves
	Fixed speed;
	// how far it turns per tick, in radians
	Fixed turn_rate;
	Fixed radius;
	// How many cells in each direction it takes up, for what never moves; 0 for a point.
	uint32_t size = 0;
	// others can't walk over it
	bool is_obstacle = false;
	// how many cells along the second axis have to stay free of buildings and obstacles next to it, as wide as it is
	uint32_t runway_length = 0;

	// 0 for what can't be attacked
	uint32_t hit_points = 0;
	// 0 for what can't attack
	uint32_t damage = 0;
	Fixed attack_range;
	// around the target; 0 if nothing else is hit
	Fixed splash_radius;
	uint32_t ticks_between_attacks = 0;
	// of what it shoots, in cells per tick; 0 if it hits at once
	Fixed shot_speed;
	uint32_t weapon = 0;
	// against each weapon
	std::array<uint32_t, weapon_count> armor{};
	// row and column of the damage percentages, as the one that is attacked and as the attacker
	uint32_t family = 0;
	uint32_t attack_class = 0;
	Fixed sight_range;
	// attacks who is in range while it goes where it was sent
	bool fires_on_the_move = false;
	// lives in hangars and never stops in the air
	bool is_plane = false;
	// How long it can stay there until it goes home, for which it always has enough; 0 is endless. Without a home, it crashes then.
	uint32_t flight_ticks = 0;
	// how often it can attack until it has to go back to its hangar; 0 is endless
	uint32_t ammunition = 0;
	// for one more attack
	uint32_t ticks_to_rearm = 0;
	// how many planes it has room for
	uint32_t hangar_capacity = 0;
	// in percent of the usual speed
	uint32_t training_rate = 100;

	bool is_building = false;
	// can gather and build
	bool is_worker = false;
	// what workers get from it, and how much there is; 0 is endless
	std::optional<Resource> resource;
	uint32_t resource_amount = 0;
	// has to be killed before workers get anything from it
	bool is_animal = false;
	// how many can work there at once; 0 for any number
	uint32_t max_workers = 0;
	// what its improvements cost is based on the price of this one, if it has none itself
	std::optional<uint32_t> priced_type;
	// what workers can bring to it
	std::array<bool, resource_count> accepts{};
	uint32_t population = 0;
	// whether a player can only have one of them at a time
	bool is_unique = false;
	// in Rules::improvements
	std::optional<uint32_t> improvement;
	std::vector<Aura> auras;
	// in Rules::powers, for which it needs energy; what comes back in a tick is in thousandths
	std::vector<uint32_t> powers;
	uint32_t max_energy = 0;
	uint32_t energy_per_tick = 0;
	// attacks by making others change sides
	bool converts = false;
	// what it usually can't
	bool converts_priests = false;
	bool converts_buildings = false;
	// how much faster it can do it again, in percent
	uint32_t recharge_rate = 0;
	// raises the morale around town centers
	bool is_house = false;
	// owns the territory that it is in, if the map has any
	bool claims_territory = false;
	// can take the place of a wall of its player, such as a tower in it
	bool replaces_walls = false;
	// A gate takes up four of its cells: a tower at each end and a passage between them for friends, unless it is locked.
	bool is_gate = false;
	// Once it is finished, it is no entity anymore, but its cell has a road, where everybody walks faster.
	bool is_road = false;
	// from one bank to the other, over water that stays open for ships
	bool is_bridge = false;
	// can become a part of a gate
	bool is_wall = false;
	// how many units on land it can carry
	uint32_t capacity = 0;
	// whoever keeps one long enough wins
	bool is_wonder = false;
	// sells and buys resources for gold
	bool is_market = false;
	// Goes from one market to another for gold. How much it gets per trip for each 100 cells between them.
	uint32_t gold_per_trip = 0;
	// from how far away it sees enemies that hide
	Fixed detection_range{};
	// Can be built in territories that nobody owns, which enemies can't claim as long as it is there.
	bool holds_territory = false;
	// a farm without workers brings one food every that many ticks; 0 for all others
	uint32_t ticks_per_food = 0;
	Skills skills{};
};

// all that a player has of one type becomes the other one
struct Upgrade
{
	uint32_t old_type = 0;
	uint32_t new_type = 0;
};

// something to be found out once, which makes a player better
struct Research
{
	struct Change
	{
		// in percent of the usual ones
		uint32_t hit_points = 0;
		uint32_t damage = 0;
		Fixed speed;
		Fixed attack_range;
		Fixed sight_range;
		// instead of the usual ones
		std::optional<std::vector<Aura>> auras;
		bool converts_priests = false;
		bool converts_buildings = false;
		uint32_t recharge_rate = 0;
		// of what it costs and takes to make one, in percent
		uint32_t cost_reduction = 0;
		uint32_t time_reduction = 0;
	};

	// by type
	std::map<uint32_t, Change> types;
	// by Work, in percent of the usual time
	std::array<uint32_t, work_count> gathering_time_reduction{};
	// how many more a player can have
	uint32_t population = 0;
	// what has to be done before, in Rules::research
	std::optional<uint32_t> requirement;
};

// belongs to the player who was the first to do all research for it in the newest epoch so far
struct Crown
{
	// in Rules::research, by epoch
	std::vector<std::pair<uint32_t, std::vector<uint32_t>>> research_by_epoch;
	// what the player has as long as the crown is theirs, in Rules::research as well
	uint32_t gift = 0;
};

// how much a building can have in its queue
constexpr std::size_t max_queue_length = 10;
// at markets
constexpr uint32_t exchanged_amount = 100;
constexpr uint32_t gold_per_sale = 70;
constexpr uint32_t gold_per_purchase = 130;

// what a building trains or a worker builds, an upgrade, or the next epoch
struct Tech
{
	// what it creates
	std::optional<uint32_t> type;
	Resources costs{};
	uint32_t ticks = 0;
	// it is available from the first to the last of these epochs
	uint32_t first_epoch = 0;
	uint32_t last_epoch = 0;
	// Whoever could already use it in the game keeps it until this epoch, if it is later than the last one. So units stay as they are
	// until their player upgrades them, but only as long as there is something to upgrade them to.
	uint32_t kept_until = 0;
	// the types that offer it
	std::vector<uint32_t> producers;
	// Until a player has done them, only the old types are available, and afterwards only the new ones.
	std::vector<Upgrade> upgrades{};
	// the upgrades come with the first epoch, for nothing
	bool is_automatic = false;
	// in Rules::research
	std::optional<uint32_t> research{};
	// only for civilizations with this power, or only for those without the other one, which have something better
	std::optional<uint32_t> power{};
	std::optional<uint32_t> replacing_power{};
	// If there are any, all of the research in at least one of these has to be done.
	std::vector<std::vector<uint32_t>> required_research{};
	// only for civilizations of this group
	std::optional<uint32_t> group{};

	bool advances_epoch() const { return !type && upgrades.empty() && !research; }
};

struct Rules
{
	// the first ones that exist in this game
	std::size_t resource_count = first_resource_count;
	// those among them that this game has no use for
	std::array<bool, sim::resource_count> is_unused{};
	// whether players still have to do the research of the epoch that they start in
	bool has_research_of_first_epoch = false;
	std::vector<EntityType> types;
	std::vector<Tech> techs;
	// by the family of the defender, then by the class of the attacker; whoever is not in it takes all of the damage
	std::vector<std::vector<uint32_t>> family_percentages;
	// by the weapon of the defender, then by that of the attacker
	std::array<std::array<uint32_t, weapon_count>, weapon_count> weapon_percentages{};
	std::vector<Improvement> improvements;
	std::vector<Research> research;
	std::vector<Crown> crowns;
	uint32_t max_population = 200;
	// how many more there can be for each territory after the first one
	uint32_t population_per_territory = 0;
	// nobody gets further
	uint32_t last_epoch = UINT32_MAX;
	// how much a worker carries at once, and how long it takes to get one of it
	uint32_t carried_amount = 10;
	uint32_t ticks_per_resource = 16;
	// how long a wonder has to stand for a victory; 0 for never
	uint32_t ticks_to_wonder_victory = 0;
	// If there is one, whoever has none builds it instead of the usual center of a town, for these costs.
	struct Capitol
	{
		uint32_t type = 0;
		uint32_t replaced_type = 0;
		Resources costs{};
	};
	std::optional<Capitol> capitol{};
	// whether a resource is of any use in an epoch; workers don't have to get the others yet
	bool is_needed(std::size_t resource, uint32_t epoch) const;
	// see EntityType::powers
	std::vector<Power> powers{};
};

inline bool Rules::is_needed(std::size_t resource, uint32_t epoch) const
{
	// the others are only needed for a while
	constexpr std::size_t common_count = 4;
	if (resource >= resource_count || is_unused[resource]) return false;
	if (resource_count == first_resource_count || resource < common_count) return true;
	return std::ranges::any_of(techs, [&](const Tech& tech) { return tech.costs[resource] > 0 && tech.first_epoch <= epoch && epoch <= tech.last_epoch; });
}
} // namespace sim
