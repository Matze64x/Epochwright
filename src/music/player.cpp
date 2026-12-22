#include "music/player.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <tuple>

namespace music
{
namespace
{
using Kind = formats::MusicPattern::Kind;

// how many samples controllers stay the same for
constexpr std::size_t block_size = 128;
// a change of the mood waits until the end of a phrase of this many bars
constexpr int64_t bars_per_phrase = 4;
// of patterns as they are composed, as an ear for how loud all instruments get together
constexpr float master_gain = 0.8f;
constexpr uint32_t composed_groove = 1;

uint8_t get_groove(Mood mood)
{
	return uint8_t(2 + int(mood));
}

// leaves most of it alone, and never gets louder than 1
float limit(float sample)
{
	constexpr float threshold = 0.7f;
	const float size = std::abs(sample);
	if (size <= threshold) return sample;
	return std::copysign(threshold + (1.0f - threshold) * std::tanh((size - threshold) / (1.0f - threshold)), sample);
}
} // namespace

Player::Player(std::shared_ptr<const Piece> new_piece, uint32_t seed, int sample_rate) : piece(std::move(new_piece)), synthesizer(piece->collections, piece->segment.instruments, sample_rate), reverb(piece->reverb, sample_rate), random(seed + 1), ticks_per_sample(piece->segment.tempo / 60.0 * formats::ticks_per_quarter / sample_rate)
{}

void Player::render(std::span<float> samples)
{
	std::ranges::fill(samples, 0.0f);
	for (std::size_t first = 0; first < samples.size(); first += 2 * block_size)
	{
		const std::span<float> block = samples.subspan(first, std::min(2 * block_size, samples.size() - first));
		update_patterns();
		while (next_event < events.size() && double(events[next_event].time) <= time) play(events[next_event++]);
		update_curves();
		synthesizer.render(block);
		time += double(block.size() / 2) * ticks_per_sample;
	}
	reverb.process(samples);
	for (float& sample : samples) sample = limit(sample * master_gain);
}

void Player::update_patterns()
{
	if (is_ending) return;
	const int64_t ticks_per_bar = piece->style.ticks_per_bar;
	// notes can start slightly before their pattern, so it is prepared a bar earlier
	const int64_t now = int64_t(time) + ticks_per_bar;
	if (mood != pattern_mood && !played_patterns.empty())
	{
		// the introduction goes on until there is a battle
		const bool is_worth_it = !is_introduction || mood == Mood::Battle;
		const int64_t phrase = ticks_per_bar * bars_per_phrase;
		const int64_t end = pattern_start + ((now - pattern_start) / phrase + 1) * phrase;
		if (is_worth_it && end < pattern_end) cut(end);
	}
	while (now >= pattern_end && !is_ending)
	{
		if (played_patterns.empty())
		{
			// the longest one, as the others are for single instruments
			std::vector<std::size_t> introductions = find_patterns(Kind::Intro, composed_groove);
			if (introductions.empty()) introductions = find_patterns(Kind::Normal, composed_groove);
			if (introductions.empty()) introductions = find_patterns(Kind::Intro, get_groove(Mood::Calm));
			if (!introductions.empty())
			{
				start_pattern(*std::ranges::max_element(introductions, {}, [&](std::size_t i) { return piece->style.patterns[i].bar_count; }));
				continue;
			}
		}
		is_introduction = false;
		const bool is_new_mood = mood != pattern_mood;
		pattern_mood = mood;
		if (pattern_start > int64_t(piece->segment.length) && !is_new_mood && mood != Mood::Battle)
		{
			const std::vector<std::size_t> endings = find_patterns(Kind::End, get_groove(mood));
			if (!endings.empty()) start_pattern(choose(endings));
			is_ending = true;
			return;
		}
		if (is_new_mood)
		{
			if (const std::vector<std::size_t> fills = find_patterns(Kind::Fill, get_groove(mood)); !fills.empty())
			{
				start_pattern(choose(fills));
				continue;
			}
		}
		std::vector<std::size_t> patterns = find_patterns(Kind::Normal, get_groove(mood));
		if (patterns.empty())
		{
			is_ending = true;
			return;
		}
		start_pattern(choose(patterns));
	}
}

void Player::cut(int64_t end)
{
	pattern_end = end;
	std::vector<Event> kept(events.begin(), events.begin() + std::ptrdiff_t(next_event));
	for (std::size_t i = next_event; i < events.size(); i++)
	{
		Event event = events[i];
		if (event.time >= end && event.kind != Event::Kind::NoteEnd) continue;
		// what still sounds then ends with it
		if (event.kind == Event::Kind::NoteEnd) event.time = std::min(event.time, end);
		kept.push_back(event);
	}
	events = std::move(kept);
	const auto by_time = [](const Event& event) { return std::tuple(event.time, event.kind); };
	std::ranges::stable_sort(events.begin() + std::ptrdiff_t(next_event), events.end(), {}, by_time);
}

std::vector<std::size_t> Player::find_patterns(Kind kind, uint8_t groove) const
{
	std::vector<std::size_t> indices;
	for (std::size_t i = 0; i < piece->style.patterns.size(); i++)
	{
		const formats::MusicPattern& pattern = piece->style.patterns[i];
		if (pattern.kind == kind && pattern.first_groove <= groove && pattern.last_groove >= groove && !pattern.parts.empty()) indices.push_back(i);
	}
	return indices;
}

std::size_t Player::choose(std::span<const std::size_t> indices)
{
	// not one of the last ones again, if there is enough choice
	std::vector<std::size_t> fresh;
	const std::size_t remembered = std::min(indices.size() / 2, played_patterns.size());
	const std::span<const std::size_t> last = std::span(played_patterns).last(remembered);
	std::ranges::copy_if(indices, std::back_inserter(fresh), [&](std::size_t i) { return !std::ranges::contains(last, i); });
	const std::span<const std::size_t> choices = fresh.empty() ? indices : std::span<const std::size_t>(fresh);
	return choices[random() % choices.size()];
}

void Player::start_pattern(std::size_t index)
{
	const formats::MusicPattern& pattern = piece->style.patterns[index];
	pattern_start = pattern_end;
	pattern_end = pattern_start + int64_t(pattern.bar_count) * piece->style.ticks_per_bar;
	played_patterns.push_back(index);
	events.erase(events.begin(), events.begin() + std::ptrdiff_t(next_event));
	next_event = 0;
	for (const formats::MusicPattern::Part& reference : pattern.parts)
	{
		const formats::MusicPart& part = piece->style.parts[reference.index];
		// most parts have only one that they play
		uint32_t used = 0;
		for (const formats::MusicNote& note : part.notes) used |= note.variations;
		std::vector<uint32_t> variations;
		for (uint32_t i = 0; i < 32; i++)
		{
			if ((used >> i & 1) != 0) variations.push_back(uint32_t(1) << i);
		}
		const uint32_t variation = variations.empty() ? UINT32_MAX : variations[random() % variations.size()];
		for (int64_t start = pattern_start; start < pattern_end; start += part.length)
		{
			for (const formats::MusicNote& note : part.notes)
			{
				const int64_t note_time = start + note.time;
				if ((note.variations & variation) == 0 || note_time >= pattern_end) continue;
				const Event event{.time = note_time, .kind = Event::Kind::NoteStart, .channel = reference.channel, .key = formats::get_key(note, piece->segment.chord), .velocity = note.velocity, .curve = nullptr};
				events.push_back(event);
				events.push_back(event);
				events.back().kind = Event::Kind::NoteEnd;
				events.back().time = note_time + std::max<int64_t>(note.duration, 1);
			}
			for (const formats::MusicCurve& curve : part.curves)
			{
				if ((curve.variations & variation) == 0 || start + curve.time >= pattern_end) continue;
				events.push_back({.time = start + curve.time, .kind = Event::Kind::Curve, .channel = reference.channel, .key = 0, .velocity = 0, .curve = &curve});
			}
		}
	}
	std::ranges::stable_sort(events, {}, [](const Event& event) { return std::tuple(event.time, event.kind); });
}

void Player::play(const Event& event)
{
	switch (event.kind)
	{
	case Event::Kind::NoteStart: synthesizer.start_note(event.channel, event.key, event.velocity); break;
	case Event::Kind::NoteEnd: synthesizer.stop_note(event.channel, event.key); break;
	case Event::Kind::Curve:
		// a new one replaces an old one of the same controller
		std::erase_if(curves, [&](const ActiveCurve& active) { return active.channel == event.channel && active.curve->controller == event.curve->controller; });
		curves.push_back({.time = event.time, .channel = event.channel, .curve = event.curve});
		break;
	}
}

void Player::update_curves()
{
	std::erase_if(curves, [&](const ActiveCurve& active)
	{
		const formats::MusicCurve& curve = *active.curve;
		const double duration = std::max(double(curve.duration), 1.0);
		const float progress = float(std::clamp((time - double(active.time)) / duration, 0.0, 1.0));
		float part = progress;
		switch (curve.shape)
		{
		case formats::MusicCurve::Shape::Linear: break;
		case formats::MusicCurve::Shape::Instant: part = 1.0f; break;
		case formats::MusicCurve::Shape::Exponential: part = progress * progress; break;
		case formats::MusicCurve::Shape::Logarithmic: part = std::sqrt(progress); break;
		case formats::MusicCurve::Shape::Sine: part = 0.5f - 0.5f * std::cos(progress * std::numbers::pi_v<float>); break;
		}
		const float value = std::lerp(float(curve.first_value), float(curve.last_value), part);
		if (curve.controller == 7) synthesizer.set_volume(active.channel, value);
		else if (curve.controller == 10) synthesizer.set_pan(active.channel, value);
		return progress >= 1.0f;
	});
}
} // namespace music
