#pragma once

#include <cstdint>

#include "sim/fixed.hpp"

namespace sim
{
// FNV-1a over the bytes of the values, from the lowest one, so that it is the same on all machines
class Hash
{
public:
	void add(uint64_t value)
	{
		for (int i = 0; i < 8; i++)
		{
			state = (state ^ (value & 0xff)) * 0x100000001b3;
			value >>= 8;
		}
	}
	void add(Fixed value) { add(uint64_t(value.get_raw())); }
	void add(Vec2 value)
	{
		add(value.x);
		add(value.y);
	}
	uint64_t get() const { return state; }

private:
	uint64_t state = 0xcbf29ce484222325;
};
} // namespace sim
