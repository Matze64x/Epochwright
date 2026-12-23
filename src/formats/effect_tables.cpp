#include "formats/effect_tables.hpp"

#include <array>
#include <bit>

#include "formats/byte_reader.hpp"

namespace formats
{
namespace
{
constexpr std::size_t name_byte_size = 100;
constexpr uint32_t nothing = 0xffffffff;
} // namespace

std::vector<EventEntry> read_event_table(std::span<const std::byte> data)
{
	std::vector<EventEntry> events;
	ByteReader reader(data);
	for (uint32_t index = 0; reader.get_remaining() > 0; index++)
	{
		EventEntry event;
		event.index = index;
		event.name = reader.read_padded_string(name_byte_size);
		reader.read_u32(); // its number
		const uint32_t effect_count = reader.read_u32();
		// one at a time, so that a wrong count runs into the end of the data
		for (uint32_t i = 0; i < effect_count; i++) event.effects.push_back(reader.read_u32());
		if (!event.name.empty()) events.push_back(std::move(event));
	}
	return events;
}

std::vector<EffectEntry> read_effect_table(std::span<const std::byte> data, GameVersion version)
{
	constexpr std::size_t expansion_columns_byte_size = 20;
	std::vector<EffectEntry> effects;
	ByteReader reader(data);
	while (reader.get_remaining() > 0)
	{
		std::array<uint32_t, 17> fields;
		for (uint32_t& field : fields) field = reader.read_u32();
		if (version == GameVersion::Expansion) reader.read_bytes(expansion_columns_byte_size);
		uint32_t value = nothing;
		switch (EffectKind(fields[8]))
		{
		case EffectKind::Button: value = fields[13]; break;
		case EffectKind::Change:
		{
			if (fields[1] == 0) break;
			EffectEntry effect{.number = fields[1], .kind = EffectKind::Change, .object_id = fields[5], .value = 0};
			effect.change = EffectEntry::Change{.attribute = EffectAttribute(fields[11]), .amount = std::bit_cast<float>(fields[3]), .part = std::bit_cast<float>(fields[4]), .unit_set = {}, .area_effect = fields[14]};
			if (fields[7] != 0 && fields[7] != nothing) effect.change->unit_set = fields[7];
			effects.push_back(effect);
			break;
		}
		case EffectKind::Look: value = fields[9]; break;
		case EffectKind::Replacement: value = fields[6]; break;
		case EffectKind::FirstOrderSound:
		case EffectKind::SecondOrderSound:
		case EffectKind::FirstSelectionSound:
		case EffectKind::SecondSelectionSound:
		case EffectKind::DeathSound: value = fields[12]; break;
		}
		if (fields[1] != 0 && fields[5] != nothing && value != nothing) effects.push_back({.number = fields[1], .kind = EffectKind(fields[8]), .object_id = fields[5], .value = value});
	}
	return effects;
}
} // namespace formats
