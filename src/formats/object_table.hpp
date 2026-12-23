#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/damage_tables.hpp"

#include "formats/game_version.hpp"

namespace formats
{
enum class ResourceType : uint32_t
{
	Food = 2,
	Wood = 3,
	Stone = 4,
	Gold = 5,
	Iron = 6
};

// Units, buildings and everything else on the map, from db/dbobjects.dat (see docs/formats/dat.md). It has only the columns
// whose meaning is confirmed.
struct ObjectEntry
{
	// empty for unused entries
	std::string name;
	// how other tables refer to it
	uint32_t id;
	// its entry in the family table, which decides how much damage it takes
	uint32_t family_index;
	uint32_t hit_points;
	// distances are in map tiles
	float attack_range;
	// around the target, where others are hit as well
	float splash_radius;
	float sight_range;
	float attack_interval_seconds;
	float speed;
	// in radians per second
	float turn_rate;
	// how long it can stay in the air; 0 for what isn't a plane
	uint32_t flight_seconds;
	// none for things that aren't meant to fight, such as projectiles
	std::optional<WeaponType> weapon_type;
	uint32_t attack_damage;
	// against each type of weapon
	std::array<uint32_t, weapon_type_count> armor;
	// which of FamilyEntry::damage_percentages applies when it attacks
	std::optional<uint32_t> attack_class;
	// the ObjectEntry::id of what it shoots; none if nothing can be seen
	std::optional<uint32_t> projectile_id;
	// how large its model is drawn, as all of them fit into a cube from -1 to 1
	float scale;
	// its entry in the graphics table; none if it is invisible
	std::optional<uint32_t> graphics_index;
	// SoundEntry::number of what is heard when it appears, gets an order, is selected and dies
	std::optional<uint32_t> creation_sound;
	std::array<std::optional<uint32_t>, 2> order_sounds;
	std::array<std::optional<uint32_t>, 2> selection_sounds;
	std::optional<uint32_t> death_sound;
	// the file in "unit ai scripts" that controls it, without the extension; empty if there is none
	std::string ai_script_name;
	// how many map tiles it takes up in each direction
	uint32_t tile_count;
	// what can be gathered from it, and how much; buildings that accept only this resource have it with an amount of 0
	std::optional<ResourceType> resource_type;
	float resource_amount;
	// a building that every resource can be brought to
	bool accepts_all_resources;
	// how much of the population limit it takes up
	uint32_t population;
	// how many units fit into it
	uint32_t capacity;
	// how high it flies, or how deep it dives
	float elevation;
	// its name for the player, in the game's Language.dll
	uint32_t name_string_id;
	float collision_radius;
	// its entry in the upgrade table; none if it can't be improved
	std::optional<uint32_t> upgrade_index;
	// AreaEffectEntry::number
	std::optional<uint32_t> area_effect;
	// for TechEntry::power, and how much comes back in a second; 0 for most
	uint32_t max_energy;
	float energy_per_second;
	// its entry in the tech tree
	uint32_t tech_id;
};

std::vector<ObjectEntry> read_object_table(std::span<const std::byte> data, GameVersion version = GameVersion::Original);
} // namespace formats
