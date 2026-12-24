#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "formats/cem.hpp"
#include "formats/nif.hpp"

namespace app
{
// what a model of the second game does in one of its states
struct NifState
{
	std::string name;
	formats::NifAnimation animation;
	// names of nodes that can't be seen meanwhile, such as tools that aren't needed
	std::vector<std::string> hidden_nodes;
};

// Models of the second game move by their bones. They are turned into what the renderer draws: a pose for each point in time.
struct ConvertedNif
{
	struct State
	{
		std::string name;
		uint32_t first_frame;
		uint32_t frame_count;
	};

	// CemMaterial::texture_index refers to the texture names
	formats::CemModel model;
	std::vector<std::string> textures;
	// as many as were given; without any, the model has a single frame
	std::vector<State> states;
};

constexpr float converted_frames_per_second = 15.0f;

// only the finest level of detail, without what is hidden
ConvertedNif convert_nif(const formats::NifModel& nif, std::span<const NifState> states);
} // namespace app
