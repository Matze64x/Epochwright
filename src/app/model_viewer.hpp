#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "app/model_source.hpp"
#include "app/orbit_camera.hpp"
#include "app/ui.hpp"
#include "app/viewer.hpp"

namespace app
{
// Shows one model at a time.
class ModelViewer : public Viewer
{
public:
	// starts with the first model if the name is empty
	// offers to look at maps instead if there are any to show
	ModelViewer(render::Renderer& renderer, const UiFonts& fonts, std::shared_ptr<const ModelSource> source, const std::string& model_name, bool has_maps);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override;
	void draw_overlay() override;
	bool is_done() const override { return is_closing || is_changing_to_maps; }
	// done because the player wants to see those
	bool wants_maps() const { return is_changing_to_maps; }

private:
	render::Renderer& renderer;
	UiFonts fonts;
	std::shared_ptr<const ModelSource> source;
	bool has_maps;
	bool is_changing_to_maps = false;
	OrbitCamera camera;
	render::ModelInstance instance;
	render::ModelView view{.player_color = glm::vec3(0.15f, 0.35f, 1.0f)};
	std::size_t index = 0;
	std::size_t frame_count = 0;
	std::vector<ModelSource::Animation> animations;
	std::size_t animation_index = 0;
	// in frames from the first of the animation
	float animation_position = 0.0f;
	std::size_t triangle_count = 0;
	std::size_t part_count = 0;
	std::size_t texture_count = 0;
	std::string error;
	// only models whose names contain it are listed
	std::array<char, 64> filter{};
	bool scrolls_to_model = true;
	bool is_closing = false;

	void show(std::size_t new_index);
};
} // namespace app
