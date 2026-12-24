#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// What objects look like, from db/dbgraphics.dat (see docs/formats/dat.md). Paths are as stored: relative to the archive,
// with backslashes and without an extension. They are empty if there is none.
struct GraphicsEntry
{
	struct Look
	{
		std::string model_path;
		std::string texture_path;
	};

	static constexpr std::size_t alternative_look_count = 14;

	// what the frames of its models show
	struct Animation
	{
		// both are part of it
		uint32_t first_frame = 0;
		uint32_t last_frame = 0;
		// 0 if there is no such animation
		float seconds_per_frame = 0.0f;
		// until it starts again, at most
		float pause_seconds = 0.0f;
		// when something happens, such as a blow that hits
		uint32_t action_frame = 0;
		// SoundEntry::number
		std::optional<uint32_t> sound;
	};
	enum class Action : uint8_t
	{
		Attack,
		Walk,
		Idle,
		OtherIdle,
		Death,
		// those of citizens
		Hunt,
		Mine,
		Forage,
		Farm,
		Chop,
		Build,
		Carry
	};
	static constexpr std::size_t action_count = 12;

	std::string name;
	// not what ObjectEntry::graphics_index refers to, which is the position in the table; unused entries share the number 0
	uint32_t id;
	Look look;
	// while the object does something else, such as a citizen that carries wood
	std::array<Look, alternative_look_count> alternative_looks;
	std::string shadow_texture_path;
	// SoundEntry::number of its attack
	std::optional<uint32_t> attack_sound;
	// some have only a sound for it, without an animation
	std::optional<uint32_t> walking_sound;
	// by Action
	std::array<Animation, action_count> animations;
	// the model looks against its second axis instead of along it, only in the second game
	bool is_turned = false;
};

std::vector<GraphicsEntry> read_graphics_table(std::span<const std::byte> data);
} // namespace formats
