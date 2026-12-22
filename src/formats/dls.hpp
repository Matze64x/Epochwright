#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace formats
{
// how a sample is played
struct DlsSampleSettings
{
	// the key at which it sounds as it was recorded
	uint16_t unity_key = 60;
	// in cents
	int16_t fine_tune = 0;
	// in decibels
	float gain = 0.0f;
	struct Loop
	{
		// in samples
		uint32_t start;
		uint32_t length;
	};
	std::optional<Loop> loop;
};

struct DlsWave
{
	uint32_t sample_rate;
	// one channel
	std::vector<int16_t> samples;
	std::optional<DlsSampleSettings> settings;
};

// What shapes the sound of an instrument. A source, maybe scaled by a control, changes a destination by up to the scale.
struct DlsConnection
{
	uint16_t source;
	uint16_t control;
	uint16_t destination;
	int32_t scale;
};

struct DlsRegion
{
	uint16_t first_key;
	uint16_t last_key;
	uint16_t first_velocity;
	uint16_t last_velocity;
	// those of the same group cut each other off; 0 for none
	uint16_t key_group;
	// in DlsCollection::waves
	std::size_t wave;
	// instead of the wave's
	std::optional<DlsSampleSettings> settings;
	// instead of the instrument's, if there are any
	std::vector<DlsConnection> connections;
};

struct DlsInstrument
{
	// as in MusicInstrument::patch
	uint32_t patch;
	std::vector<DlsRegion> regions;
	std::vector<DlsConnection> connections;
};

// Instruments made of recorded samples ("downloadable sounds", level 1).
struct DlsCollection
{
	std::vector<DlsInstrument> instruments;
	std::vector<DlsWave> waves;
};

DlsCollection read_dls(std::span<const std::byte> data);
} // namespace formats
