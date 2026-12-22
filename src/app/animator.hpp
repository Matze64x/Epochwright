#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "formats/graphics_table.hpp"
#include "render/renderer.hpp"

namespace app
{
// Chooses the frames that units show, from the table of their animations.
class Animator
{
public:
	using Action = formats::GraphicsEntry::Action;

	// how long until it attacks again, and how long since the last time
	struct AttackTimes
	{
		float seconds_until;
		float seconds_since;
	};

	// Plays it as long as the entity keeps doing this. Walking takes the seconds of it that were walked at full speed instead.
	void animate(std::size_t entity, const formats::GraphicsEntry& graphics, Action action, float seconds, render::ModelInstance& instance);
	// the blow hits when the time is up
	static void animate_attack(const formats::GraphicsEntry& graphics, const AttackTimes& times, render::ModelInstance& instance);
	// whether the end of the last blow is still to be seen
	static bool is_ending_attack(const formats::GraphicsEntry& graphics, const AttackTimes& times);
	// once, and then stays as it is
	static void animate_death(const formats::GraphicsEntry& graphics, float age, render::ModelInstance& instance);
	// slowly back and forth between the first two frames, for plants
	static void sway(std::size_t entity, float seconds, render::ModelInstance& instance);

private:
	struct State
	{
		Action action = Action::Death;
		float seconds = 0.0f;
		// how often it was played
		uint32_t cycle = 0;
	};
	// by entity
	std::vector<State> states;
};
} // namespace app
