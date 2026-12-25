#include "app/model_viewer.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <optional>
#include <print>
#include <span>
#include <utility>

#include <imgui.h>

namespace app
{
namespace
{
constexpr float animation_frames_per_second = 15.0f;
constexpr float rotation_per_pixel = 0.008f;
} // namespace

ModelViewer::ModelViewer(render::Renderer& renderer, const UiFonts& fonts, std::shared_ptr<const ModelSource> source, const std::string& model_name, bool has_maps) : renderer(renderer), fonts(fonts), source(std::move(source)), has_maps(has_maps)
{
	show(model_name.empty() ? 0 : this->source->find(model_name));
}

void ModelViewer::handle_input(const vkte::EventHandler& event_handler, float seconds)
{
	if (event_handler.was_key_pressed(vkte::Key::Escape)) is_closing = true;
	const std::size_t count = source->get_names().size();
	const bool is_typing = ImGui::GetIO().WantTextInput;
	if (event_handler.was_key_pressed(vkte::Key::Right) && !is_typing) show((index + 1) % count);
	if (event_handler.was_key_pressed(vkte::Key::Left) && !is_typing) show((index + count - 1) % count);
	const bool is_in_panel = ImGui::GetIO().WantCaptureMouse;
	if (event_handler.is_key_down(vkte::Key::MouseLeft) && !is_in_panel)
	{
		const vkte::MouseVector motion = event_handler.get_mouse_motion();
		camera.rotate(glm::vec2(-motion.x, motion.y) * rotation_per_pixel);
	}
	if (!is_in_panel) camera.zoom(event_handler.get_mouse_wheel_motion().y);
	const auto change_animation = [&](std::size_t steps)
	{
		animation_index = (animation_index + steps) % animations.size();
		animation_position = 0.0f;
	};
	if (event_handler.was_key_pressed(vkte::Key::Down) && !animations.empty()) change_animation(1);
	if (event_handler.was_key_pressed(vkte::Key::Up) && !animations.empty()) change_animation(animations.size() - 1);
	if (frame_count == 0 || animations.empty()) return;
	const ModelSource::Animation& animation = animations[animation_index];
	animation_position = std::fmod(animation_position + seconds * animation_frames_per_second, float(animation.frame_count));
	const uint32_t frame = uint32_t(animation_position);
	instance.frame = animation.first_frame + frame;
	instance.next_frame = animation.first_frame + (frame + 1) % animation.frame_count;
	instance.frame_blend = animation_position - float(frame);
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
	ImGui::Text("%s (%zu of %zu)", source->get_names()[index].c_str(), index + 1, source->get_names().size());
	if (error.empty()) ImGui::Text("%zu frames, %zu triangles, %zu parts, %zu textures", frame_count, triangle_count, part_count, texture_count);
	else ImGui::Text("%s", error.c_str());
	if (!animations.empty()) ImGui::Text("%s (%zu of %zu)", animations[animation_index].name.c_str(), animation_index + 1, animations.size());
	ImGui::ColorEdit3("Player color", &view.player_color.x);
	ImGui::Text("Left and right change the model, up and down what it does, drag to rotate, scroll to zoom");
}

void ModelViewer::draw_overlay()
{
	const float scale = Ui::get_scale();
	const ImVec2 size(430.0f * scale, ImGui::GetIO().DisplaySize.y);
	ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
	ImGui::SetNextWindowSize(size);
	ImGui::Begin("models", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(fonts.get_text());
	if (ImGui::Button("Back", ImVec2(has_maps ? 200.0f * scale : -1.0f, 44.0f * scale))) is_closing = true;
	if (has_maps)
	{
		ImGui::SameLine();
		if (ImGui::Button("Maps", ImVec2(-1.0f, 44.0f * scale))) is_changing_to_maps = true;
	}
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextDisabled("Drag to turn the model, scroll to come closer. Left and right change the model, up and down what it does.");
	if (!error.empty()) ImGui::TextUnformatted(error.c_str());
	ImGui::PopTextWrapPos();
	ImGui::SetNextItemWidth(-1.0f);
	ImGui::InputTextWithHint("##filter", "Search", filter.data(), filter.size());

	const float animation_height = 230.0f * scale;
	ImGui::BeginChild("names", ImVec2(0.0f, -animation_height - ImGui::GetStyle().ItemSpacing.y), ImGuiChildFlags_Borders);
	const ImGuiTextFilter text_filter(filter.data());
	std::optional<std::size_t> chosen;
	for (std::size_t i = 0; i < source->get_names().size(); i++)
	{
		const std::string& name = source->get_names()[i];
		if (!text_filter.PassFilter(name.c_str())) continue;
		ImGui::PushID(int(i));
		if (ImGui::Selectable(name.c_str(), i == index)) chosen = i;
		ImGui::PopID();
		if (i == index && scrolls_to_model) ImGui::SetScrollHereY();
	}
	scrolls_to_model = false;
	ImGui::EndChild();
	ImGui::BeginChild("animations", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
	for (std::size_t i = 0; i < animations.size(); i++)
	{
		ImGui::PushID(int(i));
		if (ImGui::Selectable(animations[i].name.c_str(), i == animation_index))
		{
			animation_index = i;
			animation_position = 0.0f;
		}
		ImGui::PopID();
	}
	ImGui::EndChild();
	ImGui::PopFont();
	ImGui::End();
	if (!chosen) return;
	show(*chosen);
	// it can already be seen
	scrolls_to_model = false;
}

void ModelViewer::show(std::size_t new_index)
{
	scrolls_to_model = true;
	index = new_index;
	animation_position = 0.0f;
	instance = {};
	error.clear();
	ModelSource::Model model;
	try
	{
		model = source->load(index);
	}
	catch (const std::exception& e)
	{
		error = e.what();
		std::println(stderr, "{}: {}", source->get_names()[index], error);
	}
	const render::ModelAsset& asset = model.asset;
	animations = std::move(model.animations);
	animation_index = 0;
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
