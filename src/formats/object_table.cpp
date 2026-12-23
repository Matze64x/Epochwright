#include "formats/object_table.hpp"

#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr std::size_t original_record_byte_size = 1948;
constexpr std::size_t expansion_record_byte_size = 1960;
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t family_index_offset = 104;
constexpr std::size_t id_offset = 116;
constexpr std::size_t hit_points_offset = 120;
constexpr std::size_t attack_range_offset = 132;
constexpr std::size_t sight_range_offset = 136;
constexpr std::size_t attack_interval_offset = 140;
constexpr std::size_t splash_radius_offset = 144;
constexpr std::size_t speed_offset = 148;
constexpr std::size_t turn_rate_offset = 156;
constexpr std::size_t flight_seconds_offset = 172;
constexpr std::size_t weapon_type_offset = 188;
constexpr std::size_t attack_damage_offset = 192;
constexpr std::size_t armor_offset = 196;
constexpr std::size_t attack_class_offset = 224;
constexpr std::size_t ai_script_name_offset = 236;
constexpr std::size_t ai_script_name_byte_size = 64;
constexpr std::size_t graphics_index_offset = 300;
constexpr std::size_t tile_count_offset = 404;
constexpr std::size_t resource_type_offset = 408;
constexpr std::size_t resource_amount_offset = 412;
constexpr std::size_t sounds_offset = 336;
constexpr std::size_t upgrade_index_offset = 568;
constexpr std::size_t area_effect_offset = 752;
constexpr std::size_t projectile_id_offset = 220;
constexpr std::size_t scale_offset = 232;
constexpr std::size_t population_offset = 428;
constexpr std::size_t capacity_offset = 432;
constexpr std::size_t elevation_offset = 468;
constexpr std::size_t name_string_id_offset = 472;
constexpr std::size_t collision_radius_offset = 516;
constexpr std::size_t tech_id_offset = 888;
constexpr std::size_t energy_rate_offset = 576;
constexpr std::size_t max_energy_offset = 904;

constexpr uint32_t no_reference = 0xffffffff;
// marks the buildings that accept every resource, in the column of the resource type
constexpr uint32_t all_resources = 1;

std::optional<uint32_t> to_reference(uint32_t value)
{
	if (value == no_reference) return std::nullopt;
	return value;
}

std::optional<WeaponType> to_weapon_type(uint32_t value)
{
	if (value == no_reference) return std::nullopt;
	if (value >= weapon_type_count) throw FormatError(std::format("An object has the unknown weapon type {}", value));
	return WeaponType(value);
}

std::optional<ResourceType> to_resource_type(uint32_t value)
{
	if (value <= all_resources) return std::nullopt;
	if (value > uint32_t(ResourceType::Iron)) throw FormatError(std::format("An object has the unknown resource type {}", value));
	return ResourceType(value);
}
} // namespace

std::vector<ObjectEntry> read_object_table(std::span<const std::byte> data, GameVersion version)
{
	const std::size_t record_byte_size = version == GameVersion::Expansion ? expansion_record_byte_size : original_record_byte_size;
	std::vector<ObjectEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "object"))
	{
		const auto read_at = [&](std::size_t offset) { return ByteReader(record.subspan(offset)); };
		ObjectEntry entry;
		entry.name = read_at(0).read_padded_string(name_byte_size);
		entry.id = read_at(id_offset).read_u32();
		entry.family_index = read_at(family_index_offset).read_u32();
		entry.hit_points = read_at(hit_points_offset).read_u32();
		entry.attack_range = read_at(attack_range_offset).read_f32();
		entry.splash_radius = read_at(splash_radius_offset).read_f32();
		entry.sight_range = read_at(sight_range_offset).read_f32();
		entry.attack_interval_seconds = read_at(attack_interval_offset).read_f32();
		entry.speed = read_at(speed_offset).read_f32();
		entry.turn_rate = read_at(turn_rate_offset).read_f32();
		entry.flight_seconds = read_at(flight_seconds_offset).read_u32();
		entry.weapon_type = to_weapon_type(read_at(weapon_type_offset).read_u32());
		entry.attack_damage = read_at(attack_damage_offset).read_u32();
		ByteReader armor_reader = read_at(armor_offset);
		for (uint32_t& armor : entry.armor) armor = armor_reader.read_u32();
		entry.attack_class = to_reference(read_at(attack_class_offset).read_u32());
		if (const uint32_t projectile = read_at(projectile_id_offset).read_u32(); projectile != 0) entry.projectile_id = to_reference(projectile);
		entry.scale = read_at(scale_offset).read_f32();
		entry.graphics_index = to_reference(read_at(graphics_index_offset).read_u32());
		ByteReader sound_reader = read_at(sounds_offset);
		entry.creation_sound = to_reference(sound_reader.read_u32());
		for (std::optional<uint32_t>& sound : entry.order_sounds) sound = to_reference(sound_reader.read_u32());
		for (std::optional<uint32_t>& sound : entry.selection_sounds) sound = to_reference(sound_reader.read_u32());
		entry.death_sound = to_reference(sound_reader.read_u32());
		entry.ai_script_name = read_at(ai_script_name_offset).read_padded_string(ai_script_name_byte_size);
		entry.tile_count = read_at(tile_count_offset).read_u32();
		entry.resource_type = to_resource_type(read_at(resource_type_offset).read_u32());
		entry.accepts_all_resources = read_at(resource_type_offset).read_u32() == all_resources;
		entry.resource_amount = read_at(resource_amount_offset).read_f32();
		entry.population = read_at(population_offset).read_u32();
		entry.capacity = read_at(capacity_offset).read_u32();
		entry.elevation = read_at(elevation_offset).read_f32();
		entry.name_string_id = read_at(name_string_id_offset).read_u32();
		entry.collision_radius = read_at(collision_radius_offset).read_f32();
		// both have an unused first entry
		if (const uint32_t upgrade = read_at(upgrade_index_offset).read_u32(); upgrade != 0) entry.upgrade_index = to_reference(upgrade);
		if (const uint32_t effect = read_at(area_effect_offset).read_u32(); effect != 0) entry.area_effect = to_reference(effect);
		entry.max_energy = read_at(max_energy_offset).read_u32();
		entry.energy_per_second = read_at(energy_rate_offset).read_f32();
		entry.tech_id = read_at(tech_id_offset).read_u32();
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
