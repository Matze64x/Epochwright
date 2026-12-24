#include "music/recording.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <stdexcept>
#include <utility>

#ifdef _MSC_VER
	#pragma warning(push, 0)
#endif
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include <dr_mp3.h>
#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include <stb_vorbis.c>
#ifdef _MSC_VER
	#pragma warning(pop)
#endif

namespace music
{
struct Recording::Decoder
{
	drmp3 state;
	// used instead of the other one, if there is one
	std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> vorbis{nullptr, &stb_vorbis_close};
	// for files with a single channel
	std::vector<float> single_channel;
	// only for files with another sample rate: how many of their frames are in one of the output, and where the output is
	// between the last two
	double step = 1.0;
	double position = 2.0;
	std::array<float, 2> previous{};
	std::array<float, 2> next{};
	std::vector<float> chunk;
	std::size_t chunk_position = 0;
};

Recording::Recording(std::vector<std::byte> new_file, int sample_rate) : file(std::move(new_file)), decoder(std::make_unique<Decoder>())
{
	constexpr std::array<std::byte, 4> vorbis_start{std::byte('O'), std::byte('g'), std::byte('g'), std::byte('S')};
	if (file.size() <= INT_MAX && std::ranges::starts_with(file, vorbis_start))
	{
		int error = 0;
		decoder->vorbis.reset(stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(file.data()), int(file.size()), &error, nullptr));
		if (!decoder->vorbis) throw std::runtime_error("The recording is not a valid OGG Vorbis file");
		const stb_vorbis_info info = stb_vorbis_get_info(decoder->vorbis.get());
		if (info.sample_rate == 0 || info.channels < 1 || info.channels > 2) throw std::runtime_error("The recording has an unsupported format");
		decoder->step = double(info.sample_rate) / double(sample_rate);
		return;
	}
	if (!drmp3_init_memory(&decoder->state, file.data(), file.size(), nullptr)) throw std::runtime_error("The recording is not a valid MP3 file");
	decoder->step = double(decoder->state.sampleRate) / double(sample_rate);
	if (decoder->state.sampleRate > 0 && decoder->state.channels <= 2) return;
	drmp3_uninit(&decoder->state);
	throw std::runtime_error("The recording has an unsupported format");
}

Recording::~Recording()
{
	if (!decoder->vorbis) drmp3_uninit(&decoder->state);
}

void Recording::render(std::span<float> samples)
{
	if (decoder->step == 1.0) return read(samples);
	constexpr std::size_t chunk_size = 4096;
	Decoder& state = *decoder;
	for (std::size_t i = 0; i + 1 < samples.size(); i += 2)
	{
		for (; state.position >= 1.0; state.position -= 1.0)
		{
			if (state.chunk_position == state.chunk.size())
			{
				state.chunk.resize(chunk_size);
				state.chunk_position = 0;
				read(state.chunk);
			}
			state.previous = state.next;
			for (float& value : state.next) value = state.chunk[state.chunk_position++];
		}
		for (std::size_t channel = 0; channel < 2; channel++) samples[i + channel] = std::lerp(state.previous[channel], state.next[channel], float(state.position));
		state.position += state.step;
	}
}

void Recording::read_vorbis(std::span<float> samples)
{
	constexpr int channel_count = 2;
	std::size_t done = 0;
	bool has_restarted = false;
	while (done + channel_count <= samples.size())
	{
		const std::span<float> rest = samples.subspan(done);
		const int count = stb_vorbis_get_samples_float_interleaved(decoder->vorbis.get(), channel_count, rest.data(), int(std::min<std::size_t>(rest.size(), INT_MAX)));
		done += std::size_t(std::max(count, 0)) * channel_count;
		if (count > 0)
		{
			has_restarted = false;
			continue;
		}
		// from the start again, unless there is nothing at all
		if (has_restarted || stb_vorbis_seek_start(decoder->vorbis.get()) == 0) break;
		has_restarted = true;
		is_repeated = true;
	}
	std::ranges::fill(samples.subspan(done), 0.0f);
}

void Recording::read(std::span<float> samples)
{
	if (decoder->vorbis) return read_vorbis(samples);
	const std::size_t frame_count = samples.size() / 2;
	const bool is_stereo = decoder->state.channels == 2;
	if (!is_stereo) decoder->single_channel.resize(frame_count);
	float* const target = is_stereo ? samples.data() : decoder->single_channel.data();
	std::size_t done = 0;
	bool has_restarted = false;
	while (done < frame_count)
	{
		const std::size_t count = std::size_t(drmp3_read_pcm_frames_f32(&decoder->state, frame_count - done, target + done * decoder->state.channels));
		done += count;
		if (count > 0) has_restarted = false;
		if (done == frame_count) break;
		// from the start again, unless there is nothing at all
		if (has_restarted || !drmp3_seek_to_pcm_frame(&decoder->state, 0)) break;
		has_restarted = true;
		is_repeated = true;
	}
	std::fill(target + done * decoder->state.channels, target + frame_count * decoder->state.channels, 0.0f);
	if (is_stereo) return;
	for (std::size_t i = 0; i < frame_count; i++) samples[2 * i] = samples[2 * i + 1] = target[i];
}

Samples decode_mp3(std::span<const std::byte> file)
{
	drmp3_config config{};
	drmp3_uint64 frame_count = 0;
	float* const values = drmp3_open_memory_and_read_pcm_frames_f32(file.data(), file.size(), &config, &frame_count, nullptr);
	if (!values) throw std::runtime_error("The recording is not a valid MP3 file");
	Samples samples{.sample_rate = int(config.sampleRate), .channel_count = int(config.channels), .values = std::vector<float>(values, values + frame_count * config.channels)};
	drmp3_free(values, nullptr);
	return samples;
}
} // namespace music
