#include "formats/damage_tables.hpp"

#include <format>
#include <string_view>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr std::size_t name_byte_size = 100;

// both tables have the same columns, apart from the number of percentages
template<class Entry>
std::vector<Entry> read_damage_table(std::span<const std::byte> data, std::string_view table_name)
{
	constexpr std::size_t record_byte_size = name_byte_size + 2 * sizeof(uint32_t) + sizeof(Entry::damage_percentages);
	std::vector<Entry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, table_name))
	{
		ByteReader reader(record);
		Entry entry;
		entry.name = reader.read_padded_string(name_byte_size);
		reader.read_u32(); // a number that no known table refers to
		if (const uint32_t index = reader.read_u32(); index != entries.size()) throw FormatError(std::format("Entry {} of the {} table has the index {}", entries.size(), table_name, index));
		for (uint32_t& percentage : entry.damage_percentages) percentage = reader.read_u32();
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace

std::vector<FamilyEntry> read_family_table(std::span<const std::byte> data)
{
	return read_damage_table<FamilyEntry>(data, "family");
}

std::vector<WeaponTypeEntry> read_weapon_type_table(std::span<const std::byte> data)
{
	std::vector<WeaponTypeEntry> entries = read_damage_table<WeaponTypeEntry>(data, "weapon type");
	if (entries.size() != weapon_type_count) throw FormatError(std::format("The weapon type table has {} entries instead of {}", entries.size(), weapon_type_count));
	return entries;
}
} // namespace formats
