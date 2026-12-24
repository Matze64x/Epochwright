#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "app/model_source.hpp"
#include "app/orbit_camera.hpp"
#include "app/viewer.hpp"

namespace app
{
// Shows one model at a time.
class ModelViewer : public Viewer
{
public:
	// starts with the first model if the name is empty
	ModelViewer(render::Renderer& renderer, std::unique_ptr<const ModelSource> source, const std::string& model_name);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override;

private:
	render::Renderer& renderer;
	std::unique_ptr<const ModelSource> source;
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

	void show(std::size_t new_index);
};
} // namespace app
