#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// The game's music as DirectMusic stores it, see docs/formats/music.md. Times are in ticks, of which a quarter note has 768.
constexpr uint32_t ticks_per_quarter = 768;

// the instrument of a channel
struct MusicInstrument
{
	uint32_t channel;
	// two bytes for the bank, one for the program, and the highest bit for drums
	uint32_t patch;
	// from 0 to 127, 64 is the middle
	uint8_t pan;
	uint8_t volume;
	// in semitones
	int16_t transpose;
};

// which notes the degrees of the parts stand for
struct MusicChord
{
	// a bit per semitone above the root
	uint32_t tones;
	uint32_t scale;
	uint8_t root;
	uint8_t scale_root;
};

// what ties a piece together, from an .sgt file
struct MusicSegment
{
	// in ticks
	uint32_t length;
	// in quarter notes per minute
	double tempo;
	MusicChord chord;
	std::vector<MusicInstrument> instruments;
	std::string style_file;
	std::vector<std::string> dls_files;
};

struct MusicNote
{
	// from the start of the part, or slightly before it
	int32_t time;
	uint32_t duration;
	// a bit for each of the 32 variations of the part
	uint32_t variations;
	// octave, tone of the chord, steps in the scale and semitones, in four bits each; or a key
	uint16_t value;
	bool is_key;
	uint8_t velocity;
};

// moves a controller from one value to another
struct MusicCurve
{
	enum class Shape : uint8_t
	{
		Linear,
		Instant,
		Exponential,
		Logarithmic,
		Sine
	};
	int32_t time;
	uint32_t duration;
	uint32_t variations;
	Shape shape;
	// as in MIDI: 7 is the volume and 10 the pan
	uint8_t controller;
	uint8_t first_value;
	uint8_t last_value;
};

struct MusicPart
{
	// it repeats to fill a longer pattern
	uint32_t length;
	std::vector<MusicNote> notes;
	std::vector<MusicCurve> curves;
};

struct MusicPattern
{
	enum class Kind : uint8_t
	{
		Normal,
		Fill,
		Break,
		Intro,
		End
	};
	struct Part
	{
		// in MusicStyle::parts
		std::size_t index;
		uint32_t channel;
	};
	std::string name;
	Kind kind;
	// how lively the music has to be for it: 1 is composed as a whole, 2 calm and 4 a battle
	uint8_t first_groove;
	uint8_t last_groove;
	uint32_t bar_count;
	std::vector<Part> parts;
};

// what a piece is put together from, from an .sty file
struct MusicStyle
{
	uint32_t ticks_per_bar;
	std::vector<MusicPart> parts;
	std::vector<MusicPattern> patterns;
};

MusicSegment read_music_segment(std::span<const std::byte> data);
MusicStyle read_music_style(std::span<const std::byte> data);
// the MIDI key of a note
int get_key(const MusicNote& note, const MusicChord& chord);

// a piece of music, from db/dbmusic.dat
struct MusicEntry
{
	// without the extension
	std::string segment_file;
	// of the reverb: the level in decibels, how long it lasts, and by how much faster high frequencies fade
	float reverb_level;
	float reverb_ms;
	float high_frequency_ratio;
};

std::vector<MusicEntry> read_music_table(std::span<const std::byte> data);
} // namespace formats
