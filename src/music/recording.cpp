#include "music/recording.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#ifdef _MSC_VER
	#pragma warning(push, 0)
#endif
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include <dr_mp3.h>
#ifdef _MSC_VER
	#pragma warning(pop)
#endif

namespace music
{
struct Recording::Decoder
{
	drmp3 state;
	// for files with a single channel
	std::vector<float> single_channel;
};

Recording::Recording(std::vector<std::byte> new_file, int sample_rate) : file(std::move(new_file)), decoder(std::make_unique<Decoder>())
{
	if (!drmp3_init_memory(&decoder->state, file.data(), file.size(), nullptr)) throw std::runtime_error("The recording is not a valid MP3 file");
	if (decoder->state.sampleRate == drmp3_uint32(sample_rate) && decoder->state.channels <= 2) return;
	drmp3_uninit(&decoder->state);
	throw std::runtime_error("The recording has an unsupported format");
}

Recording::~Recording()
{
	drmp3_uninit(&decoder->state);
}

void Recording::render(std::span<float> samples)
{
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
