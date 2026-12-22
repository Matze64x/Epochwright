#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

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
	Look = 6,
	FirstOrderSound = 15,
	DeathSound = 17,
	FirstSelectionSound = 18,
	Replacement = 19,
	SecondOrderSound = 20,
	SecondSelectionSound = 21
};

// what an event changes, from db/dbeffects.dat; it has only the kinds whose meaning is known
struct EffectEntry
{
	uint32_t number;
	EffectKind kind;
	// ObjectEntry::id
	uint32_t object_id;
	// ObjectEntry::id of what replaces it, the position in the graphics table, SoundEntry::number or ButtonEntry::id
	uint32_t value;
};

std::vector<EventEntry> read_event_table(std::span<const std::byte> data);
std::vector<EffectEntry> read_effect_table(std::span<const std::byte> data);
} // namespace formats
