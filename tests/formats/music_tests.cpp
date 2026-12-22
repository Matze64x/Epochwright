#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "formats/dls.hpp"
#include "formats/error.hpp"
#include "formats/music.hpp"
#include "formats/riff.hpp"
#include "music_files.hpp"

using formats::FormatError;

TEST_CASE("chunks are read with their padding, and nested ones on demand")
{
	const std::vector<std::byte> inner = make_chunk("abcd", {std::byte(1), std::byte(2), std::byte(3)});
	std::vector<std::byte> data = make_list("RIFF", "TEST", {inner, make_chunk("efgh", {})});
	const std::vector<formats::RiffChunk> chunks = formats::read_riff_file(data, "TEST");
	REQUIRE(chunks.size() == 2);
	CHECK(chunks[0].data.size() == 3);
	CHECK(chunks[1].id == "efgh");
	CHECK(formats::find_chunk(chunks, "none") == nullptr);
	CHECK_THROWS_AS(formats::get_chunk(chunks, "none"), FormatError);
	CHECK_THROWS_AS(formats::read_riff_file(data, "ELSE"), FormatError);
	data.resize(data.size() - 9);
	CHECK_THROWS_AS(formats::read_riff_file(data, "TEST"), FormatError);
}

TEST_CASE("instruments are read with their samples")
{
	const formats::DlsCollection collection = formats::read_dls(make_dls(100, 40, 60));
	REQUIRE(collection.instruments.size() == 1);
	CHECK(collection.instruments[0].patch == 0x010203);
	REQUIRE(collection.instruments[0].connections.size() == 1);
	CHECK(collection.instruments[0].connections[0].destination == 0x209);
	REQUIRE(collection.instruments[0].regions.size() == 1);
	const formats::DlsRegion& region = collection.instruments[0].regions[0];
	CHECK(region.first_key == 10);
	CHECK(region.last_key == 100);
	REQUIRE(region.settings);
	CHECK(region.settings->unity_key == 69);
	CHECK(region.settings->gain == -6.0f);
	REQUIRE(region.settings->loop);
	CHECK(region.settings->loop->start == 40);
	CHECK(collection.waves.at(region.wave).samples.size() == 100);

	// a bit too long is what the game's files have
	CHECK(formats::read_dls(make_dls(100, 40, 61)).instruments[0].regions[0].settings->loop->length == 60);
	CHECK_THROWS_AS(formats::read_dls(make_dls(100, 100, 5)), FormatError);
	CHECK_THROWS_AS(formats::read_dls(make_dls(100, 40, 0)), FormatError);
}

TEST_CASE("damaged music is read or rejected, but nothing else happens")
{
	for (const std::vector<std::byte>& file : {make_dls(20, 4, 8), make_segment(), make_style()})
	{
		for (std::size_t i = 0; i < file.size(); i++)
		{
			for (const int value : {0, 1, 127, 255})
			{
				std::vector<std::byte> damaged = file;
				damaged[i] = std::byte(value);
				try { formats::read_dls(damaged); } catch (const FormatError&) {}
				try { formats::read_music_segment(damaged); } catch (const FormatError&) {}
				try { formats::read_music_style(damaged); } catch (const FormatError&) {}
			}
		}
	}
	SUCCEED();
}

TEST_CASE("a segment tells the tempo, the chord, the instruments and the files")
{
	const formats::MusicSegment segment = formats::read_music_segment(make_segment());
	CHECK(segment.length == 4 * 3072);
	CHECK(segment.tempo == 120.0);
	CHECK(segment.chord.tones == 0x891);
	REQUIRE(segment.instruments.size() == 1);
	CHECK(segment.instruments[0].channel == 5);
	CHECK(segment.instruments[0].patch == 0x010203);
	CHECK(segment.instruments[0].transpose == -12);
	CHECK(segment.style_file == "Test.sty");
	CHECK(segment.dls_files == std::vector<std::string>{"Test.dls"});
}

TEST_CASE("a style has patterns that consist of parts")
{
	const formats::MusicStyle style = formats::read_music_style(make_style());
	CHECK(style.ticks_per_bar == 3072);
	REQUIRE(style.parts.size() == 1);
	CHECK(style.parts[0].length == 3072);
	REQUIRE(style.parts[0].notes.size() == 1);
	const formats::MusicNote& note = style.parts[0].notes[0];
	// the third grid of two per beat, and a bit earlier
	CHECK(note.time == 2 * 384 - 10);
	CHECK(note.duration == 700);
	CHECK(!note.is_key);
	REQUIRE(style.parts[0].curves.size() == 1);
	CHECK(style.parts[0].curves[0].controller == 7);
	CHECK(style.parts[0].curves[0].last_value == 127);
	REQUIRE(style.patterns.size() == 5);
	CHECK(style.patterns[1].name == "Calm");
	CHECK(style.patterns[1].kind == formats::MusicPattern::Kind::Normal);
	CHECK(style.patterns[1].first_groove == 2);
	CHECK(style.patterns[1].parts.at(0).channel == 5);
	CHECK(style.patterns[4].kind == formats::MusicPattern::Kind::End);
}

TEST_CASE("notes stand for a tone of the chord and steps in the scale")
{
	const formats::MusicChord chord{.tones = 0x891, .scale = 0xab5ab5, .root = 0, .scale_root = 0};
	const auto get_key = [&](uint16_t value) { return formats::get_key(formats::MusicNote{.time = 0, .duration = 1, .variations = 1, .value = value, .is_key = false, .velocity = 1}, chord); };
	CHECK(get_key(0x5000) == 48); // c
	CHECK(get_key(0x5100) == 52); // e
	CHECK(get_key(0x5200) == 55); // g
	CHECK(get_key(0x5300) == 59); // h
	CHECK(get_key(0x5110) == 53); // f
	CHECK(get_key(0x5120) == 55); // g
	CHECK(get_key(0x511f) == 52); // f flat
	CHECK(get_key(0x5001) == 49); // c sharp
	CHECK(get_key(0x5310) == 60); // the next c
	CHECK(formats::get_key(formats::MusicNote{.time = 0, .duration = 1, .variations = 1, .value = 36, .is_key = true, .velocity = 1}, chord) == 36);
}
