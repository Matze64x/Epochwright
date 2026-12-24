#pragma once

#include <optional>
#include <vector>

#include "app/second_game.hpp"
#include "formats/second_map.hpp"
#include "render/renderer.hpp"

namespace app
{
struct SecondTerrain
{
	// The renderer needs a square, of which the map is a part.
	render::TerrainAsset ground;
	// that of the cliffs, already where it belongs; none if there are no cliffs
	std::optional<render::ModelAsset> rock;
	// Of wood, stone, and steel: what is repeated along a bridge, and what is at both ends. They run along the second axis.
	struct Bridge
	{
		render::ModelAsset middle;
		render::ModelAsset end;
	};
	std::vector<Bridge> bridges{};
};

// how the ground of a map of Empire Earth II looks
SecondTerrain make_second_terrain(const SecondGameModels& game, const formats::SecondMap& map);
// per cell of the map, whether it is a mountain or cliff, where nobody can go
std::vector<bool> find_blocked_cells(const SecondGameModels& game, const formats::SecondMap& map);
} // namespace app
