#include "app/model_viewer.hpp"

#include <cmath>
#include <cstdint>
#include <exception>
#include <span>

#include <imgui.h>

namespace app
{
namespace
{
constexpr float animation_frames_per_second = 15.0f;
constexpr float rotation_per_pixel = 0.008f;
} // namespace

ModelViewer::ModelViewer(render::Renderer& renderer, const std::string& game_directory, const std::string& model_name) : renderer(renderer), browser(game_directory)
{
	show(model_name.empty() ? 0 : browser.find(model_name));
}

void ModelViewer::handle_input(const vkte::EventHandler& event_handler, float seconds)
{
	const std::size_t count = browser.get_names().size();
	if (event_handler.was_key_pressed(vkte::Key::Right)) show((index + 1) % count);
	if (event_handler.was_key_pressed(vkte::Key::Left)) show((index + count - 1) % count);
	if (event_handler.is_key_down(vkte::Key::MouseLeft))
	{
		const vkte::MouseVector motion = event_handler.get_mouse_motion();
		camera.rotate(glm::vec2(-motion.x, motion.y) * rotation_per_pixel);
	}
	camera.zoom(event_handler.get_mouse_wheel_motion().y);
	if (frame_count == 0) return;
	animation_position = std::fmod(animation_position + seconds * animation_frames_per_second, float(frame_count));
	instance.frame = uint32_t(animation_position);
	instance.next_frame = (instance.frame + 1) % uint32_t(frame_count);
	instance.frame_blend = animation_position - float(instance.frame);
}

render::View ModelViewer::get_view(vk::Extent2D resolution) const
{
	render::View current_view{.model = view, .terrain = {}};
	current_view.model.instances = std::span(&instance, 1);
	current_view.model.seconds = float(ImGui::GetTime());
	current_view.model.view_projection = camera.get_view_projection(float(resolution.width) / float(resolution.height));
	return current_view;
}

void ModelViewer::draw_debug_ui()
{
	ImGui::Text("%s (%zu of %zu)", browser.get_names()[index].c_str(), index + 1, browser.get_names().size());
	if (error.empty()) ImGui::Text("%zu frames, %zu triangles, %zu parts, %zu textures", frame_count, triangle_count, part_count, texture_count);
	else ImGui::Text("%s", error.c_str());
	ImGui::ColorEdit3("Player color", &view.player_color.x);
	ImGui::Text("Left and right change the model, drag to rotate, scroll to zoom");
}

void ModelViewer::show(std::size_t new_index)
{
	index = new_index;
	animation_position = 0.0f;
	instance = {};
	error.clear();
	render::ModelAsset asset;
	try
	{
		asset = browser.load(index);
	}
	catch (const std::exception& e)
	{
		error = e.what();
	}
	renderer.clear_models();
	instance.model_index = renderer.add_model(asset);
	frame_count = asset.model.frames.size();
	triangle_count = asset.model.levels.empty() ? 0 : asset.model.levels[0].size() / 3;
	part_count = asset.model.parts.size();
	texture_count = asset.texture ? asset.texture->levels.at(0).size() : 0;
	if (asset.model.frames.empty()) return;
	const formats::CemFrame& first_frame = asset.model.frames[0];
	const glm::vec3 lower(first_frame.lower_bound[0], first_frame.lower_bound[1], first_frame.lower_bound[2]);
	const glm::vec3 upper(first_frame.upper_bound[0], first_frame.upper_bound[1], first_frame.upper_bound[2]);
	camera.frame((lower + upper) / 2.0f, glm::length(upper - lower) / 2.0f);
}
} // namespace app
