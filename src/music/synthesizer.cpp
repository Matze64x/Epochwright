#include "music/synthesizer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace music
{
namespace
{
constexpr uint32_t drum_flag = 0x80000000;
// nobody hears what is quieter
constexpr float silence_decibels = 96.0f;
// the numbers of the format
enum Source : uint16_t
{
	NoSource = 0,
	SwingSource = 1,
	VelocitySource = 2,
	KeySource = 3
};
enum Destination : uint16_t
{
	GainDestination = 0x1,
	PitchDestination = 0x3,
	PanDestination = 0x4,
	SwingFrequencyDestination = 0x104,
	SwingDelayDestination = 0x105,
	AttackDestination = 0x206,
	DecayDestination = 0x207,
	ReleaseDestination = 0x209,
	SustainDestination = 0x20a
};
constexpr float scale_unit = 65536.0f;

float to_gain(float decibels)
{
	return std::pow(10.0f, decibels / 20.0f);
}

// controllers and velocities are squared
float to_loudness(float value)
{
	return value * value / (127.0f * 127.0f);
}
} // namespace

Synthesizer::Synthesizer(std::vector<std::shared_ptr<const formats::DlsCollection>> collections, std::span<const formats::MusicInstrument> instruments, int sample_rate) : collections(std::move(collections)), sample_rate(float(sample_rate))
{
	for (const formats::MusicInstrument& instrument : instruments)
	{
		if (instrument.channel >= channels.size()) continue;
		Channel& channel = channels[instrument.channel];
		channel.volume = float(instrument.volume);
		channel.pan = float(instrument.pan);
		channel.transpose = instrument.transpose;
		channel.is_drum = (instrument.patch & drum_flag) != 0;
		set_instrument(channel, instrument.patch);
	}
}

void Synthesizer::set_instrument(Channel& channel, uint32_t patch)
{
	const auto find = [&](uint32_t wanted)
	{
		for (const std::shared_ptr<const formats::DlsCollection>& collection : collections)
		{
			const auto instrument = std::ranges::find(collection->instruments, wanted, &formats::DlsInstrument::patch);
			if (instrument == collection->instruments.end()) continue;
			channel.collection = collection.get();
			channel.instrument = &*instrument;
			return true;
		}
		return false;
	};
	// variations of the usual instruments are in other banks
	if (!find(patch)) find(patch & (drum_flag | 0x7f));
}

void Synthesizer::set_volume(uint32_t channel, float value)
{
	if (channel < channels.size()) channels[channel].volume = value;
}

void Synthesizer::set_pan(uint32_t channel, float value)
{
	if (channel < channels.size()) channels[channel].pan = value;
}

void Synthesizer::start_note(uint32_t channel_index, int key, uint8_t velocity)
{
	if (channel_index >= channels.size() || velocity == 0) return;
	const Channel& channel = channels[channel_index];
	if (!channel.instrument) return;
	key += channel.transpose;
	if (key < 0 || key > 127) return;
	const auto region = std::ranges::find_if(channel.instrument->regions, [&](const formats::DlsRegion& r) { return key >= r.first_key && key <= r.last_key && velocity >= r.first_velocity && velocity <= r.last_velocity; });
	if (region == channel.instrument->regions.end()) return;
	// the same key again, or something that excludes it
	for (Voice& voice : voices)
	{
		if (voice.channel != channel_index) continue;
		if (voice.key == key || (region->key_group != 0 && voice.key_group == region->key_group)) voice.is_released = true;
	}
	if (voices.size() >= max_voice_count)
	{
		// the quietest one makes room
		voices.erase(std::ranges::max_element(voices, {}, [](const Voice& voice) { return voice.is_attacking ? 0.0f : voice.attenuation; }));
	}
	const formats::DlsWave& wave = channel.collection->waves[region->wave];
	const formats::DlsSampleSettings settings = region->settings.value_or(wave.settings.value_or(formats::DlsSampleSettings{}));
	if (wave.samples.empty()) return;
	Voice voice{.channel = channel_index, .key = key, .key_group = region->key_group, .wave = &wave, .loop = settings.loop, .speed = 0.0, .gain = to_gain(settings.gain) * to_loudness(float(velocity)), .envelope = {}};
	const double cents = double(key - settings.unity_key) * 100.0 + double(settings.fine_tune);
	voice.speed = std::exp2(cents / 1200.0) * double(wave.sample_rate) / double(sample_rate);
	shape(voice, region->connections.empty() ? channel.instrument->connections : region->connections, velocity);
	voices.push_back(voice);
}

void Synthesizer::stop_note(uint32_t channel, int key)
{
	if (channel >= channels.size()) return;
	key += channels[channel].transpose;
	for (Voice& voice : voices)
	{
		if (voice.channel == channel && voice.key == key) voice.is_released = true;
	}
}

void Synthesizer::shape(Voice& voice, std::span<const formats::DlsConnection> connections, uint8_t velocity) const
{
	// times are logarithmic; without a value, there is none
	std::optional<float> attack;
	std::optional<float> decay;
	std::optional<float> release;
	float sustain = 1.0f;
	float swing_frequency = 5.0f;
	const auto add = [](std::optional<float>& time, float cents) { time = time.value_or(0.0f) + cents; };
	for (const formats::DlsConnection& connection : connections)
	{
		// controllers aren't used
		if (connection.control != 0) continue;
		const float scale = float(connection.scale) / scale_unit;
		if (connection.source == SwingSource)
		{
			if (connection.destination == PitchDestination) voice.swing_cents = scale;
			// tenths of a decibel
			if (connection.destination == GainDestination) voice.swing_decibels = scale / 10.0f;
			continue;
		}
		float amount = 0.0f;
		if (connection.source == NoSource) amount = scale;
		else if (connection.source == VelocitySource) amount = scale * float(velocity) / 127.0f;
		else if (connection.source == KeySource) amount = scale * float(voice.key) / 127.0f;
		else continue;
		switch (connection.destination)
		{
		case AttackDestination: add(attack, amount); break;
		case DecayDestination: add(decay, amount); break;
		case ReleaseDestination: add(release, amount); break;
		// tenths of a percent
		case SustainDestination: sustain = std::clamp(amount / 1000.0f, 0.0f, 1.0f); break;
		case SwingFrequencyDestination: swing_frequency = 440.0f * std::exp2((amount - 6900.0f) / 1200.0f); break;
		case SwingDelayDestination: voice.swing_delay = std::min(std::exp2(amount / 1200.0f), 20.0f); break;
		case PanDestination: voice.pan = std::clamp(amount / 500.0f, -1.0f, 1.0f); break;
		default: break;
		}
	}
	// a few milliseconds at least, or it would click
	const auto to_seconds = [](const std::optional<float>& cents, float shortest) { return cents ? std::clamp(std::exp2(*cents / 1200.0f), shortest, 40.0f) : shortest; };
	voice.envelope.attack_step = 1.0f / (to_seconds(attack, 0.002f) * sample_rate);
	voice.envelope.decay_step = silence_decibels / (to_seconds(decay, 0.002f) * sample_rate);
	voice.envelope.release_step = silence_decibels / (to_seconds(release, 0.02f) * sample_rate);
	voice.envelope.sustain_attenuation = silence_decibels * (1.0f - sustain);
	voice.swing_step = 2.0f * std::numbers::pi_v<float> * std::clamp(swing_frequency, 0.01f, 30.0f) / sample_rate;
}

void Synthesizer::render(std::span<float> samples)
{
	std::erase_if(voices, [&](Voice& voice)
	{
		for (std::size_t first = 0; first < samples.size(); first += 2 * block_size)
		{
			if (!render_block(voice, samples.subspan(first, std::min(2 * block_size, samples.size() - first)))) return true;
		}
		return false;
	});
}

bool Synthesizer::render_block(Voice& voice, std::span<float> samples) const
{
	const float count = float(samples.size() / 2);
	const float old_gain = voice.is_attacking ? voice.level : to_gain(-voice.attenuation);
	if (voice.is_released)
	{
		// from where it is
		if (voice.is_attacking) voice.attenuation = -20.0f * std::log10(std::max(voice.level, 0.00002f));
		voice.is_attacking = false;
		voice.attenuation += voice.envelope.release_step * count;
	}
	else if (voice.is_attacking)
	{
		voice.level += voice.envelope.attack_step * count;
		if (voice.level >= 1.0f)
		{
			voice.level = 1.0f;
			voice.is_attacking = false;
		}
	}
	else voice.attenuation = std::min(voice.attenuation + voice.envelope.decay_step * count, voice.envelope.sustain_attenuation);
	const float new_gain = voice.is_attacking ? voice.level : to_gain(-voice.attenuation);
	const bool goes_on = voice.is_attacking || voice.attenuation < silence_decibels;

	double speed = voice.speed;
	float gain = voice.gain;
	if (voice.swing_delay > 0.0f) voice.swing_delay -= count / sample_rate;
	else if (voice.swing_cents != 0.0f || voice.swing_decibels != 0.0f)
	{
		const float swing = std::sin(voice.swing_position);
		voice.swing_position = std::fmod(voice.swing_position + voice.swing_step * count, 2.0f * std::numbers::pi_v<float>);
		speed *= std::exp2(double(swing * voice.swing_cents) / 1200.0);
		gain *= to_gain(swing * voice.swing_decibels);
	}
	const Channel& channel = channels[voice.channel];
	gain *= to_loudness(channel.volume);
	const float pan = std::clamp((channel.pan - 64.0f) / 63.0f + voice.pan, -1.0f, 1.0f);
	const float angle = (pan + 1.0f) * std::numbers::pi_v<float> / 4.0f;
	const float left = gain * std::cos(angle) / 32768.0f;
	const float right = gain * std::sin(angle) / 32768.0f;

	const std::vector<int16_t>& wave = voice.wave->samples;
	const std::size_t loop_end = voice.loop ? std::size_t(voice.loop->start) + voice.loop->length : 0;
	// the sample at an index that may be before the start, or behind the end or that of the loop
	const auto get_sample = [&](std::ptrdiff_t index) -> float
	{
		if (index < 0) return 0.0f;
		std::size_t i = std::size_t(index);
		if (voice.loop && i >= loop_end) i = voice.loop->start + (i - loop_end) % voice.loop->length;
		return i < wave.size() ? float(wave[i]) : 0.0f;
	};
	float envelope = old_gain;
	const float envelope_step = (new_gain - old_gain) / count;
	for (std::size_t i = 0; i + 1 < samples.size(); i += 2)
	{
		if (voice.loop && voice.position >= double(loop_end)) voice.position = double(voice.loop->start) + std::fmod(voice.position - double(loop_end), double(voice.loop->length));
		else if (voice.position >= double(wave.size())) return false;
		const std::ptrdiff_t index = std::ptrdiff_t(voice.position);
		const float part = float(voice.position - double(index));
		// a smooth curve through four samples
		const float a = get_sample(index - 1);
		const float b = get_sample(index);
		const float c = get_sample(index + 1);
		const float d = get_sample(index + 2);
		const float sample = b + 0.5f * part * (c - a + part * (2.0f * a - 5.0f * b + 4.0f * c - d + part * (3.0f * (b - c) + d - a)));
		samples[i] += sample * envelope * left;
		samples[i + 1] += sample * envelope * right;
		envelope += envelope_step;
		voice.position += speed;
	}
	return goes_on;
}
} // namespace music
