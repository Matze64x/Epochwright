#include "formats/civilization_tables.hpp"

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr uint32_t nothing = 0xffffffff;
} // namespace

std::vector<UnitSetEntry> read_unit_set_table(std::span<const std::byte> data)
{
	constexpr std::size_t record_byte_size = 184;
	constexpr std::size_t name_byte_size = 100;
	constexpr int family_count = 8;
	constexpr int object_count = 8;
	std::vector<UnitSetEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "unit set"))
	{
		ByteReader reader(record.subspan(name_byte_size));
		reader.read_u32(); // the position of the record in the editor
		UnitSetEntry entry{.number = reader.read_u32(), .families = {}, .object_ids = {}, .next = 0};
		for (int i = 0; i < family_count; i++)
		{
			if (const uint32_t family = reader.read_u32(); family != 0 && family != nothing) entry.families.push_back(family);
		}
		for (int i = 0; i < object_count; i++)
		{
			if (const uint32_t object = reader.read_u32(); object != nothing) entry.object_ids.push_back(object);
		}
		if (const uint32_t next = reader.read_u32(); next != nothing) entry.next = next;
		entries.push_back(std::move(entry));
	}
	return entries;
}

std::vector<BonusGroupEntry> read_bonus_table(std::span<const std::byte> data, GameVersion version)
{
	constexpr std::size_t name_offset = 108;
	constexpr std::size_t fixed_byte_size = 120;
	constexpr std::size_t bonus_byte_size = 8;
	const std::size_t used_bonus_count = version == GameVersion::Expansion ? bonus_count : original_bonus_count;
	const std::size_t record_byte_size = fixed_byte_size + used_bonus_count * bonus_byte_size;
	std::vector<BonusGroupEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "bonus"))
	{
		ByteReader reader(record.subspan(name_offset));
		BonusGroupEntry entry{};
		entry.name_string_id = reader.read_u32();
		if (entry.name_string_id == 0) continue;
		reader.read_u32(); // unknown, from 0 to 6
		entry.unit_set = reader.read_u32();
		for (BonusGroupEntry::Bonus& bonus : std::span(entry.bonuses).first(used_bonus_count))
		{
			bonus.amount = reader.read_f32();
			bonus.price = reader.read_f32();
		}
		entries.push_back(entry);
	}
	return entries;
}

std::vector<PremadeCivilizationEntry> read_premade_civilization_table(std::span<const std::byte> data)
{
	constexpr std::size_t record_byte_size = 120;
	constexpr std::size_t name_offset = 112;
	std::vector<PremadeCivilizationEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "premade civilization"))
	{
		ByteReader names(record.subspan(name_offset));
		PremadeCivilizationEntry entry{};
		entry.number = ByteReader(record).read_u32();
		entry.name_string_id = names.read_u32();
		entry.period_string_id = names.read_u32();
		entries.push_back(entry);
	}
	return entries;
}

std::vector<PowerEntry> read_power_table(std::span<const std::byte> data)
{
	constexpr std::size_t record_byte_size = 152;
	constexpr std::size_t bonus_offset = 104;
	constexpr std::size_t tech_id_offset = 116;
	std::vector<PowerEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "power"))
	{
		// counted from 1
		const uint32_t bonus = ByteReader(record.subspan(bonus_offset)).read_u32();
		if (bonus <= original_bonus_count || bonus > bonus_count) throw FormatError("A power is an unknown bonus");
		PowerEntry entry{.bonus = bonus - 1, .tech_id = std::nullopt};
		if (const uint32_t tech_id = ByteReader(record.subspan(tech_id_offset)).read_u32(); tech_id != nothing) entry.tech_id = tech_id;
		entries.push_back(entry);
	}
	return entries;
}

CivilizationFile read_civilization(std::span<const std::byte> data)
{
	constexpr uint32_t bonus_bits = 6;
	ByteReader reader(data);
	CivilizationFile civilization;
	civilization.name = reader.read_unterminated_string();
	const uint32_t count = reader.read_u32();
	// one at a time, so that a wrong count runs into the end of the data
	for (uint32_t i = 0; i < count; i++)
	{
		const uint32_t value = reader.read_u32();
		// counted from 1
		const uint32_t bonus = value & ((1u << bonus_bits) - 1);
		if (bonus == 0 || bonus > bonus_count) throw FormatError("A civilization has an unknown bonus");
		civilization.bonuses.push_back({.group = value >> bonus_bits, .bonus = bonus - 1});
	}
	return civilization;
}
} // namespace formats
