#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <utility>

#include <glm/glm.hpp>

#include "app/game_data.hpp"
#include "formats/scenario.hpp"
#include "render/renderer.hpp"

namespace app
{
render::TerrainAsset load_terrain(const GameData& data, formats::TerrainMap map);

// where the scenario puts its model
glm::mat4 get_transform(const formats::MapObject& object, const formats::TerrainMap& map);

glm::vec3 get_player_color(const GameData& data, uint32_t player);

// Loads the models of the game's objects when they are first needed.
class ModelLibrary
{
public:
	// removes all models that the renderer had
	ModelLibrary(const GameData& data, render::Renderer& renderer);

	// By the position in the object table and what MapObject::look_index means. Buildings and citizens look differently in each
	// epoch if one is given. None for what can't be seen.
	std::optional<uint32_t> find(uint32_t object, uint32_t look_index, std::optional<uint32_t> epoch = std::nullopt);
	// the entry that find() uses, null if there is none
	const formats::GraphicsEntry* find_graphics(uint32_t object, std::optional<uint32_t> epoch = std::nullopt);

private:
	const GameData& data;
	render::Renderer& renderer;
	// by graphics entry and look
	std::map<std::pair<uint32_t, uint32_t>, std::optional<uint32_t>> models;
	// by object and epoch, the graphics entry
	std::map<std::pair<uint32_t, uint32_t>, uint32_t> entries_in_epochs;

	std::optional<uint32_t> get_entry(uint32_t object, std::optional<uint32_t> epoch);
	uint32_t find_entry(uint32_t object, uint32_t epoch) const;
	std::optional<uint32_t> load(uint32_t entry, uint32_t look_index);
};
} // namespace app
