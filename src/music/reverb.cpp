#include "music/reverb.hpp"

#include <algorithm>
#include <cmath>

namespace music
{
namespace
{
// without common divisors, so that the echoes don't pile up
constexpr std::array<float, 8> delays_ms{29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 61.9f, 71.3f, 79.9f};
} // namespace

Reverb::Reverb(const ReverbSettings& settings, int sample_rate) : gain(std::pow(10.0f, settings.level / 20.0f))
{
	const float seconds = std::max(settings.seconds, 0.1f);
	const float ratio = std::clamp(settings.high_frequency_ratio, 0.05f, 0.99f);
	for (std::size_t i = 0; i < line_count; i++)
	{
		const float delay = delays_ms[i] / 1000.0f;
		lines[i].samples.resize(std::size_t(delay * float(sample_rate)));
		// what is left after one round, of low and of the highest frequencies
		const float low = std::pow(10.0f, -3.0f * delay / seconds);
		const float high = std::pow(10.0f, -3.0f * delay / (seconds * ratio));
		lines[i].feedback = low;
		// a filter that lets this much of the highest ones through
		lines[i].damping = (1.0f - high / low) / (1.0f + high / low);
	}
}

void Reverb::process(std::span<float> samples)
{
	for (std::size_t i = 0; i + 1 < samples.size(); i += 2)
	{
		std::array<float, line_count> outputs;
		float sum = 0.0f;
		for (std::size_t j = 0; j < line_count; j++)
		{
			Line& line = lines[j];
			line.smoothed = line.samples[line.position] * (1.0f - line.damping) + line.smoothed * line.damping;
			outputs[j] = line.smoothed * line.feedback;
			sum += outputs[j];
		}
		// every line gets a mix of all others, which keeps the energy
		const float mixed = sum * 2.0f / float(line_count);
		float left = 0.0f;
		float right = 0.0f;
		for (std::size_t j = 0; j < line_count; j++)
		{
			Line& line = lines[j];
			line.samples[line.position] = samples[i + j % 2] * 0.5f + outputs[j] - mixed;
			line.position = line.position + 1 == line.samples.size() ? 0 : line.position + 1;
			(j % 2 == 0 ? left : right) += j % 4 < 2 ? outputs[j] : -outputs[j];
		}
		samples[i] += left * gain;
		samples[i + 1] += right * gain;
	}
}
} // namespace music
