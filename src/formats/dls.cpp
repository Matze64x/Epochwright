#include "formats/dls.hpp"

#include <algorithm>
#include <map>
#include <string_view>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/riff.hpp"

namespace formats
{
namespace
{
constexpr uint32_t drum_flag = 0x80000000;
constexpr uint32_t max_sample_rate = 192000;
constexpr float gain_units_per_decibel = 655360.0f;

DlsSampleSettings read_settings(std::span<const std::byte> data)
{
	ByteReader reader(data);
	const uint32_t byte_size = reader.read_u32();
	DlsSampleSettings settings;
	settings.unity_key = reader.read_u16();
	settings.fine_tune = int16_t(reader.read_u16());
	settings.gain = float(int32_t(reader.read_u32())) / gain_units_per_decibel;
	reader.read_u32(); // options
	const uint32_t loop_count = reader.read_u32();
	if (loop_count == 0) return settings;
	ByteReader loop(data.subspan(std::min<std::size_t>(byte_size, data.size())));
	loop.read_u32(); // its size
	loop.read_u32(); // always forward
	settings.loop = DlsSampleSettings::Loop{.start = loop.read_u32(), .length = 0};
	settings.loop->length = loop.read_u32();
	return settings;
}

// Some loops of the game's files end a sample too late.
void limit_loop(DlsSampleSettings& settings, std::size_t sample_count)
{
	if (!settings.loop) return;
	if (settings.loop->length == 0 || settings.loop->start >= sample_count) throw FormatError("The loop of a sample is outside of it");
	settings.loop->length = uint32_t(std::min<std::size_t>(settings.loop->length, sample_count - settings.loop->start));
}

std::vector<DlsConnection> read_connections(std::span<const RiffChunk> chunks)
{
	std::vector<DlsConnection> connections;
	for (const RiffChunk& list : chunks)
	{
		if (list.id != "lart" && list.id != "lar2") continue;
		for (const RiffChunk& chunk : read_riff_chunks(list.data))
		{
			if (chunk.id != "art1" && chunk.id != "art2") continue;
			ByteReader header(chunk.data);
			const uint32_t byte_size = header.read_u32();
			const uint32_t count = header.read_u32();
			if (byte_size > chunk.data.size()) throw FormatError("The articulation of an instrument is too short");
			ByteReader reader(chunk.data.subspan(byte_size));
			for (uint32_t i = 0; i < count; i++)
			{
				DlsConnection connection;
				connection.source = reader.read_u16();
				connection.control = reader.read_u16();
				connection.destination = reader.read_u16();
				reader.read_u16(); // how it is transformed, which level 1 doesn't use
				connection.scale = int32_t(reader.read_u32());
				connections.push_back(connection);
			}
		}
	}
	return connections;
}

DlsWave read_wave(std::span<const RiffChunk> chunks)
{
	ByteReader format(get_chunk(chunks, "fmt ").data);
	const uint16_t kind = format.read_u16();
	const uint16_t channel_count = format.read_u16();
	DlsWave wave;
	wave.sample_rate = format.read_u32();
	format.read_u32(); // bytes per second
	format.read_u16(); // bytes per sample
	const uint16_t bit_count = format.read_u16();
	if (kind != 1 || channel_count != 1 || (bit_count != 8 && bit_count != 16) || wave.sample_rate == 0 || wave.sample_rate > max_sample_rate) throw FormatError("A sample has an unknown format");
	const std::span<const std::byte> data = get_chunk(chunks, "data").data;
	ByteReader reader(data);
	wave.samples.resize(data.size() / (bit_count / 8));
	for (int16_t& sample : wave.samples) sample = bit_count == 16 ? int16_t(reader.read_u16()) : int16_t((int(reader.read_u8()) - 128) * 256);
	if (const RiffChunk* const settings = find_chunk(chunks, "wsmp")) wave.settings = read_settings(settings->data);
	if (wave.settings) limit_loop(*wave.settings, wave.samples.size());
	return wave;
}
} // namespace

DlsCollection read_dls(std::span<const std::byte> data)
{
	const std::vector<RiffChunk> chunks = read_riff_file(data, "DLS ");
	DlsCollection collection;

	// regions refer to the entries of a table, which has the positions of the waves
	std::map<uint32_t, std::size_t> waves_by_position;
	const RiffChunk& pool = get_chunk(chunks, "wvpl");
	for (const RiffChunk& chunk : read_riff_chunks(pool.data))
	{
		if (chunk.id != "wave") continue;
		// from the header of its list on
		constexpr std::ptrdiff_t header_byte_size = 12;
		waves_by_position.emplace(uint32_t(chunk.data.data() - pool.data.data() - header_byte_size), collection.waves.size());
		collection.waves.push_back(read_wave(read_riff_chunks(chunk.data)));
	}
	std::vector<std::size_t> waves;
	const std::span<const std::byte> table = get_chunk(chunks, "ptbl").data;
	ByteReader table_header(table);
	const uint32_t table_header_byte_size = table_header.read_u32();
	const uint32_t wave_count = table_header.read_u32();
	if (table_header_byte_size > table.size()) throw FormatError("The table of samples is too short");
	ByteReader positions(table.subspan(table_header_byte_size));
	for (uint32_t i = 0; i < wave_count; i++)
	{
		const auto wave = waves_by_position.find(positions.read_u32());
		if (wave == waves_by_position.end()) throw FormatError("The table of samples has a wrong position");
		waves.push_back(wave->second);
	}

	for (const RiffChunk& instrument_chunk : read_riff_chunks(get_chunk(chunks, "lins").data))
	{
		if (instrument_chunk.id != "ins ") continue;
		const std::vector<RiffChunk> parts = read_riff_chunks(instrument_chunk.data);
		DlsInstrument instrument;
		ByteReader header(get_chunk(parts, "insh").data);
		header.read_u32(); // the number of regions
		const uint32_t bank = header.read_u32();
		instrument.patch = (bank & 0x7f7f) << 8 | (header.read_u32() & 0x7f) | (bank & drum_flag);
		instrument.connections = read_connections(parts);
		for (const RiffChunk& region_chunk : read_riff_chunks(get_chunk(parts, "lrgn").data))
		{
			if (region_chunk.id != "rgn " && region_chunk.id != "rgn2") continue;
			const std::vector<RiffChunk> region_parts = read_riff_chunks(region_chunk.data);
			DlsRegion region;
			ByteReader ranges(get_chunk(region_parts, "rgnh").data);
			region.first_key = ranges.read_u16();
			region.last_key = ranges.read_u16();
			region.first_velocity = ranges.read_u16();
			region.last_velocity = ranges.read_u16();
			ranges.read_u16(); // options
			region.key_group = ranges.read_u16();
			ByteReader link(get_chunk(region_parts, "wlnk").data);
			link.read_u32(); // options and phase group
			link.read_u32(); // channel
			const uint32_t index = link.read_u32();
			if (index >= waves.size()) throw FormatError("An instrument has an unknown sample");
			region.wave = waves[index];
			if (const RiffChunk* const settings = find_chunk(region_parts, "wsmp")) region.settings = read_settings(settings->data);
			region.connections = read_connections(region_parts);
			if (region.settings) limit_loop(*region.settings, collection.waves[region.wave].samples.size());
			instrument.regions.push_back(std::move(region));
		}
		collection.instruments.push_back(std::move(instrument));
	}
	return collection;
}
} // namespace formats
