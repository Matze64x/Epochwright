#include "net/pacer.hpp"

#include <algorithm>

namespace net
{
namespace
{
constexpr float min_reserve = 0.02f;
constexpr float max_reserve = 0.4f;
constexpr float window_length = 0.5f;
// it takes this long to forget most of a disturbance
constexpr float forgetting_seconds = 40.0f;
// Nobody sees changes that are this small.
constexpr float min_rate = 0.96f;
constexpr float max_usual_rate = 1.1f;
// further behind, it hurries
constexpr float max_surplus = 0.6f;
} // namespace

float Pacer::advance(float seconds, float tick_seconds, std::size_t waiting_ticks, uint32_t speed)
{
	// how long what is there lasts
	const float left = (float(waiting_ticks) * seconds_per_tick + seconds_per_tick - tick_seconds) / float(speed);
	if (starved)
	{
		gap_seconds += seconds;
		longest_gap = std::max(longest_gap, gap_seconds);
		if (left < reserve + seconds_per_tick / float(speed)) return 0.0f;
		starved = false;
		lowest = left;
		window_seconds = 0.0f;
		rate = 1.0f;
	}
	reserve += (min_reserve - reserve) * std::min(seconds / forgetting_seconds, 1.0f);
	lowest = std::min(lowest, left);
	window_seconds += seconds;
	if (window_seconds >= window_length)
	{
		const float surplus = lowest - reserve;
		// a second or two until it is where it should be
		rate = std::clamp(1.0f + surplus * 0.5f, min_rate, max_usual_rate);
		if (surplus > max_surplus) rate = 1.0f + 2.0f * surplus;
		lowest = left;
		window_seconds = 0.0f;
	}
	return seconds * float(speed) * rate;
}

void Pacer::starve()
{
	if (starved) return;
	starved = true;
	gap_count++;
	gap_seconds = 0.0f;
	reserve = std::min(reserve * 1.5f + 0.02f, max_reserve);
}
} // namespace net
