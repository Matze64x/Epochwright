#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/music_files.hpp"
#include "music/player.hpp"
#include "music/synthesizer.hpp"

namespace
{
constexpr int sample_rate = 44100;

std::shared_ptr<const music::Piece> make_piece()
{
	music::Piece piece;
	piece.segment = formats::read_music_segment(make_segment());
	piece.style = formats::read_music_style(make_style());
	piece.collections.push_back(std::make_shared<const formats::DlsCollection>(formats::read_dls(make_dls(800, 400, 400))));
	return std::make_shared<const music::Piece>(std::move(piece));
}

float get_peak(std::span<const float> samples)
{
	return std::abs(std::ranges::max(samples, {}, [](float sample) { return std::abs(sample); }));
}

std::vector<std::string> get_names(const music::Player& player, const music::Piece& piece)
{
	std::vector<std::string> names;
	for (const std::size_t pattern : player.get_played_patterns()) names.push_back(piece.style.patterns[pattern].name);
	return names;
}
} // namespace

TEST_CASE("a note sounds at its pitch until it is stopped")
{
	const std::shared_ptr<const music::Piece> piece = make_piece();
	music::Synthesizer synthesizer(piece->collections, piece->segment.instruments, sample_rate);
	// the instrument is transposed down to its recorded pitch, 3520 Hz
	synthesizer.start_note(5, 81, 127);
	std::vector<float> samples(2 * sample_rate);
	synthesizer.render(samples);
	int crossings = 0;
	for (std::size_t i = 2; i < samples.size(); i += 2) crossings += samples[i - 2] < 0.0f && samples[i] >= 0.0f ? 1 : 0;
	CHECK(std::abs(crossings - 3520) <= 3);
	CHECK(get_peak(samples) > 0.2f);
	synthesizer.stop_note(5, 81);
	synthesizer.render(samples);
	CHECK(synthesizer.is_silent());

	// outside of the instrument's keys, and on a channel without one
	synthesizer.start_note(5, 120, 127);
	synthesizer.start_note(6, 81, 127);
	CHECK(synthesizer.is_silent());
}

TEST_CASE("a piece starts with its introduction and ends")
{
	const std::shared_ptr<const music::Piece> piece = make_piece();
	music::Player player(piece, 1, sample_rate);
	std::vector<float> samples(sample_rate);
	float peak = 0.0f;
	int half_seconds = 0;
	for (; !player.is_finished() && half_seconds < 100; half_seconds++)
	{
		player.render(samples);
		peak = std::max(peak, get_peak(samples));
	}
	CHECK(peak > 0.1f);
	CHECK(peak <= 1.0f);
	const std::vector<std::string> names = get_names(player, *piece);
	REQUIRE(names.size() >= 3);
	CHECK(names.front() == "Intro");
	CHECK(names[1] == "Calm");
	CHECK(names.back() == "End");
	// a bar takes two seconds
	CHECK(half_seconds >= int(names.size()) * 4 - 4);
	CHECK(half_seconds <= int(names.size()) * 4 + 4);
}

TEST_CASE("the music follows the mood")
{
	const std::shared_ptr<const music::Piece> piece = make_piece();
	music::Player player(piece, 1, sample_rate);
	std::vector<float> samples(2 * 2 * sample_rate);
	player.render(samples);
	player.set_mood(music::Mood::Battle);
	for (int i = 0; i < 8; i++) player.render(samples);
	const std::vector<std::string> names = get_names(player, *piece);
	CHECK(names.back() == "Battle");
	// it doesn't end in the middle of a battle
	CHECK(!player.is_finished());
	player.set_mood(music::Mood::Tense);
	for (int i = 0; i < 3; i++) player.render(samples);
	CHECK(get_names(player, *piece).back() == "Tense");
}
