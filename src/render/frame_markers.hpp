#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "vkte/engine.hpp"

namespace render
{
// what a frame is made of, in this order
enum class FrameStep : uint32_t
{
	Shadows,
	OutlineMask,
	Models,
	Terrain,
	Submerged,
	Particles,
	Interface,
	End
};
inline constexpr std::size_t frame_step_count = 8;

// The GPU notes how far it has got in a buffer that can still be read after the driver has given up on it. Only some GPUs can do that.
class FrameMarkers
{
public:
	void construct(vkte::Engine& engine);
	void destruct(vkte::Engine& engine);
	// when the GPU doesn't use the frame's notes anymore
	void begin_frame(vkte::Engine& engine);
	// at the start of a step, which ends the one before
	void mark(vkte::Engine& engine, vk::CommandBuffer cb, FrameStep step);
	// for each frame that the GPU may have worked on, with a line for each; empty if it can't note anything
	std::string describe(vkte::Engine& engine) const;

private:
	// whether each step has been started, and then whether it has been finished
	using Notes = std::array<uint32_t, 2 * frame_step_count>;

	vkte::ResourceHandle buffer;
	// whose notes are the newest ones
	uint32_t newest_frame = 0;
	std::optional<FrameStep> current;
	bool has_notes = false;
};
} // namespace render
