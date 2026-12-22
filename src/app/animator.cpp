#include "app/animator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace app
{
namespace
{
using Animation = formats::GraphicsEntry::Animation;

constexpr float sway_seconds = 3.5f;

const Animation& get(const formats::GraphicsEntry& graphics, Animator::Action action)
{
	return graphics.animations[std::size_t(action)];
}

float get_seconds(const Animation& animation)
{
	return float(animation.last_frame - animation.first_frame) * animation.seconds_per_frame;
}

// the position counts from the first frame and stops at the last one
void show(const Animation& animation, float position, render::ModelInstance& instance)
{
	const float count = float(animation.last_frame - animation.first_frame);
	const float limited = std::clamp(position, 0.0f, count);
	const uint32_t index = uint32_t(limited);
	instance.frame = animation.first_frame + index;
	instance.next_frame = std::min(instance.frame + 1, animation.last_frame);
	instance.frame_blend = limited - float(index);
}

// the same for the same numbers, but otherwise anything from 0 to 1
float get_random(std::size_t entity, uint32_t cycle)
{
	uint32_t value = uint32_t(entity) * 2654435761u ^ (cycle + 1) * 2246822519u;
	value = (value ^ value >> 15) * 3266489917u;
	return float((value ^ value >> 13) & 0xffff) / 65535.0f;
}
} // namespace

void Animator::animate(std::size_t entity, const formats::GraphicsEntry& graphics, Action action, float seconds, render::ModelInstance& instance)
{
	if (entity >= states.size()) states.resize(entity + 1);
	State& state = states[entity];
	const bool is_idle = action == Action::Idle;
	if (state.action != action)
	{
		state = {.action = action};
		// those that stop together shouldn't move in step
		if (is_idle) state.seconds = -get_random(entity, 0) * get(graphics, action).pause_seconds;
	}
	state.seconds += seconds;
	const Animation* animation = &get(graphics, is_idle && state.cycle % 2 == 1 ? Action::OtherIdle : action);
	if (is_idle && animation->seconds_per_frame == 0.0f) animation = &get(graphics, action);
	if (animation->seconds_per_frame == 0.0f) return;
	if (action == Action::Walk || action == Action::Carry)
	{
		// its last frame leads back to the first one
		const uint32_t count = animation->last_frame - animation->first_frame + 1;
		const float position = std::fmod(state.seconds / animation->seconds_per_frame + get_random(entity, 0) * float(count), float(count));
		const uint32_t index = std::min(uint32_t(position), count - 1);
		instance.frame = animation->first_frame + index;
		instance.next_frame = animation->first_frame + (index + 1) % count;
		instance.frame_blend = position - float(index);
		return;
	}
	show(*animation, state.seconds / animation->seconds_per_frame, instance);
	const float length = get_seconds(*animation);
	// back to how it started
	if (state.seconds > length)
	{
		const float part = std::min((state.seconds - length) / animation->seconds_per_frame, 1.0f);
		instance.frame = animation->last_frame;
		instance.next_frame = animation->first_frame;
		instance.frame_blend = part;
	}
	if (state.seconds < length + animation->seconds_per_frame + get_random(entity, state.cycle) * animation->pause_seconds) return;
	state.seconds = 0.0f;
	state.cycle++;
}

void Animator::animate_attack(const formats::GraphicsEntry& graphics, const AttackTimes& times, render::ModelInstance& instance)
{
	const Animation& animation = get(graphics, Action::Attack);
	if (animation.seconds_per_frame == 0.0f) return;
	const float action = float(animation.action_frame - animation.first_frame);
	const float after = float(animation.last_frame - animation.action_frame);
	// faster if it wouldn't fit between two blows
	const float speed = std::max(get_seconds(animation) / std::max(times.seconds_until + times.seconds_since, 0.05f), 1.0f) / animation.seconds_per_frame;
	const float since = times.seconds_since * speed;
	const float until = times.seconds_until * speed;
	if (since <= after) show(animation, action + since, instance);
	else show(animation, action - until, instance);
}

bool Animator::is_ending_attack(const formats::GraphicsEntry& graphics, const AttackTimes& times)
{
	const Animation& animation = get(graphics, Action::Attack);
	return times.seconds_until > 0.0f && times.seconds_since < float(animation.last_frame - animation.action_frame) * animation.seconds_per_frame;
}

void Animator::animate_death(const formats::GraphicsEntry& graphics, float age, render::ModelInstance& instance)
{
	const Animation& animation = get(graphics, Action::Death);
	if (animation.seconds_per_frame > 0.0f) show(animation, age / animation.seconds_per_frame, instance);
}

void Animator::sway(std::size_t entity, float seconds, render::ModelInstance& instance)
{
	const float period = sway_seconds * (0.8f + 0.4f * get_random(entity, 0));
	instance.frame = 0;
	instance.next_frame = 1;
	instance.frame_blend = 0.5f - 0.5f * std::cos((seconds / period + get_random(entity, 1)) * 2.0f * std::numbers::pi_v<float>);
}
} // namespace app
