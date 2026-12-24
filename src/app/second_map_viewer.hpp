#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "app/rts_camera.hpp"
#include "app/second_game.hpp"
#include "app/ui.hpp"
#include "app/viewer.hpp"
#include "formats/second_map.hpp"

namespace app
{
// Shows the maps and scenarios of Empire Earth II as they are at the start.
class SecondMapViewer : public Viewer
{
public:
	// starts with the first map whose name contains this one
	SecondMapViewer(render::Renderer& renderer, const UiFonts& fonts, const SecondGameModels& game, const std::filesystem::path& game_directory, const std::string& map_name);

	// in cells
	void look_at(glm::vec2 cell, float distance);
	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override {}
	void draw_overlay() override;
	bool is_done() const override { return is_closing || is_changing_to_models; }
	// done because the player wants to see units and buildings instead
	bool wants_models() const { return is_changing_to_models; }

private:
	struct Look
	{
		// for the renderer
		uint32_t model_index;
		float scale;
		// in radians, what the angle on the map differs from that of the model
		float turn;
	};

	render::Renderer& renderer;
	UiFonts fonts;
	const SecondGameModels& game;
	std::vector<std::filesystem::path> paths;
	std::size_t index = 0;
	std::string error;
	formats::SecondMap map;
	RtsCamera camera;
	// the first one can be the rock of the cliffs, which is all over the map
	std::vector<render::ModelInstance> instances;
	bool has_rock = false;
	// those of them that can be seen
	std::vector<render::ModelInstance> visible_instances;
	std::vector<glm::vec3> player_colors;
	// by the name of the type; none for what has no model
	std::map<std::string, std::optional<Look>> looks;
	// the models of the rock of cliffs, by map
	std::map<std::size_t, uint32_t> rocks;
	// what is on the map but can't be shown yet, with how often it is there
	std::map<std::string, uint32_t> missing;
	float seconds = 0.0f;
	bool is_closing = false;
	bool is_changing_to_models = false;

	void show(std::size_t new_index);
	void find_visible_instances();
	// puts the pieces of the cliffs into the ground, and their rock among the instances
	void add_cliffs(render::TerrainAsset& terrain);
	void add(const std::string& type, glm::vec2 position, float angle, uint32_t player);
	float get_height(glm::vec2 position) const;
};
} // namespace app
