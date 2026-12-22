#include "formats/upgrade_table.hpp"

#include "formats/byte_reader.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr std::size_t record_byte_size = 240;
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t gains_offset = 100;
constexpr std::size_t costs_offset = 156;
} // namespace

std::vector<UpgradeEntry> read_upgrade_table(std::span<const std::byte> data)
{
	std::vector<UpgradeEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "upgrade"))
	{
		ByteReader gains(record.subspan(gains_offset));
		ByteReader costs(record.subspan(costs_offset));
		const auto read_stat = [&]
		{
			UpgradeEntry::Stat stat;
			stat.gain = gains.read_f32();
			stat.cost = costs.read_f32();
			return stat;
		};
		UpgradeEntry entry;
		entry.name = ByteReader(record).read_padded_string(name_byte_size);
		entry.attack = read_stat();
		entry.hit_points = read_stat();
		entry.speed = read_stat();
		entry.range = read_stat();
		for (UpgradeEntry::Stat& stat : entry.armor) stat = read_stat();
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
