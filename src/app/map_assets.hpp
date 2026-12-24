#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>

#include <glm/glm.hpp>

#include "app/game_data.hpp"
#include "formats/scenario.hpp"
#include "render/renderer.hpp"

namespace app
{
// The wheat on a farm, which has no model: rows of it on a field from -0.5 to 0.5. None if its texture is missing.
std::optional<render::ModelAsset> make_crops(const GameData& data);
render::TerrainAsset load_terrain(const GameData& data, formats::TerrainMap map);

// where the scenario puts its model
glm::mat4 get_transform(const formats::MapObject& object, const formats::TerrainMap& map);

// colors by player, in GameData::colors
glm::vec3 get_player_color(const GameData& data, std::span<const uint32_t> colors, uint32_t player);

// Loads the models of the game's objects when they are first needed.
// how the gates of the second game open, as they are in one piece
constexpr formats::GraphicsEntry::Action gate_action = formats::GraphicsEntry::Action::Build;

class ModelLibrary
{
public:
	// removes all models that the renderer had
	ModelLibrary(const GameData& data, render::Renderer& renderer);

	// By the position in the object table and what MapObject::look_index means. Some look differently in an epoch, if one is
	// given. None for what can't be seen.
	// in the second game, the look is the region of its player
	std::optional<uint32_t> find(uint32_t object, uint32_t look_index, std::optional<uint32_t> epoch = std::nullopt);
	// one that no object of the game refers to; loaded each time
	std::optional<uint32_t> load(const formats::GraphicsEntry::Look& look);
	// the entry that find() uses, null if there is none
	// In the second game, the animations are only known once the model was needed.
	const formats::GraphicsEntry* find_graphics(uint32_t object, std::optional<uint32_t> epoch = std::nullopt) const;

private:
	const GameData& data;
	render::Renderer& renderer;
	// by graphics entry and look
	std::map<std::pair<uint32_t, uint32_t>, std::optional<uint32_t>> models;
	// only for the second game, by graphics entry, with the animations of the models
	std::map<uint32_t, formats::GraphicsEntry> second_graphics;

	std::optional<uint32_t> get_entry(uint32_t object, std::optional<uint32_t> epoch) const;
	std::optional<uint32_t> load(uint32_t entry, uint32_t look_index);
	std::optional<uint32_t> load_second(uint32_t entry, uint32_t region);
};
} // namespace app
