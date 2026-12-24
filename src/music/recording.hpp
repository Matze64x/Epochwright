#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace music
{
struct Samples
{
	int sample_rate = 0;
	int channel_count = 0;
	// of one channel after the other for every moment, from -1 to 1
	std::vector<float> values;
};
// all of an MP3 file; throws a std::runtime_error if it isn't one
Samples decode_mp3(std::span<const std::byte> file);

// An MP3 or OGG Vorbis file that is decoded while it plays, over and over.
class Recording
{
public:
	// brings it to this sample rate if it has another one; throws a std::runtime_error if it can't be played
	Recording(std::vector<std::byte> file, int sample_rate);
	~Recording();
	Recording(const Recording&) = delete;
	Recording& operator=(const Recording&) = delete;

	// fills it with samples that alternate between left and right, from -1 to 1
	void render(std::span<float> samples);
	// whether it started again since it was made
	bool has_ended() const { return is_repeated; }

private:
	struct Decoder;

	std::vector<std::byte> file;
	std::unique_ptr<Decoder> decoder;
	bool is_repeated = false;

	// as it is stored
	void read(std::span<float> samples);
	void read_vorbis(std::span<float> samples);
};
} // namespace music
