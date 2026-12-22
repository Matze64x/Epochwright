#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "render/model_renderer.hpp"
#include "render/terrain_renderer.hpp"

namespace app
{
struct LoadedMap
{
	// of the scenario's file
	std::string name;
	render::TerrainAsset terrain;
	// everything that stands on it
	render::ModelScene objects;
};

// Finds a scenario in the game's campaigns by a part of its name and loads it. Throws a std::runtime_error if there
// is none.
LoadedMap load_map(const std::filesystem::path& game_directory, std::string_view name);
} // namespace app
