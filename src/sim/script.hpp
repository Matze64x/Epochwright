#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "sim/command.hpp"
#include "sim/fixed.hpp"
#include "sim/rules.hpp"

namespace sim
{
constexpr std::size_t unit_variable_count = 3;
constexpr std::size_t player_variable_count = 10;

// What happens in a mission. Its parts refer to each other by their positions in the lists.
struct Script
{
	// whether something has to be so, must not be so, or doesn't matter
	enum class Test : uint8_t
	{
		None,
		Yes,
		No
	};
	enum class Comparison : uint8_t
	{
		Less,
		LessOrEqual,
		Equal,
		GreaterOrEqual,
		Greater
	};
	enum class Operation : uint8_t
	{
		Set,
		Add,
		Subtract
	};

	// from the first position up to the last one; or if there is ground, all that is connected with it
	struct Area
	{
		Vec2 first;
		Vec2 last;
		std::optional<Vec2> ground;
	};

	enum class UnitValue : uint8_t
	{
		// matches with everything
		Unknown,
		// in percent
		HitPoints,
		// what can be gathered from it; a farm has some until it was worked on for a while
		Resources,
		// what a worker has with it
		Carried,
		// in seconds
		FlightTime,
		// with Script::residents
		Passengers,
		// in percent
		Size,
		// how far its ability is recharged, in percent
		Power,
		// 1 or 0
		IsComplete,
		// followed by the others
		Variable,
		Damage = Variable + unit_variable_count,
		// 0 on the ground
		Altitude,
		// in cells
		Sight,
		// 0 or more
		Speed,
		// how often its player has improved this about it, followed by the others
		Improvement
	};
	enum class Closeness : uint8_t
	{
		InSight,
		InRange,
		Near
	};
	enum class Activity : uint8_t
	{
		Any,
		Idle,
		Attacking,
		Working,
		Flying,
		Dead
	};

	// units and buildings
	struct Selector
	{
		// if there is a list, only these
		std::optional<std::vector<EntityId>> entities;
		// by player, a bit each
		uint32_t players = 0;
		// sorted; any if there are none
		std::optional<std::vector<uint32_t>> types;
		uint32_t min_count = 1;
		uint32_t max_count = 1;
		Test area_test = Test::None;
		std::optional<uint32_t> area{};
		Test closeness_test = Test::None;
		Closeness closeness = Closeness::Near;
		std::optional<uint32_t> close_to{};
		Test value_test = Test::None;
		UnitValue value = UnitValue::Unknown;
		uint32_t min_value = 0;
		uint32_t max_value = 0;
		Test visibility_test = Test::None;
		PlayerId visible_by = 0;
		Test activity_test = Test::None;
		Activity activity = Activity::Any;
		Test selection_test = Test::None;
		// only those of this one, which comes with its conditions
		std::optional<uint32_t> parent{};
	};

	enum class PlayerValue : uint8_t
	{
		// followed by the others
		Resource,
		// the smallest and the largest amount of any resource
		EveryResource = Resource + first_resource_count,
		AnyResource,
		Population,
		MaxPopulation,
		Units,
		Soldiers,
		Workers,
		// what it got from others, by resource
		Tribute,
		Variable = Tribute + first_resource_count
	};

	struct Condition
	{
		enum class Kind : uint8_t
		{
			// is never met
			Unknown,
			Exists,
			PlayerValue,
			HasEpoch,
			HasTech,
			HasFired,
			IsOn,
			AreEnemies,
			AreAllies,
			// between two times since the start, in seconds
			Time,
			// of the day, at least
			Hour
		};
		Kind kind = Kind::Unknown;
		uint32_t selector = 0;
		PlayerId player = 0;
		PlayerId other_player = 0;
		PlayerValue value = PlayerValue::Resource;
		// for the resources and variables
		uint32_t value_index = 0;
		Comparison comparison = Comparison::Equal;
		uint32_t amount = 0;
		// is compared instead of the amount
		std::optional<PlayerValue> other_value{};
		uint32_t other_value_index = 0;
		// in Rules::techs
		uint32_t tech = 0;
		uint32_t trigger = 0;
		uint32_t first_second = 0;
		uint32_t last_second = 0;
	};

	enum class GoMode : uint8_t
	{
		Normal,
		Patrol,
		Attack,
		Board,
		Unload
	};

	struct Effect
	{
		enum class Kind : uint8_t
		{
			// only tells those who watch, like all others
			Show,
			Create,
			Freeze,
			Unfreeze,
			Kill,
			Remove,
			Go,
			SetStance,
			Lock,
			Unlock,
			Stop,
			SetUnitValue,
			SetOwner,
			Face,
			// all units of the same type
			ImproveType,
			Win,
			Lose,
			SetEnemies,
			SetAllies,
			SetPlayerValue,
			AllowTech,
			ForbidTech,
			TurnOn,
			TurnOff,
			SetFired,
			SetNotFired,
			SetHour,
			// the length of a day in seconds, 0 for one without end
			SetDayLength,
			// takes the value in percent from everybody in the area or of the subject
			Harm,
			// the soldiers of a player who have nothing else to do attack a place
			Assault,
			// the computer starts or stops to play for a player, if the value is 1 or 0
			SetActive
		};
		Kind kind = Kind::Show;
		std::optional<uint32_t> subject{};
		std::optional<uint32_t> target{};
		std::optional<uint32_t> area{};
		GoMode mode = GoMode::Normal;
		Stance stance = Stance::Guard;
		// by player, a bit each
		uint32_t players = 0;
		PlayerId other_player = 0;
		UnitValue unit_value = UnitValue::Unknown;
		PlayerValue player_value = PlayerValue::Resource;
		uint32_t value_index = 0;
		Operation operation = Operation::Set;
		uint32_t value = 0;
		bool is_percentage = false;
		// for ImproveType; of the range, sight and speed in cells
		Stat stat = Stat::HitPoints;
		bool is_sight = false;
		Fixed distance{};
		// in Rules::techs
		std::vector<uint32_t> techs{};
		// in Rules::powers
		std::vector<uint32_t> powers{};
		uint32_t trigger = 0;
	};

	struct Trigger
	{
		enum class Operator : uint8_t
		{
			And,
			Or
		};
		struct Condition
		{
			bool is_negated = false;
			// with the result of all before it
			Operator previous = Operator::And;
			uint32_t condition = 0;
		};
		struct Effect
		{
			uint32_t delay_ticks = 0;
			uint32_t effect = 0;
		};
		bool is_on = true;
		bool is_looping = false;
		// how long the conditions have to be met
		uint32_t ticks = 0;
		// it always fires if there are none
		std::vector<Condition> conditions;
		std::vector<Effect> effects;
	};

	std::vector<Trigger> triggers;
	std::vector<Condition> conditions;
	std::vector<Effect> effects;
	std::vector<Selector> selectors;
	std::vector<Area> areas;
	// By type: buildings that count as if somebody lived there. In the original, citizens make a town of a settlement.
	std::map<uint32_t, uint32_t> residents;
	// by player, a bit each: who plays like a computer player does in other games
	uint32_t active_players = 0;
};

// An effect that happened. Whoever shows the game does what isn't part of its state.
struct ScriptEvent
{
	uint64_t tick = 0;
	uint32_t effect = 0;
	// whom it concerned then
	std::vector<EntityId> subjects;
};

struct ScriptState
{
	struct Trigger
	{
		bool is_on = false;
		bool has_fired = false;
		// since when its conditions have been met
		std::optional<uint64_t> met_since;
		// a looping one doesn't fire again before that
		uint64_t busy_until = 0;
	};
	struct PendingEffect
	{
		uint64_t tick = 0;
		uint32_t effect = 0;
	};
	struct Patrol
	{
		Vec2 first;
		Vec2 second;
		bool goes_to_second = true;
	};
	struct Player
	{
		std::array<uint32_t, player_variable_count> variables{};
		Resources tribute{};
		bool has_won = false;
		bool has_lost = false;
		bool is_active = false;
		// in a mission of its own: the computer doesn't attack anybody
		bool is_peaceful = false;
		// where the computer attacks rather than somewhere else, as if it were so many cells closer
		struct Goal
		{
			Vec2 position;
			Fixed bonus;
		};
		std::vector<Goal> goals{};
		std::vector<EntityId> selection;
	};

	std::vector<Trigger> triggers;
	// in the order in which they happen
	std::vector<PendingEffect> pending;
	std::vector<Player> players;
	std::map<EntityId, std::array<uint32_t, unit_variable_count>> variables;
	std::map<EntityId, Patrol> patrols;
	std::vector<ScriptEvent> events;
	// when it was the hour of the day below; the days have no length at first
	uint64_t hour_tick = 0;
	uint32_t hour = 12;
	uint32_t day_ticks = 0;
};
} // namespace sim
