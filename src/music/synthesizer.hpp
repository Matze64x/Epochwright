#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "formats/dls.hpp"
#include "formats/music.hpp"

namespace music
{
// Plays notes with the samples of instruments, as DirectMusic's synthesizer does.
class Synthesizer
{
public:
	// The first collection that has an instrument is used. What none of them has is silent.
	Synthesizer(std::vector<std::shared_ptr<const formats::DlsCollection>> collections, std::span<const formats::MusicInstrument> instruments, int sample_rate);

	void start_note(uint32_t channel, int key, uint8_t velocity);
	void stop_note(uint32_t channel, int key);
	void set_volume(uint32_t channel, float value);
	void set_pan(uint32_t channel, float value);
	// adds to samples that alternate between left and right
	void render(std::span<float> samples);
	bool is_silent() const { return voices.empty(); }

private:
	struct Channel
	{
		const formats::DlsCollection* collection = nullptr;
		const formats::DlsInstrument* instrument = nullptr;
		// from 0 to 127
		float volume = 100.0f;
		float pan = 64.0f;
		int transpose = 0;
		bool is_drum = false;
	};
	// The loudness over time. It rises straight, and falls by a number of decibels per second.
	struct Envelope
	{
		float attack_step = 0.0f;
		float decay_step = 0.0f;
		float release_step = 0.0f;
		float sustain_attenuation = 0.0f;
	};
	struct Voice
	{
		uint32_t channel;
		int key;
		uint16_t key_group;
		const formats::DlsWave* wave;
		std::optional<formats::DlsSampleSettings::Loop> loop;
		double position = 0.0;
		// samples of the wave per sample of the output
		double speed;
		float gain;
		// from -1 to 1, in addition to that of the channel
		float pan = 0.0f;
		Envelope envelope;
		bool is_attacking = true;
		bool is_released = false;
		float level = 0.0f;
		float attenuation = 0.0f;
		// a slow swinging of the pitch and the loudness
		float swing_position = 0.0f;
		float swing_step = 0.0f;
		float swing_delay = 0.0f;
		float swing_cents = 0.0f;
		float swing_decibels = 0.0f;
	};
	static constexpr std::size_t max_voice_count = 96;
	static constexpr std::size_t channel_count = 32;
	// how many samples the slow changes stay the same for
	static constexpr std::size_t block_size = 32;

	std::vector<std::shared_ptr<const formats::DlsCollection>> collections;
	std::array<Channel, channel_count> channels;
	std::vector<Voice> voices;
	float sample_rate;

	void set_instrument(Channel& channel, uint32_t patch);
	void shape(Voice& voice, std::span<const formats::DlsConnection> connections, uint8_t velocity) const;
	// returns whether it goes on
	bool render_block(Voice& voice, std::span<float> samples) const;
};
} // namespace music
