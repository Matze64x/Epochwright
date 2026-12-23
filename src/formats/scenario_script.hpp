#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// What happens in a mission (see docs/formats/scn.md). The parts refer to each other by their positions in the lists of ScenarioScript.

// whom something is about; every other value is not known
enum class ScriptPlayer : uint32_t
{
	Nature = 0,
	Human = 3,
	AllComputers = 4,
	Any = 5,
	// the others follow
	First = 7
};

struct ScriptArea
{
	std::string name;
	// cells that belong to it, the last ones included
	float first_x = 0.0f;
	float first_y = 0.0f;
	float last_x = 0.0f;
	float last_y = 0.0f;
	// It is all of the land or water around this cell instead.
	bool is_continent = false;
	float x = 0.0f;
	float y = 0.0f;
};

// whether something is asked for, and whether it has to be so or not
enum class ScriptTest : uint32_t
{
	None = 0,
	Yes = 1,
	No = 2
};

enum class ScriptUnitAttribute : uint32_t
{
	// in percent in a selector
	HitPoints = 0,
	Stone = 2,
	Gold = 3,
	Wood = 4,
	Food = 5,
	Iron = 6,
	FlightTime = 7,
	Cargo = 8,
	Garrison = 9,
	Size = 13,
	Power = 14,
	IsComplete = 16,
	FirstVariable = 17,
	LastVariable = 19,
	Attack = 49,
	Altitude = 51,
	Sight = 52,
	Speed = 60
};

// units and buildings that something is about
struct ScriptSelector
{
	enum class Closeness : uint32_t
	{
		InSight = 0,
		InRange = 1,
		Near = 2
	};

	std::string name;
	// MapObject::instance_id; if there are any, only these
	std::vector<uint32_t> instance_ids;
	bool has_instances = false;
	ScriptPlayer owner = ScriptPlayer::Any;
	// 0 for any; the number of a family of objects, and of an object
	uint32_t family = 0;
	uint32_t object_id = 0;
	// It only matches with at least and at most so many.
	uint32_t min_count = 1;
	uint32_t max_count = 1;
	ScriptTest area_test = ScriptTest::None;
	std::optional<uint32_t> area;
	ScriptTest closeness_test = ScriptTest::None;
	Closeness closeness = Closeness::InSight;
	std::optional<uint32_t> close_to;
	ScriptTest attribute_test = ScriptTest::None;
	ScriptUnitAttribute attribute = ScriptUnitAttribute::HitPoints;
	uint32_t min_value = 0;
	uint32_t max_value = 0;
	ScriptTest visibility_test = ScriptTest::None;
	ScriptPlayer visible_by = ScriptPlayer::First;
	ScriptTest state_test = ScriptTest::None;
	uint32_t state = 0;
	ScriptTest selection_test = ScriptTest::None;
	// only those of this selector
	std::optional<uint32_t> parent;
};

enum class ScriptComparison : uint32_t
{
	Less = 0,
	LessOrEqual = 1,
	Equal = 2,
	GreaterOrEqual = 3,
	Greater = 4
};

enum class ScriptPlayerAttribute : uint32_t
{
	AllResources = 1,
	Stone = 2,
	Gold = 3,
	Wood = 4,
	Food = 5,
	Iron = 6,
	Population = 7,
	MaxPopulation = 8,
	Units = 9,
	FirstVariable = 11,
	LastVariable = 20,
	FoodTribute = 22,
	WoodTribute = 24,
	GoldTribute = 28,
	IronTribute = 30,
	GatheredFood = 37,
	Army = 43,
	Citizens = 44,
	AnyResource = 48
};

struct ScriptCondition
{
	enum class Type : uint32_t
	{
		ObjectExists = 1,
		PlayerAttribute = 2,
		HasTechnology = 3,
		Trigger = 4,
		Diplomacy = 5,
		Time = 6,
		Chat = 7
	};

	std::string name;
	Type type = Type::ObjectExists;
	std::optional<uint32_t> selector;
	ScriptPlayer player = ScriptPlayer::First;
	ScriptPlayer other_player = ScriptPlayer::First;
	ScriptPlayerAttribute attribute = ScriptPlayerAttribute::AllResources;
	ScriptComparison comparison = ScriptComparison::Equal;
	uint32_t amount = 0;
	// Compared with this attribute instead of the amount.
	bool uses_other_attribute = false;
	ScriptPlayerAttribute other_attribute = ScriptPlayerAttribute::AllResources;
	// a tech number, or an epoch counted from 0 if it is less than 100
	int32_t tech = 0;
	uint32_t trigger = 0;
	// whether it has fired, or else whether it is on
	bool wants_fired = false;
	bool are_enemies = false;
	// since the start
	uint32_t min_seconds = 0;
	uint32_t max_seconds = 0;
	// The time of the day is meant instead.
	bool uses_hour = false;
	uint32_t hour = 0;
	std::string chat;
};

enum class ScriptOperation : uint32_t
{
	Set,
	Add,
	Subtract
};

struct ScriptEffect
{
	enum class Type : uint32_t
	{
		Object = 1,
		Player = 2,
		Trigger = 3,
		Media = 4,
		Game = 5,
		Computer = 6
	};
	enum class ObjectAction : uint32_t
	{
		Create,
		Freeze,
		Unfreeze,
		Kill,
		Remove,
		GoToObject,
		GoToArea,
		SetStance,
		SetAttribute,
		SetOwner,
		SetName,
		Face,
		SetClassAttribute
	};
	enum class PlayerAction : uint32_t
	{
		Victory,
		Camera,
		Defeat,
		Diplomacy,
		SetAttribute,
		SetTech,
		CivilizationPoints,
		FadeIn,
		FadeOut,
		ShowMap,
		HideMap,
		Flare
	};
	enum class TriggerAction : uint32_t
	{
		TurnOn,
		TurnOff,
		SetFired,
		SetNotFired
	};
	enum class MediaAction : uint32_t
	{
		Sound,
		Objective,
		Dialogue,
		Message
	};
	enum class GameAction : uint32_t
	{
		SetHour,
		SetDayLength,
		Calamity,
		Graphic,
		StartCinematic,
		EndCinematic,
		Weather
	};
	enum class ComputerAction : uint32_t
	{
		MilitaryTarget,
		MilitaryGroup,
		Build,
		Maintain,
		Toggle,
		Variable,
		FavoriteUnits
	};
	// how those go who are sent somewhere
	enum class GoMode : uint32_t
	{
		Normal,
		Patrol,
		Attack,
		Load,
		Unload,
		Garrison
	};

	std::string name;
	Type type = Type::Object;
	// one of the actions above, depending on the type
	uint32_t action = 0;

	// whom it concerns
	std::optional<uint32_t> subject;
	std::optional<uint32_t> target;
	std::optional<uint32_t> area;
	GoMode mode = GoMode::Normal;
	uint32_t stance = 0;
	ScriptPlayer new_owner = ScriptPlayer::First;
	std::string new_name;
	uint32_t attribute = 0;
	ScriptOperation operation = ScriptOperation::Set;
	uint32_t value = 0;
	bool is_percentage = false;

	ScriptPlayer player = ScriptPlayer::First;
	ScriptPlayer other_player = ScriptPlayer::First;
	bool are_enemies = false;
	uint32_t resource = 0;
	ScriptOperation resource_operation = ScriptOperation::Set;
	uint32_t resource_amount = 0;
	int32_t tech = 0;
	// it isn't taken away
	bool is_given = false;
	uint32_t points = 0;

	// what the camera or a flare shows
	std::optional<uint32_t> shown_area;
	std::optional<uint32_t> shown_object;
	bool uses_shown_area = false;
	// the camera is turned like this one
	std::optional<uint32_t> direction_object;
	// how long the camera takes to get there; 0 for at once
	uint32_t camera_seconds = 0;
	// how far away it is, in percent and one more; 0 for as before
	uint32_t camera_distance = 0;
	bool follows_object = false;

	uint32_t trigger = 0;

	std::string text;
	std::string sound;
	std::string objective;
	// who speaks
	std::optional<uint32_t> speaker;
	uint32_t text_seconds = 0;
	// the objectives before this one go away
	bool clears_objectives = false;

	uint32_t hour = 0;
	uint32_t day_seconds = 0;
	std::optional<uint32_t> graphic;
	std::optional<uint32_t> place_area;
	std::optional<uint32_t> place_object;
	uint32_t calamity = 0;
	bool is_on = false;
	// ComputerAction::Toggle; 0 is whether it plays at all
	uint32_t toggle = 0;
	std::optional<uint32_t> military_target;
	std::optional<uint32_t> military_area;
};

struct ScriptTrigger
{
	enum class Operator : uint32_t
	{
		End,
		And,
		Or
	};
	struct Condition
	{
		// it must not be so
		bool is_negated = false;
		// with the next one
		Operator next = Operator::End;
		uint32_t condition = 0;
	};
	struct Effect
	{
		uint32_t delay_seconds = 0;
		uint32_t effect = 0;
	};

	std::string name;
	bool is_on = false;
	// fires again whenever its conditions are met
	bool is_looping = false;
	// what the player does ends while it runs
	bool is_cinematic = false;
	// how long the conditions have to be met
	uint32_t seconds = 0;
	std::vector<Condition> conditions;
	std::vector<Effect> effects;
};

struct ScenarioScript
{
	std::vector<ScriptTrigger> triggers;
	std::vector<ScriptCondition> conditions;
	std::vector<ScriptEffect> effects;
	std::vector<ScriptSelector> selectors;
	std::vector<ScriptArea> areas;

	// for the player
	std::string hints;
	std::string history;
	// the text before the mission, which ends with the objectives
	std::string briefing;
	// names without their directory and mostly without an extension; empty if there is none
	std::string briefing_sound;
	std::string briefing_picture;
};

ScenarioScript read_scenario_script(std::span<const std::byte> data);
} // namespace formats
