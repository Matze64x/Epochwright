#pragma once

#include "sim/fixed.hpp"

namespace sim
{
// A step of the given length on the way from one direction to the other. For small steps, that is an angle in radians.
inline Vec2 turn(Vec2 facing, Vec2 target, Fixed step)
{
	const Vec2 difference = target - facing;
	const Fixed distance = get_length(difference);
	if (distance <= step) return target;
	// the straight way to a direction behind it leads through the middle, so it turns sideways first
	if (dot(facing, target) < Fixed()) return normalize(facing + (cross(facing, target) < Fixed() ? -get_left(facing) : get_left(facing)) * step);
	return normalize(facing + normalize(difference) * step);
}
} // namespace sim
