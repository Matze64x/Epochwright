#pragma once

#include <cstddef>
#include <string>

#include "app/model_browser.hpp"
#include "app/orbit_camera.hpp"
#include "app/viewer.hpp"

namespace app
{
// Shows one of the game's models at a time.
class ModelViewer : public Viewer
{
public:
	// starts with the first model if the name is empty
	ModelViewer(render::Renderer& renderer, const std::string& game_directory, const std::string& model_name);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override;

private:
	render::Renderer& renderer;
	ModelBrowser browser;
	OrbitCamera camera;
	render::ModelInstance instance;
	render::ModelView view{.player_color = glm::vec3(0.15f, 0.35f, 1.0f)};
	std::size_t index = 0;
	std::size_t frame_count = 0;
	// in frames
	float animation_position = 0.0f;
	std::size_t triangle_count = 0;
	std::size_t part_count = 0;
	std::size_t texture_count = 0;
	std::string error;

	void show(std::size_t new_index);
};
} // namespace app
