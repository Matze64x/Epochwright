#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <vector>

#include "music/piece.hpp"
#include "music/reverb.hpp"
#include "music/synthesizer.hpp"

namespace music
{
enum class Mood : uint8_t
{
	Calm,
	Tense,
	Battle
};

// Puts a piece together while it plays: its composed introduction, then patterns that fit the mood, and an ending. When the
// mood changes, it gets to other patterns after a few bars.
class Player
{
public:
	Player(std::shared_ptr<const Piece> piece, uint32_t seed, int sample_rate);

	void set_mood(Mood new_mood) { mood = new_mood; }
	// fills it with samples that alternate between left and right, from -1 to 1
	void render(std::span<float> samples);
	bool is_finished() const { return is_ending && next_event == events.size() && curves.empty() && synthesizer.is_silent(); }
	// what is being played, for tests and debugging
	const std::vector<std::size_t>& get_played_patterns() const { return played_patterns; }

private:
	struct Event
	{
		enum class Kind : uint8_t
		{
			// first those that end, so that a note can be repeated at once
			NoteEnd,
			Curve,
			NoteStart
		};
		// in ticks from the start of the piece
		int64_t time;
		Kind kind;
		uint32_t channel;
		int key;
		uint8_t velocity;
		const formats::MusicCurve* curve;
	};
	struct ActiveCurve
	{
		int64_t time;
		uint32_t channel;
		const formats::MusicCurve* curve;
	};

	std::shared_ptr<const Piece> piece;
	Synthesizer synthesizer;
	Reverb reverb;
	std::minstd_rand random;
	Mood mood = Mood::Calm;
	double ticks_per_sample;
	double time = 0.0;
	// sorted by time; those before next_event are over
	std::vector<Event> events;
	std::size_t next_event = 0;
	std::vector<ActiveCurve> curves;
	std::vector<std::size_t> played_patterns;
	int64_t pattern_start = 0;
	int64_t pattern_end = 0;
	// what the current pattern is for
	Mood pattern_mood = Mood::Calm;
	bool is_introduction = true;
	bool is_ending = false;

	void update_patterns();
	// ends the current pattern early
	void cut(int64_t end);
	// nothing if the piece has none of this kind
	std::vector<std::size_t> find_patterns(formats::MusicPattern::Kind kind, uint8_t groove) const;
	void start_pattern(std::size_t index);
	std::size_t choose(std::span<const std::size_t> indices);
	void play(const Event& event);
	void update_curves();
};
} // namespace music
