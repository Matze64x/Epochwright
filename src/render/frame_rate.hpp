#pragma once

namespace render
{
enum class FrameRate
{
	// in step with the display, which each frame waits for
	VSync,
	// as many as the display shows, but not in step with it
	Display,
	// nearly
	Unlimited
};
} // namespace render
