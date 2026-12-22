#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace music
{
// An MP3 file that is decoded while it plays, over and over.
class Recording
{
public:
	// throws a std::runtime_error if it can't be played with this sample rate
	Recording(std::vector<std::byte> file, int sample_rate);
	~Recording();
	Recording(const Recording&) = delete;
	Recording& operator=(const Recording&) = delete;

	// fills it with samples that alternate between left and right, from -1 to 1
	void render(std::span<float> samples);

private:
	struct Decoder;

	std::vector<std::byte> file;
	std::unique_ptr<Decoder> decoder;
};
} // namespace music
