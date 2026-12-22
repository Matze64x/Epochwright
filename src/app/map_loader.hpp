#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "render/model_renderer.hpp"
#include "render/terrain_renderer.hpp"
#include "sim/world.hpp"

namespace app
{
struct LoadedMap
{
	// of the scenario's file
	std::string name;
	render::TerrainAsset terrain;
	std::vector<render::ModelAsset> models;
	// what stands on the map, in the same order as the entities of the setup
	struct Object
	{
		// none for what can't be seen
		std::optional<uint32_t> model_index;
		glm::mat4 transform{1.0f};
		std::string name;
	};
	std::vector<Object> objects;
	sim::Setup setup;
};

// of the things a player owns
glm::vec3 get_player_color(uint32_t player);

// Finds a scenario in the game's campaigns by a part of its name and loads it. Throws a std::runtime_error if there
// is none.
LoadedMap load_map(const std::filesystem::path& game_directory, std::string_view name);
} // namespace app
