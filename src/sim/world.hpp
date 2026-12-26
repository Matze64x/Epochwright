#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "sim/command.hpp"
#include "sim/fixed.hpp"
#include "sim/mission.hpp"
#include "sim/nav_grid.hpp"
#include "sim/path_search.hpp"
#include "sim/rules.hpp"
#include "sim/script.hpp"

namespace sim
{
// of each kind that a player can have
constexpr uint32_t max_resources = 1000000;

enum class Order : uint8_t
{
	Idle,
	Move,
	// attacks enemies on the way
	AttackMove,
	Attack,
	Gather,
	Build,
	// on the way to a transport
	Board,
	Unload,
	// on the way to where it uses one of its powers
	UsePower,
	// stays close to somebody and attacks who comes close
	Guard,
	// goes to all places where nobody of its player has been
	Scout,
	// goes back and forth between two markets
	Trade
};

// one that an entity has in its queue
struct QueuedOrder
{
	enum class Kind : uint8_t
	{
		Move,
		AttackMove,
		Patrol,
		// whatever makes sense with the target
		Interact,
		Unload,
		Guard,
		Scout
	};

	Kind kind = Kind::Move;
	Vec2 position{};
	EntityId target = 0;
	// if it is slower than usual
	Fixed pace{};
	// where a patrol began, so others are queued before it
	bool is_origin = false;
};
constexpr std::size_t max_order_count = 32;

// a calamity that stays for a while
struct Disaster
{
	// in Rules::powers
	uint32_t power = 0;
	PlayerId player = 0;
	Vec2 position;
	Vec2 previous_position;
	// where it goes, of length 1 or 0
	Vec2 heading;
	uint32_t ticks_left = 0;
	// different for each
	uint64_t seed = 0;
};

// something in the air that does its damage when it arrives
struct Shot
{
	EntityId attacker = 0;
	EntityId target = 0;
	Vec2 target_position;
	uint32_t ticks_left = 0;
	uint32_t total_ticks = 0;
	// Flies to the place where the target was, and hits who is there. All others follow their target.
	bool hits_place = false;
	// a bomb, which falls from there
	std::optional<Vec2> start;
	// whose damage it does, if not that of the attacker
	std::optional<uint32_t> weapon_type;
};

enum class FlightPhase : uint8_t
{
	Flying,
	TakingOff,
	Landing
};

struct Entity
{
	uint32_t type = 0;
	PlayerId player = 0;
	// The dead stay in the list, so that the ids of the others don't change.
	bool is_alive = true;
	// in cells
	Vec2 position;
	// of length 1
	Vec2 facing;
	// of the previous tick, to draw the time between them
	Vec2 previous_position;
	Vec2 previous_facing;
	uint32_t hit_points = 0;
	// of a bridge, from its middle to one of its ends
	Vec2 span;
	// of a trader: the market that it goes to next, and whether it brings something from there
	std::optional<EntityId> trade_partner;
	bool has_goods = false;

	Order order = Order::Idle;
	// of Attack, Gather, Build and Board
	EntityId target = 0;
	// Attacks because an enemy came close, and goes on with what it did before.
	bool is_target_automatic = false;
	std::optional<Vec2> attack_move_destination;
	Stance stance = Stance::Guard;
	// Whom it guards, also while it attacks somebody for that.
	std::optional<EntityId> guarded;
	// What it does one after another. If the first one is started, it is the current order. Patrols come back at the end.
	std::vector<QueuedOrder> orders;
	bool has_started_orders = false;
	// how fast it goes to stay with its group; 0 for as fast as it can
	Fixed pace;
	// Where it goes back to after an attack that nobody ordered.
	std::optional<Vec2> guard_position;
	// whom it shoots at on the way to somewhere else
	std::optional<EntityId> aim;
	// when it can call for help again
	uint64_t next_alarm_tick = 0;
	uint32_t ticks_until_attack = 0;
	// on the way to the target
	uint64_t next_path_tick = 0;
	uint32_t approach_attempts = 0;
	// as long as it goes after an attacker, no matter how far away
	uint32_t revenge_ticks = 0;
	// for those with ammunition
	uint32_t attacks_left = 0;
	uint32_t rearm_ticks = 0;
	// For planes. How high it is, where 1 is as high as anything flies.
	Fixed altitude = Fixed::from_int(1);
	Fixed previous_altitude = Fixed::from_int(1);
	FlightPhase flight_phase = FlightPhase::Flying;
	// since it started to take off
	Fixed phase_distance;
	uint32_t flight_ticks_left = 0;
	// It gets away from its target to come back to it.
	bool is_breaking_off = false;
	// To its hangar. It goes on with its order when it has everything again.
	bool is_going_home = false;
	std::optional<EntityId> home;
	// for hangars, until the next one can leave
	uint32_t launch_ticks = 0;

	// for workers
	std::optional<Resource> carried_resource;
	uint32_t carried_amount = 0;
	bool is_returning = false;
	uint32_t work_ticks = 0;
	// what workers can still get from it
	uint32_t resource_left = 0;
	// an animal that was killed
	bool is_carcass = false;

	// how many more ticks a worker needs to complete the building
	uint32_t ticks_to_build = 0;
	uint32_t total_ticks_to_build = 0;
	// in Rules::techs, the first one is being worked on
	std::vector<uint32_t> queue;
	uint32_t queue_ticks = 0;
	// how many it needs, 0 before its first tick; if that changes on the way, what is done stays the same part of it
	uint32_t total_queue_ticks = 0;
	std::optional<Vec2> rally_point;
	std::optional<EntityId> rally_target;

	// The first of the entities that make up the same gate. They have the same hit points and state.
	std::optional<EntityId> gate_group;
	// a tower of a gate, where nobody gets through
	bool is_gate_tower = false;
	bool is_locked = false;

	// The transport or hangar that it is in. Meanwhile, it isn't on the map and its position means nothing.
	std::optional<EntityId> carrier;
	std::vector<EntityId> passengers;
	// where the passengers want to go
	Vec2 unload_target;

	// until it can use its ability again, and how long the last use has an effect
	uint32_t ability_ticks = 0;
	uint32_t effect_ticks = 0;
	// for buildings
	uint32_t burning_ticks = 0;
	uint32_t disabled_ticks = 0;
	// what is left for its powers, in thousandths
	uint32_t energy = 0;
	// with Order::UsePower
	uint32_t used_power = 0;
	Vec2 power_target;
	// The disease that it has or had, in Rules::powers, who is to blame, how long it still has it, and until when it can't get it again.
	std::optional<uint32_t> disease;
	PlayerId disease_player = 0;
	uint32_t disease_ticks = 0;
	uint64_t disease_end = 0;
	// what the powers of others do to it: fights worse, takes less damage, or can neither do anything nor be hurt
	uint32_t fear_ticks = 0;
	uint32_t shield_ticks = 0;
	uint32_t warp_ticks = 0;
	// how long it hasn't done anything, for those that hide then
	uint32_t quiet_ticks = 0;
	// from enemies, who can't attack it
	// what was gathered from it, only for what never runs out
	uint32_t gathered_amount = 0;
	bool is_hidden = false;
	// by a script: does nothing and can't get any orders
	bool is_frozen = false;
	// by a mission: its computer player leaves it alone
	bool is_reserved = false;
	bool is_invincible = false;
	// by a script, only for its looks
	uint32_t size_percentage = 100;

	bool is_moving = false;
	// where it is going in the end, and which point on the way it is heading for
	Vec2 destination;
	Vec2 waypoint;
	// the cells that lead to the destination; those before path_position are behind it
	std::vector<CellIndex> path;
	uint32_t path_position = 0;
	// to notice that it is stuck: how close it came to the waypoint, and when
	Fixed closest_distance;
	uint32_t ticks_since_closest = 0;
	uint32_t failed_attempts = 0;

	bool is_on_map() const { return is_alive && !carrier; }
	// without the current one
	std::span<const QueuedOrder> get_pending_orders() const { return std::span(orders).subspan(has_started_orders ? 1 : 0); }
};

// what a player has done, for the end of the game
struct Statistics
{
	struct Sample
	{
		uint32_t soldiers = 0;
		uint32_t workers = 0;
		uint64_t gathered = 0;
		uint32_t epoch = 0;
	};
	static constexpr uint64_t ticks_between_samples = 15 * ticks_per_second;

	// the first tick of each epoch after the one that it started in
	std::map<uint32_t, uint64_t> epoch_ticks;
	uint32_t units_trained = 0;
	uint32_t units_killed = 0;
	uint32_t units_lost = 0;
	uint32_t buildings_built = 0;
	uint32_t buildings_destroyed = 0;
	uint32_t buildings_lost = 0;
	uint32_t largest_army = 0;
	std::array<uint64_t, resource_count> gathered{};
	std::vector<Sample> samples;
};

struct Player
{
	// players of the same team don't attack each other
	uint32_t team = 0;
	uint32_t epoch = 0;
	Resources resources{};
	uint32_t population = 0;
	// has nothing left that could win the game
	bool is_defeated = false;
	// how long it has had a wonder
	uint32_t wonder_ticks = 0;
	// a cheat
	bool works_fast = false;
	// by type, how often each stat was improved
	std::map<uint32_t, std::array<uint8_t, stat_count>> improvement_levels;
	// what its types were upgraded to
	std::map<uint32_t, uint32_t> upgraded_types;
	// the one that it started in
	uint32_t first_epoch = 0;
	// in Rules::research
	std::set<uint32_t> research;
	// by player, whom it attacks; if it is empty, those of other teams
	std::vector<bool> enemies;
	// by player, who is a friend besides those of its team; only in missions
	std::vector<bool> allies;
	// by a mission
	std::optional<uint32_t> max_population;
	uint32_t damage_percentage = 100;
	uint32_t time_percentage = 100;
	uint32_t cost_percentage = 100;
	// In Rules::techs, what it can't have. What it is allowed to have doesn't need an epoch.
	std::set<uint32_t> forbidden_techs;
	std::set<uint32_t> allowed_techs;
	// in Rules::powers
	std::set<uint32_t> forbidden_powers;
	// by type, what a script has added to each unit
	struct Change
	{
		int64_t hit_points = 0;
		int64_t damage = 0;
		Fixed speed;
		Fixed attack_range;
		Fixed sight_range;
	};
	std::map<uint32_t, Change> changes;
	// Of squares with a side of scouted_cells, where its scouts have been. Empty if there are none.
	std::vector<bool> scouted;
	Statistics statistics;
};

// for cells that belong to none
constexpr uint16_t no_territory = UINT16_MAX;

struct Setup
{
	struct Entity
	{
		uint32_t type = 0;
		PlayerId player = 0;
		Vec2 position;
		Vec2 facing;
		// the position in the list of a transport or hangar that it is in
		std::optional<uint32_t> carrier{};
		// of bridges, see sim::Entity
		Vec2 span{};
	};
	struct Player
	{
		uint32_t team = 0;
		uint32_t epoch = 0;
		Resources resources{};
		Civilization civilization{};
		// see World's players
		std::vector<bool> enemies{};
		std::set<uint32_t> forbidden_techs{};
		std::set<uint32_t> allowed_techs{};
		std::set<uint32_t> forbidden_powers{};
		// what it has done already, besides everything of the earlier epochs
		std::vector<uint32_t> done_techs{};
	};

	uint32_t map_size = 0;
	std::vector<Terrain> terrain;
	// of the ground in each cell, in cells; none if all of it is flat
	std::vector<Fixed> heights;
	// The number of the territory that each cell belongs to. If there are any, players can only build in those that their team owns.
	std::vector<uint16_t> territories{};
	// the cells with roads
	std::vector<CellIndex> roads{};
	Rules rules;
	// Starts with nature. There can be entities of players that are not in it, who are all in the team 0.
	std::vector<Player> players;
	std::vector<Entity> entities;
	// for missions; it decides who wins
	std::optional<Script> script{};
	// makes one that does what the script can't; the script still has to be there
	std::function<std::unique_ptr<Mission>()> make_mission{};
};

// The state of a game. It only changes with tick(), and the same setup and commands lead to the same state on every machine.
class World
{
public:
	// throws a std::invalid_argument if the setup contradicts itself
	explicit World(const Setup& setup);

	void tick(std::span<const Command> commands);
	uint64_t get_tick_count() const { return tick_count; }
	std::span<const Entity> get_entities() const { return entities; }
	// with what its player's civilization and improvements add
	const EntityType& get_type(const Entity& entity) const { return get_type(entity.player, entity.type); }
	const EntityType& get_type(PlayerId player, uint32_t type) const { return player_types[player].empty() ? rules.types[type] : player_types[player][type]; }
	// for this player, as civilizations differ
	Resources get_costs(PlayerId player, const Tech& tech) const;
	uint32_t get_ticks(PlayerId player, const Tech& tech) const;
	// where it is made
	uint32_t get_ticks(PlayerId player, const Tech& tech, uint32_t producer) const;
	uint32_t get_max_population(PlayerId player) const;
	const Rules& get_rules() const { return rules; }
	std::span<const Player> get_players() const { return players; }
	const NavGrid& get_grid() const { return grid; }
	// the cells that have one, in the order in which they got it
	std::span<const CellIndex> get_roads() const { return roads; }
	// where this one can go
	const NavGrid& get_grid(const EntityType& type) const { return type.medium == Medium::Water && water_grid ? *water_grid : type.skills.passes_forests && forest_grid ? *forest_grid : grid; }
	// the team that has defeated all others, once there is one
	std::optional<uint32_t> get_winner() const;
	// that the first one attacks the second one
	bool are_enemies(PlayerId a, PlayerId b) const;
	// whether the first one sees what the second one does
	bool shares_sight(PlayerId a, PlayerId b) const { return are_friends(a, b); }
	// of the same team, or allies in a mission
	bool are_friends(PlayerId a, PlayerId b) const;
	// none if there is no script
	const Script* get_script() const { return script ? &*script : nullptr; }
	// none if there is no such mission
	const Mission* get_mission() const { return mission.get(); }
	const ScriptState& get_script_state() const { return script_state; }
	// of the day, from 0 to 23
	uint32_t get_hour() const;
	// those that match now, no matter how many there should be
	std::vector<EntityId> find_selected(uint32_t selector) const;
	bool can_afford(PlayerId player, const Resources& costs) const;
	// that the player's epoch allows it and that this type offers it
	// None for research. What a player builds may be something else than usual.
	std::optional<uint32_t> get_created_type(PlayerId player, const Tech& tech) const { return builds_capitol(player, tech) ? rules.capitol->type : tech.type; }
	bool is_available(PlayerId player, uint32_t tech_index, uint32_t producer_type) const;
	// whether the player's civilization can ever use it
	bool is_for(PlayerId player, const Tech& tech) const;
	// what the player has of this type now, after all upgrades
	uint32_t get_current_type(PlayerId player, uint32_t type) const;
	// whether a building fits there; the position has to be from align_building()
	bool can_build_at(const EntityType& type, Vec2 position, uint32_t direction = 0) const;
	bool has_territories() const { return !territories.empty(); }
	std::optional<uint32_t> get_territory(Vec2 position) const;
	// by territory, or 0 for those that nobody has claimed
	// by Rules::crowns; nobody has one at first
	struct CrownState
	{
		PlayerId holder = 0;
		// the epoch that it was won in, plus one
		uint32_t level = 0;
	};
	std::span<const CrownState> get_crowns() const { return crown_states; }
	std::span<const PlayerId> get_territory_owners() const { return territory_owners; }
	enum class TerritoryCheck : uint8_t
	{
		Allowed,
		// belongs to somebody else
		Foreign,
		// needs a building that claims it first
		Unclaimed,
		// for a building that would claim it: somebody has it, or is about to
		Claimed,
		// also for such a building: an outpost of an enemy is there
		Held,
		// can never be claimed
		Unclaimable
	};
	// whether the player can build there as far as territories are concerned
	TerritoryCheck check_territory(PlayerId player, const EntityType& type, Vec2 position) const;
	static constexpr uint32_t building_direction_count = 4;
	// that of a building, in quarter turns; a runway lies ahead of it
	static Vec2 get_building_facing(uint32_t direction);
	// the one of those that is closest to where a building faces
	static Vec2 get_runway_direction(Vec2 facing);
	// what the next level costs, or none if there is none
	std::optional<Resources> get_improvement_costs(PlayerId player, uint32_t type, std::size_t stat) const;
	// from the town and heroes around it; makes a unit hit harder and take less damage
	uint32_t get_morale(const Entity& entity) const;
	// the closest position that fits the size of the building to the cells
	static Vec2 align_building(const EntityType& type, Vec2 position);
	static constexpr std::size_t gate_length = 4;
	static constexpr uint32_t gate_direction_count = 4;
	// along the second axis, the first one, or one of the diagonals
	static std::array<Vec2, gate_length> get_gate_cells(Vec2 position, uint32_t direction);
	struct Bridge
	{
		Vec2 middle;
		// to one of its ends
		Vec2 span;
	};
	static constexpr uint32_t bridge_direction_count = 8;
	// the one over the water at this position; none if it would be too long or doesn't reach land
	std::optional<Bridge> find_bridge(Vec2 position, uint32_t direction) const;
	bool can_build_bridge(const Bridge& bridge) const;
	// on a line that goes as far as the span to both sides of its middle
	static Vec2 get_closest_point(Vec2 middle, Vec2 span, Vec2 from);
	// takes the place of the player's walls as well
	bool can_replace_wall(PlayerId player, const EntityType& type, Vec2 position) const { return type.replaces_walls && find_wall(player, position); }
	bool can_build_gate(PlayerId player, const EntityType& type, Vec2 position, uint32_t direction) const;
	// whether a friend is close to it
	bool is_gate_open(const Entity& gate) const;
	// from the outside of what never moves
	Fixed get_distance(const Entity& from, const Entity& to) const;
	// whether there is a way on its kind of terrain, or through the air, to a place next to the target
	bool can_reach(const Entity& entity, const Entity& target) const;
	// whether it is a trader who can come to this market, and what a trip between two of them brings
	bool can_trade_at(const Entity& trader, const Entity& market) const;
	uint32_t get_trade_gains(const Entity& trader, const Entity& start, const Entity& goal) const;
	std::optional<EntityId> find_trade_partner(const Entity& trader, EntityId market) const;
	// or convert, for those who do
	// what it does on its own as well
	bool can_attack(const Entity& attacker, const Entity& target) const;
	// animals too, which only fight back
	bool can_hurt(const Entity& attacker, const Entity& target) const;
	std::span<const Shot> get_shots() const { return shots; }
	// whether one more could work there, or this one does already
	bool has_room_for_worker(EntityId target, EntityId worker) const;
	uint32_t count_workers(EntityId target) const;
	// whether it has the power and enough energy for it
	bool can_use_power(const Entity& entity, uint32_t power) const;
	// whether it can happen there
	bool can_use_power_at(PlayerId player, uint32_t power, Vec2 target) const;
	std::span<const Disaster> get_disasters() const { return disasters; }
	// Where it hits something, and how large that is. Only in the ticks in which it does.
	struct Strike
	{
		Vec2 position;
		Fixed radius;
	};
	std::optional<Strike> find_strike(const Disaster& disaster) const;
	// whether an AbilityCommand would do something now
	bool can_use_ability(const Entity& entity) const;
	// all of it, and what is missing for it
	Resources get_ability_costs(const Entity& entity) const;
	// a plane that gets its orders there and leaves for them
	bool is_in_hangar(const Entity& entity) const { return entity.is_alive && entity.carrier && get_type(entity).is_plane; }
	bool can_reach(const Entity& entity, Vec2 position, uint32_t size) const;
	// The same in two steps, for many targets: which part of the map it can walk or swim in, and whether a target is next to that. None for those that fly.
	std::optional<uint32_t> find_reachable_area(const Entity& entity) const;
	bool can_reach_from(const Entity& entity, std::optional<uint32_t> area, Vec2 position, uint32_t size) const;
	// how many of the player's workers gather each of them
	std::array<uint32_t, resource_count> count_gatherers(PlayerId player) const;
	// that it can be sent to guard something, to scout or to patrol
	bool can_guard(const Entity& entity) const;
	// The points that a moving unit still goes to, in straight lines; the last one is its destination. Others may push it aside.
	std::vector<Vec2> get_way(const Entity& entity) const;
	// how a plane in the air will fly to where it is going; empty if it isn't going anywhere
	std::vector<Vec2> get_flight_path(const Entity& plane) const;
	// of the whole state including the setup, to compare games
	uint64_t get_hash() const;

private:
	friend class MissionControl;

	uint64_t tick_count = 0;
	uint64_t setup_hash;
	Rules rules;
	std::vector<Player> players;
	std::vector<Entity> entities;
	NavGrid grid;
	// the same without the trees, if there is anybody who gets through
	std::optional<NavGrid> forest_grid;
	// If there can be bridges, which are land in the others. It has the ground as it is.
	std::optional<NavGrid> water_grid;
	// units with such an aura, if there are any types that have one; found anew in every tick
	std::vector<EntityId> gathering_helpers;
	bool has_gathering_helpers = false;
	std::vector<CellIndex> roads;
	// both never change; by player and by cell
	std::vector<Civilization> civilizations;
	std::vector<Fixed> heights;

	std::optional<Script> script;
	ScriptState script_state;
	std::unique_ptr<Mission> mission;
	// by a mission, whose they are as long as there is no center
	std::map<uint32_t, PlayerId> given_territories;

	// the rest can be derived from the above
	// those that can move and the buildings, as long as they live
	std::vector<EntityId> movable_entities;
	std::vector<EntityId> buildings;
	// both empty without territories
	std::vector<uint16_t> territories;
	std::vector<PlayerId> territory_owners;
	std::vector<CrownState> crown_states;
	std::vector<Disaster> disasters;
	uint64_t disaster_count = 0;
	std::vector<Shot> shots;
	// Those who changed sides in this tick instead of dying. They come at its end, so that no reference to an entity gets lost
	// meanwhile.
	struct Defector
	{
		uint32_t type;
		PlayerId player;
		// in the middle of the player's town if there is none
		std::optional<Vec2> position;
	};
	std::vector<Defector> defectors;
	bool has_hiding = false;
	std::vector<EntityId> gates;
	// by player and type; none for players whose types are those of the rules
	std::vector<std::vector<EntityType>> player_types;
	// by type, what has to be upgraded to get it
	std::vector<std::optional<uint32_t>> old_types;
	// by type, whether anything can be trained there
	std::vector<bool> is_producer;
	bool has_grid_changed = false;
	// something was built in this tick that may be in somebody's way
	bool has_new_obstacle = false;
	Fixed max_radius;
	PathSearch path_search;
	// the movable entities per cell, as a range of sorted_entities
	std::vector<uint32_t> first_in_cell;
	std::vector<EntityId> sorted_entities;
	std::vector<Vec2> pushes;

	// world.cpp
	void update_type(PlayerId player, uint32_t type);
	void do_upgrades(PlayerId player, const Tech& tech);
	void finish_research(PlayerId player, uint32_t research);
	// after something about it has changed; what exists already gets the additional hit points
	void improve_type(PlayerId player, uint32_t type);
	uint32_t get_first_type(uint32_t type) const;
	const Bonus* find_bonus(PlayerId player, const Tech& tech) const;
	// for those that are in something from the start
	void put_inside(EntityId id, EntityId carrier_id);
	EntityId add_entity(uint32_t type, PlayerId player, Vec2 position, Vec2 facing);
	void remove_entity(EntityId id);
	void remove_dead();
	void update_obstacle(const Entity& entity, bool is_added);
	bool is_blocking(const Entity& entity) const;
	std::optional<EntityId> find_wall(PlayerId player, Vec2 position) const;
	void add_road(CellIndex cell);
	bool start_trade(EntityId id, EntityId market);
	void look_for_trade(EntityId id);
	void update_trade(EntityId id);
	EntityId add_bridge(uint32_t type, PlayerId player, const Bridge& bridge);
	bool is_under_bridge(CellIndex cell) const;
	void open_bridge(const Entity& bridge, bool is_open);
	// where one has to go to be at it; for bridges the closer end
	Vec2 get_place_of(const Entity& target, const Entity& visitor) const;
	// makes room for what replaces it, if there is one
	void clear_wall(PlayerId player, Vec2 position);
	EntityId add_gate(uint32_t type, PlayerId player, Vec2 position, uint32_t direction);
	void find_gate_groups();
	void set_gate_tower(EntityId id);
	// gives the other parts what has changed about this one
	void update_gate(EntityId id);
	void sort_into_cells();
	std::span<const EntityId> get_movable_in_cell(CellIndex cell) const;
	void update_defeats();
	void update_wonders();

	// script.cpp
	void update_script();
	void start_script();
	bool matches(const Script::Selector& selector, EntityId id) const;
	bool is_in_area(const Script::Area& area, Vec2 position) const;
	Vec2 get_middle(const Script::Area& area) const;
	uint32_t get_unit_value(EntityId id, Script::UnitValue value) const;
	uint32_t get_player_value(PlayerId player, Script::PlayerValue value, uint32_t index) const;
	bool is_met(const Script::Condition& condition) const;
	bool is_met(const Script::Trigger& trigger) const;
	void apply(uint32_t effect);
	void create(const Script::Effect& effect);
	void send(const Script::Effect& effect, std::span<const EntityId> subjects);
	void assault(const Script::Effect& effect);
	void set_unit_value(const Script::Effect& effect, EntityId id);
	void set_player_value(const Script::Effect& effect, PlayerId player);
	void improve_types(const Script::Effect& effect, std::span<const EntityId> subjects);
	void change_owner(EntityId id, PlayerId player);
	void update_patrols();
	std::optional<Vec2> find_place(std::optional<uint32_t> area, std::optional<uint32_t> selector) const;

	bool builds_capitol(PlayerId player, const Tech& tech) const;

	// orders.cpp
	void execute(const GuardCommand& command);
	void execute(const ScoutCommand& command);
	// it does this now, or after everything else that it has to do
	void add_order(EntityId id, const QueuedOrder& order, bool is_queued);
	bool is_busy(const Entity& entity) const { return entity.order != Order::Idle || !entity.orders.empty(); }
	void forget_orders(Entity& entity);
	void begin_order(EntityId id, const QueuedOrder& order);
	// once it is done with one
	void go_to_next_order(EntityId id);
	void interact(EntityId id, EntityId target);
	void unload(EntityId id, Vec2 target);
	// where it will be after its queue
	Vec2 get_last_position(const Entity& entity) const;
	void go_to_rally_point(EntityId id, EntityId building);
	void update_guard(EntityId id);
	void update_scout(EntityId id);
	void mark_scouted(Player& player, const Entity& entity) const;

	// statistics.cpp
	void count_loss(const Entity& entity);
	// that the player has killed or destroyed it
	void count_kill(PlayerId player, const Entity& victim);
	void update_statistics();

	// powers.cpp
	void execute(const PowerCommand& command);
	void update_powers();
	void update_disasters();
	void update_power_use(EntityId id);
	void use_power(EntityId id, uint32_t power, Vec2 target);
	void strike(Disaster& disaster);
	void find_heading(Disaster& disaster);
	bool is_victim(const Power& power, PlayerId player, const Entity& entity) const;
	// the closest one that it can be used on
	std::optional<EntityId> find_target_building(const Power& power, PlayerId player, Vec2 target) const;
	std::vector<EntityId> find_victims(const Power& power, PlayerId player, Vec2 position, Fixed radius) const;
	void infect(EntityId id, uint32_t power, PlayerId player, uint64_t end);
	void harm(EntityId id, uint32_t damage, PlayerId player);
	// of the enemies of the first one
	bool is_in_sanctuary(PlayerId player, Vec2 position) const;

	// commands.cpp
	void execute(const TributeCommand& command);
	void execute(const SelectCommand& command);
	void execute(const MoveCommand& command);
	void execute(const StopCommand& command);
	void execute(const InteractCommand& command);
	void execute(const BuildCommand& command);
	void execute(const TrainCommand& command);
	void execute(const CancelCommand& command);
	void execute(const RallyCommand& command);
	void execute(const ImproveCommand& command);
	void execute(const UnloadCommand& command);
	void execute(const DestroyCommand& command);
	void execute(const StanceCommand& command);
	void execute(const LockCommand& command);
	void execute(const ExchangeCommand& command);
	void execute(const AbilityCommand& command);
	void draft(EntityId worker);
	// pays back what isn't built yet
	void abandon(EntityId foundation);
	void execute(const CheatCommand& command);
	// the movable ones among them that the player owns, each once
	std::vector<EntityId> select_entities(PlayerId player, std::span<const EntityId> ids) const;
	// null if the player doesn't own such a building or it isn't complete
	Entity* find_building(PlayerId player, EntityId id);
	void pay(PlayerId player, const Resources& costs);
	// by research, in percent
	uint32_t get_reduction(PlayerId player, const Tech& tech, uint32_t Research::Change::* reduction) const;
	void advance_epoch(PlayerId player);
	void do_free_research(PlayerId player);
	uint32_t get_crown_level(PlayerId player, const Crown& crown) const;
	void set_up_crowns();
	void update_crowns();
	void reward_wonder(PlayerId player);

	// behavior.cpp
	void set_order(Entity& entity, Order order, EntityId target = 0);
	void update_unit(EntityId id);
	void update_attack(Entity& entity);
	// returns whether there is nothing to attack anymore, and it does something else
	bool give_up_lost_target(Entity& entity);
	void go_on(Entity& entity);
	Fixed get_look_range(const Entity& entity) const;
	bool has_free_hand(const Entity& entity) const;
	bool fits_stance(const Entity& entity, const Entity& target) const;
	void attack_on_its_own(Entity& entity, EntityId target);
	bool is_seen_by_team(PlayerId player, const Entity& target) const;
	void call_for_help(const Entity& victim, EntityId attacker);
	void update_shots();
	// after an enemy killed it, but before it is removed
	void apply_kill(const Entity& attacker, const Entity& victim);
	void add_defectors();
	void update_hiding();
	bool can_hide(const Entity& entity) const;
	bool is_enemy_close(const Entity& entity) const;
	// returns whether it is still there
	bool burn(EntityId building);
	void drop_troops(EntityId plane);
	// returns whether anybody was sent
	bool teleport(EntityId user, Vec2 target, Fixed range, uint32_t max_count);
	void land(const Shot& shot);
	// or on another one of the same kind close to it if there is no room; returns whether it found a place
	bool start_gathering(EntityId worker, EntityId target);
	void update_gathering(Entity& entity);
	void update_construction(EntityId id);
	void update_boarding(EntityId id);
	void update_unloading(EntityId id);
	void update_building(EntityId id);
	void update_production(EntityId id);
	bool is_in_range(const Entity& entity, const Entity& target) const;
	bool look_for_enemy(Entity& entity, Fixed range, bool only_units = false);
	std::optional<EntityId> find_enemy(const Entity& entity, Fixed range, bool only_units) const;
	void fire_on_the_move(EntityId id);
	bool can_get_in_range(const Entity& entity, const Entity& target) const;
	void strike(Entity& attacker, EntityId target);
	void hurt(const Entity& attacker, const EntityType& type, EntityId target_id);
	bool stands_higher(const Entity& entity, const Entity& other) const;
	// how much it gets done in a tick, in percent
	uint32_t get_gathering_rate(const Entity& worker, const Entity& resource) const;
	void heal_around(const Entity& healer);
	void work_on_conversion(Entity& entity);
	bool is_protected(const Entity& entity) const;
	std::optional<EntityId> find_closest_storage(const Entity& entity, Resource resource) const;
	std::optional<EntityId> find_closest_resource(const Entity& entity, Resource resource, Vec2 around) const;
	// moves until it is within the range; returns whether it is
	bool approach(Entity& entity, const Entity& target, Fixed range);
	bool approach_work(Entity& entity, const Entity& target);
	// of what takes up that many cells in both directions
	static Vec2 get_first_cell(Vec2 position, uint32_t size);
	void start_territories(const Setup& setup);
	void update_territories();
	Vec2 find_place_next_to(const Entity& entity, const Entity& target) const;

	// flight.cpp
	void update_plane(EntityId id);
	void update_hangar(EntityId id);
	void consider_going_home(EntityId id);
	void attack_from_air(Entity& plane);
	void drop_bombs(Entity& plane);
	// these three only change the plane
	void prepare_for_takeoff(Entity& plane, const Entity& hangar) const;
	void take_off(Entity& plane) const;
	void fly_to(Entity& plane, Vec2 target) const;
	void fly_home(EntityId id);
	void fly_ahead(Entity& plane, Fixed speed_factor) const;
	// where a plane begins to land, and how close to that it has to come
	Vec2 get_landing_start(const Entity& hangar) const;
	Fixed get_landing_reach(const EntityType& plane_type, const Entity& hangar) const;
	void park(EntityId plane_id, EntityId hangar_id);
	bool is_hangar_for(const Entity& plane, EntityId id) const;
	std::optional<EntityId> find_hangar(const Entity& plane) const;
	// even if there is no room at the moment
	bool has_hangar(PlayerId player) const;

	// movement.cpp
	// where each of them ends up, in the same order
	std::vector<Vec2> find_places(std::span<const EntityId> group, std::span<const Vec2> starts, const NavGrid& nav, uint32_t area, Vec2 target, const Formation& formation) const;
	void send_group(std::span<const EntityId> group, std::span<const Vec2> places, const NavGrid& nav, uint32_t area);
	void move_to(Entity& entity, Vec2 target);
	void send(Entity& entity, Vec2 destination, std::vector<CellIndex> path);
	void stop(Entity& entity);
	std::pair<Vec2, uint32_t> find_waypoint(const Entity& entity, Vec2 position, uint32_t path_position) const;
	void choose_waypoint(Entity& entity);
	void find_new_path(Entity& entity);
	// for those whose way is blocked by something new, or who stand in it
	void avoid_new_obstacles();
	void move(Entity& entity);
	void separate_entities();
	bool can_stand_at(const Entity& entity, Vec2 position) const;
};
} // namespace sim
