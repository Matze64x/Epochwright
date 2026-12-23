#include "formats/tech_tree.hpp"

#include "formats/byte_reader.hpp"

namespace formats
{
namespace
{
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t original_byte_size = 264;
constexpr std::size_t expansion_byte_size = 268;
constexpr std::size_t id_offset = 104;
constexpr std::size_t first_epoch_offset = 108;
constexpr std::size_t last_epoch_offset = 112;
constexpr std::size_t event_offset = 116;
constexpr std::size_t wood_offset = 124;
constexpr std::size_t stone_offset = 128;
constexpr std::size_t gold_offset = 136;
constexpr std::size_t iron_offset = 144;
constexpr std::size_t food_offset = 148;
constexpr std::size_t duration_offset = 152;
constexpr std::size_t required_id_offset = 156;
constexpr std::size_t object_id_offset = 172;
constexpr std::size_t button_id_offset = 176;
constexpr std::size_t description_offset = 184;
constexpr std::size_t kind_offset = 188;
constexpr uint32_t power_kind = 5;
constexpr std::size_t power_offset = 204;
// only in the expansion, a byte for each of four flags
constexpr std::size_t flags_offset = 244;
constexpr uint32_t scenario_flag = 0x100;

TechEntry read_tech(ByteReader& reader, GameVersion version)
{
	const std::span<const std::byte> fields = reader.read_bytes(version == GameVersion::Expansion ? expansion_byte_size : original_byte_size);
	const auto read_u32_at = [&](std::size_t offset) { return ByteReader(fields.subspan(offset)).read_u32(); };
	TechEntry tech;
	tech.name = ByteReader(fields).read_padded_string(name_byte_size);
	tech.id = read_u32_at(id_offset);
	tech.first_epoch = read_u32_at(first_epoch_offset);
	tech.last_epoch = read_u32_at(last_epoch_offset);
	tech.costs.food = read_u32_at(food_offset);
	tech.costs.wood = read_u32_at(wood_offset);
	tech.costs.stone = read_u32_at(stone_offset);
	tech.costs.gold = read_u32_at(gold_offset);
	tech.costs.iron = read_u32_at(iron_offset);
	tech.duration_ms = read_u32_at(duration_offset);
	// research has either of the two
	const uint32_t object_id = read_u32_at(object_id_offset);
	if (object_id != 0 && object_id != 0xffffffff) tech.object_id = object_id;
	const uint32_t event_index = read_u32_at(event_offset);
	if (event_index != 0 && event_index != 0xffffffff) tech.event_index = event_index;
	const uint32_t required_id = read_u32_at(required_id_offset);
	if (required_id != 0 && required_id != 0xffffffff) tech.required_id = required_id;
	tech.description_string_id = read_u32_at(description_offset);
	tech.button_id = read_u32_at(button_id_offset);
	if (read_u32_at(kind_offset) == power_kind) tech.power = read_u32_at(power_offset);
	tech.is_for_scenarios = version == GameVersion::Expansion && (read_u32_at(flags_offset) & scenario_flag) != 0;
	// one at a time, so that a wrong count runs into the end of the data instead of allocating memory for it
	const uint32_t producer_count = reader.read_u32();
	for (uint32_t i = 0; i < producer_count; i++) tech.producer_ids.push_back(reader.read_u32());
	return tech;
}
} // namespace

std::vector<TechEpoch> read_tech_tree(std::span<const std::byte> data, GameVersion version)
{
	ByteReader reader(data);
	std::vector<TechEpoch> epochs;
	while (reader.get_remaining() > 0)
	{
		// doesn't include the epoch's own entry
		const uint32_t tech_count = reader.read_u32();
		TechEpoch epoch;
		epoch.advance = read_tech(reader, version);
		for (uint32_t i = 0; i < tech_count; i++) epoch.techs.push_back(read_tech(reader, version));
		epochs.push_back(std::move(epoch));
	}
	return epochs;
}
} // namespace formats
