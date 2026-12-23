#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/game_version.hpp"

namespace formats
{
// something that happens in a game, such as reaching an epoch, from db/dbevents.dat (see docs/formats/dat.md)
struct EventEntry
{
	std::string name;
	// its position in the table, with the unused entries, which are left out
	uint32_t index;
	// EffectEntry::number of what it changes
	std::vector<uint32_t> effects;
};

enum class EffectKind : uint32_t
{
	Button = 1,
	Change = 2,
	Look = 6,
	FirstOrderSound = 15,
	DeathSound = 17,
	FirstSelectionSound = 18,
	Replacement = 19,
	SecondOrderSound = 20,
	SecondSelectionSound = 21
};

// what EffectKind::Change changes
enum class EffectAttribute : uint32_t
{
	Attack = 1,
	Range = 3,
	Sight = 4,
	HitPoints = 6,
	Speed = 9,
	// how many units a player can have
	Population = 23,
	// how long it takes to get something
	WoodTime = 26,
	StoneTime = 27,
	GoldTime = 28,
	IronTime = 29,
	HuntingTime = 31,
	ForagingTime = 32,
	FarmingTime = 33,
	// what priests can do
	ConvertsPriests = 36,
	ConvertsBuildings = 37,
	TributeCosts = 38,
	AreaEffect = 40,
	RechargeRate = 41
};

// what an event changes, from db/dbeffects.dat; it has only the kinds whose meaning is known
struct EffectEntry
{
	uint32_t number;
	EffectKind kind;
	struct Change
	{
		EffectAttribute attribute;
		// added to it
		float amount;
		// as well, as a part of what it is
		float part;
		// UnitSetEntry::number of whom it changes, if that is more than one object
		std::optional<uint32_t> unit_set;
		// AreaEffectEntry::number, only for that attribute
		uint32_t area_effect;
	};

	// ObjectEntry::id; UINT32_MAX for some changes
	uint32_t object_id;
	// ObjectEntry::id of what replaces it, the position in the graphics table, SoundEntry::number or ButtonEntry::id
	uint32_t value;
	// only for that kind
	std::optional<Change> change{};
};

std::vector<EventEntry> read_event_table(std::span<const std::byte> data);
std::vector<EffectEntry> read_effect_table(std::span<const std::byte> data, GameVersion version = GameVersion::Original);
} // namespace formats
