#include "formats/music.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <string_view>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/fixed_records.hpp"
#include "formats/riff.hpp"

namespace formats
{
namespace
{
constexpr int semitones_per_octave = 12;
constexpr uint32_t max_bar_count = 1000;
// more than an hour
constexpr uint32_t max_time = 1 << 24;

using Guid = std::vector<std::byte>;

Guid read_guid(ByteReader& reader)
{
	const std::span<const std::byte> bytes = reader.read_bytes(16);
	return Guid(bytes.begin(), bytes.end());
}

// UTF-16, of which everything but Latin-1 becomes a question mark
std::string read_wide_string(std::span<const std::byte> data)
{
	std::vector<std::byte> latin1;
	ByteReader reader(data);
	while (reader.get_remaining() >= 2)
	{
		const uint16_t c = reader.read_u16();
		if (c == 0) break;
		latin1.push_back(std::byte(c < 256 ? c : '?'));
	}
	return to_utf8(latin1);
}

int32_t read_time(ByteReader& reader)
{
	const int32_t time = int32_t(reader.read_u32());
	if (time < 0 || time > int32_t(max_time)) throw FormatError("The music has an invalid time");
	return time;
}

struct Meter
{
	uint32_t ticks_per_bar;
	uint32_t ticks_per_grid;
};

Meter read_meter(ByteReader& reader)
{
	const uint8_t beats_per_bar = reader.read_u8();
	const uint8_t beat = reader.read_u8();
	const uint16_t grids_per_beat = reader.read_u16();
	if (beats_per_bar == 0 || beat == 0 || grids_per_beat == 0) throw FormatError("The music has an invalid time signature");
	const uint32_t ticks_per_beat = ticks_per_quarter * 4 / beat;
	if (ticks_per_beat < grids_per_beat) throw FormatError("The music has an invalid time signature");
	return {.ticks_per_bar = ticks_per_beat * beats_per_bar, .ticks_per_grid = ticks_per_beat / grids_per_beat};
}

// what is at the positions of a grid, with a small shift
int32_t read_grid_time(uint32_t grid, int16_t offset, const Meter& meter)
{
	if (grid > max_time / meter.ticks_per_grid) throw FormatError("The music has an invalid time");
	return int32_t(grid * meter.ticks_per_grid) + offset;
}

// the records of a chunk that starts with their size
std::vector<std::span<const std::byte>> read_records(std::span<const std::byte> data, std::size_t min_byte_size)
{
	std::vector<std::span<const std::byte>> records;
	ByteReader reader(data);
	const uint32_t byte_size = reader.read_u32();
	if (byte_size < min_byte_size) throw FormatError("The music has records that are too short");
	while (reader.get_remaining() >= byte_size) records.push_back(reader.read_bytes(byte_size));
	return records;
}

MusicChord read_chord(std::span<const RiffChunk> chunks)
{
	ByteReader reader(get_chunk(chunks, "crdb").data);
	const uint32_t name_byte_size = reader.read_u32();
	reader.read_bytes(name_byte_size); // its name and time
	const uint32_t count = reader.read_u32();
	reader.read_u32(); // their size
	if (count == 0) throw FormatError("The music has no chord");
	MusicChord chord;
	chord.tones = reader.read_u32();
	chord.scale = reader.read_u32();
	reader.read_u32(); // which inversions are allowed
	reader.read_u32(); // the parts that it is for
	chord.root = reader.read_u8();
	chord.scale_root = reader.read_u8();
	constexpr uint32_t octave_mask = (1 << semitones_per_octave) - 1;
	if ((chord.tones & octave_mask) == 0 || (chord.scale & octave_mask) == 0) throw FormatError("The music has an empty chord");
	return chord;
}

// calls it with every list or chunk with this name, however deep it is
template<class Visitor>
void visit_chunks(std::span<const std::byte> data, std::string_view id, const Visitor& visitor, uint32_t depth = 0)
{
	constexpr uint32_t max_depth = 16;
	if (depth > max_depth) throw FormatError("The music has too many lists within each other");
	for (const RiffChunk& chunk : read_riff_chunks(data))
	{
		if (chunk.id == id) visitor(chunk);
		else if (chunk.is_list) visit_chunks(chunk.data, id, visitor, depth + 1);
	}
}

MusicPart read_part(std::span<const RiffChunk> chunks, Guid& guid)
{
	// the lowest bits: notes count from the root of the chord, and use its tones
	constexpr uint8_t uses_chord = 2;
	constexpr uint8_t as_in_part = 16;
	constexpr uint8_t controller_curve = 4;
	ByteReader header(get_chunk(chunks, "prth").data);
	const Meter meter = read_meter(header);
	header.read_bytes(32 * 4); // when the variations are allowed, which is always
	guid = read_guid(header);
	const uint32_t bar_count = header.read_u16();
	const uint8_t mode = header.read_u8();
	if (bar_count == 0 || bar_count > max_bar_count) throw FormatError("A part of the music has an invalid length");
	MusicPart part{.length = bar_count * meter.ticks_per_bar, .notes = {}, .curves = {}};
	if (const RiffChunk* const notes = find_chunk(chunks, "note"))
	{
		for (const std::span<const std::byte> record : read_records(notes->data, 22))
		{
			ByteReader reader(record);
			MusicNote note;
			const uint32_t grid = reader.read_u32();
			note.variations = reader.read_u32();
			note.duration = uint32_t(read_time(reader));
			note.time = read_grid_time(grid, int16_t(reader.read_u16()), meter);
			note.value = reader.read_u16();
			note.velocity = std::min<uint8_t>(reader.read_u8(), 127);
			reader.read_bytes(4); // by how much it varies, and the inversion
			const uint8_t note_mode = reader.read_u8();
			note.is_key = ((note_mode == as_in_part ? mode : note_mode) & uses_chord) == 0;
			part.notes.push_back(note);
		}
	}
	if (const RiffChunk* const curves = find_chunk(chunks, "crve"))
	{
		for (const std::span<const std::byte> record : read_records(curves->data, 28))
		{
			ByteReader reader(record);
			MusicCurve curve;
			const uint32_t grid = reader.read_u32();
			curve.variations = reader.read_u32();
			curve.duration = uint32_t(read_time(reader));
			reader.read_u32(); // when it is reset, which these aren't
			curve.time = read_grid_time(grid, int16_t(reader.read_u16()), meter);
			const auto read_value = [&] { return uint8_t(std::clamp<int>(int16_t(reader.read_u16()), 0, 127)); };
			curve.first_value = read_value();
			curve.last_value = read_value();
			reader.read_u16(); // the value after the reset
			const uint8_t kind = reader.read_u8();
			const uint8_t shape = reader.read_u8();
			curve.controller = reader.read_u8();
			// the others are aftertouch, which the instruments ignore, and a single pitch bend
			if (kind != controller_curve) continue;
			if (shape > uint8_t(MusicCurve::Shape::Sine)) throw FormatError("A curve of the music has an unknown shape");
			curve.shape = MusicCurve::Shape(shape);
			part.curves.push_back(curve);
		}
	}
	return part;
}

MusicPattern::Kind to_kind(uint16_t embellishment)
{
	switch (embellishment)
	{
	case 0: return MusicPattern::Kind::Normal;
	case 2: return MusicPattern::Kind::Break;
	case 4: return MusicPattern::Kind::Intro;
	case 8: return MusicPattern::Kind::End;
	default: break;
	}
	// some are a break as well
	if ((embellishment & 1) == 0) throw FormatError("A pattern of the music is of an unknown kind");
	return MusicPattern::Kind::Fill;
}
} // namespace

MusicSegment read_music_segment(std::span<const std::byte> data)
{
	const std::vector<RiffChunk> chunks = read_riff_file(data, "DMSG");
	MusicSegment segment;
	ByteReader header(get_chunk(chunks, "segh").data);
	header.read_u32(); // how often it repeats
	segment.length = uint32_t(read_time(header));

	bool has_tempo = false;
	visit_chunks(data, "tetr", [&](const RiffChunk& chunk)
	{
		if (has_tempo) return;
		ByteReader reader(chunk.data);
		reader.read_u32(); // the size of a record
		reader.read_u32(); // when it starts
		reader.read_u32();
		const uint64_t low = reader.read_u32();
		segment.tempo = std::bit_cast<double>(low | uint64_t(reader.read_u32()) << 32);
		has_tempo = true;
	});
	if (!has_tempo || !(segment.tempo >= 10.0 && segment.tempo <= 1000.0)) throw FormatError("The music has no valid tempo");

	bool has_chord = false;
	visit_chunks(data, "cord", [&](const RiffChunk& chunk)
	{
		if (!has_chord) segment.chord = read_chord(read_riff_chunks(chunk.data));
		has_chord = true;
	});
	if (!has_chord) throw FormatError("The music has no chord");

	visit_chunks(data, "bins", [&](const RiffChunk& chunk)
	{
		ByteReader reader(chunk.data);
		MusicInstrument instrument;
		instrument.patch = reader.read_u32();
		reader.read_bytes(5 * 4); // another patch, and the keys that it is needed for
		instrument.channel = reader.read_u32();
		reader.read_u32(); // which of these fields are used
		instrument.pan = std::min<uint8_t>(reader.read_u8(), 127);
		instrument.volume = std::min<uint8_t>(reader.read_u8(), 127);
		instrument.transpose = int16_t(reader.read_u16());
		segment.instruments.push_back(instrument);
	});
	visit_chunks(data, "DMRF", [&](const RiffChunk& chunk)
	{
		const std::vector<RiffChunk> reference = read_riff_chunks(chunk.data);
		const RiffChunk* const file = find_chunk(reference, "file");
		if (!file) return;
		const std::string name = read_wide_string(file->data);
		if (name.contains('/') || name.contains('\\') || name.contains(':')) throw FormatError("The music refers to a file outside of its directory");
		if (name.ends_with(".sty")) segment.style_file = name;
		else if (name.ends_with(".dls") && !std::ranges::contains(segment.dls_files, name)) segment.dls_files.push_back(name);
	});
	if (segment.style_file.empty()) throw FormatError("The music has no style");
	return segment;
}

MusicStyle read_music_style(std::span<const std::byte> data)
{
	const std::vector<RiffChunk> chunks = read_riff_file(data, "DMST");
	MusicStyle style;
	ByteReader header(get_chunk(chunks, "styh").data);
	style.ticks_per_bar = read_meter(header).ticks_per_bar;
	std::map<Guid, std::size_t> parts;
	for (const RiffChunk& chunk : chunks)
	{
		if (chunk.id != "part") continue;
		Guid guid;
		style.parts.push_back(read_part(read_riff_chunks(chunk.data), guid));
		parts.emplace(std::move(guid), style.parts.size() - 1);
	}
	for (const RiffChunk& chunk : chunks)
	{
		if (chunk.id != "pttn") continue;
		const std::vector<RiffChunk> content = read_riff_chunks(chunk.data);
		MusicPattern pattern;
		ByteReader reader(get_chunk(content, "ptnh").data);
		read_meter(reader);
		pattern.first_groove = reader.read_u8();
		pattern.last_groove = reader.read_u8();
		pattern.kind = to_kind(reader.read_u16());
		pattern.bar_count = reader.read_u16();
		if (pattern.bar_count == 0 || pattern.bar_count > max_bar_count) throw FormatError("A pattern of the music has an invalid length");
		if (const RiffChunk* const info = find_chunk(content, "UNFO"))
		{
			const std::vector<RiffChunk> names = read_riff_chunks(info->data);
			if (const RiffChunk* const name = find_chunk(names, "UNAM")) pattern.name = read_wide_string(name->data);
		}
		for (const RiffChunk& reference : content)
		{
			if (reference.id != "pref") continue;
			const std::vector<RiffChunk> fields = read_riff_chunks(reference.data);
			ByteReader field_reader(get_chunk(fields, "prfc").data);
			const auto part = parts.find(read_guid(field_reader));
			if (part == parts.end()) throw FormatError("A pattern of the music has an unknown part");
			pattern.parts.push_back({.index = part->second, .channel = field_reader.read_u16()});
		}
		style.patterns.push_back(std::move(pattern));
	}
	return style;
}

int get_key(const MusicNote& note, const MusicChord& chord)
{
	if (note.is_key) return note.value;
	const int octave = note.value >> 12;
	const int tone = note.value >> 8 & 15;
	const int step = note.value >> 4 & 15;
	const int accidental = (note.value & 15) - ((note.value & 8) != 0 ? 16 : 0);
	// the position of the bit with this index, where the lowest octave repeats
	const auto find = [](uint32_t bits, int index)
	{
		for (int position = 0;; position++)
		{
			if ((bits >> position % semitones_per_octave & 1) != 0 && index-- == 0) return position;
		}
	};
	int key = chord.root + find(chord.tones, tone);
	for (int i = 0; i < step; i++)
	{
		do key++;
		while ((chord.scale >> (key - chord.scale_root % semitones_per_octave + semitones_per_octave) % semitones_per_octave & 1) == 0);
	}
	// its octaves start one below those of the keys
	return key + accidental + (octave - 1) * semitones_per_octave;
}

std::vector<MusicEntry> read_music_table(std::span<const std::byte> data)
{
	constexpr std::size_t record_byte_size = 196;
	std::vector<MusicEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "music"))
	{
		ByteReader reader(record);
		reader.read_bytes(8); // its number and index
		reader.read_padded_string(100); // its name
		MusicEntry entry;
		entry.segment_file = reader.read_padded_string(56);
		entry.high_frequency_ratio = reader.read_f32();
		entry.reverb_level = reader.read_f32();
		entry.reverb_ms = reader.read_f32();
		// the first one is empty
		if (!entry.segment_file.empty()) entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
