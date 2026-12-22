#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace music
{
struct ReverbSettings
{
	// of what is added, in decibels
	float level = -9.0f;
	// until it has faded by 60 decibels
	float seconds = 2.0f;
	// how much of that time high frequencies take
	float high_frequency_ratio = 0.3f;
};

// The echo of a hall: many delays that feed back into each other.
class Reverb
{
public:
	Reverb(const ReverbSettings& settings, int sample_rate);
	// adds it to samples that alternate between left and right
	void process(std::span<float> samples);

private:
	static constexpr std::size_t line_count = 8;
	struct Line
	{
		std::vector<float> samples;
		std::size_t position = 0;
		float feedback = 0.0f;
		// smooths what is fed back
		float damping = 0.0f;
		float smoothed = 0.0f;
	};
	std::array<Line, line_count> lines;
	float gain;
};
} // namespace music
