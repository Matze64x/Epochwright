#pragma once

#include <cstddef>
#include <cstdint>

namespace net
{
// Tells how fast a client runs the ticks of the host. They arrive unevenly, so it stays a little behind: as little as possible, but far enough
// that the next one is usually there in time.
class Pacer
{
public:
	explicit Pacer(float seconds_per_tick) : seconds_per_tick(seconds_per_tick) {}

	// How many seconds of the game pass in this frame; while it is starved, no ticks should be run either. Gets those of the real time, those since the last tick (from 0 to seconds_per_tick), how
	// many ticks have arrived but haven't been run, and how many times as fast as usual the game is.
	float advance(float seconds, float tick_seconds, std::size_t waiting_ticks, uint32_t speed);
	// the next tick was needed and hasn't arrived; there is a longer way behind from now on
	void starve();
	bool is_starved() const { return starved; }
	uint32_t get_gap_count() const { return gap_count; }
	float get_longest_gap() const { return longest_gap; }
	// how much should at least be left when a tick arrives, in seconds of the real time
	float get_reserve() const { return reserve; }

private:
	float seconds_per_tick;
	float reserve = 0.03f;
	bool starved = false;
	uint32_t gap_count = 0;
	float gap_seconds = 0.0f;
	float longest_gap = 0.0f;
	// the least that was left during the last while
	float lowest = 1000.0f;
	float window_seconds = 0.0f;
	float rate = 1.0f;
};
} // namespace net
