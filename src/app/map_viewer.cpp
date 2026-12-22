#include "app/map_viewer.hpp"

#include <imgui.h>

namespace app
{
namespace
{
// in parts of the distance to the ground
constexpr float move_per_second = 0.8f;
constexpr float move_per_pixel = 0.0007f;
constexpr float animation_frames_per_second = 15.0f;
} // namespace

MapViewer::MapViewer(render::Renderer& renderer, const std::string& game_directory, const std::string& map_name, const Start& start) : MapViewer(renderer, load_map(game_directory, map_name), start)
{}

// the map's first corner touches the side of the square that it is stored in
MapViewer::MapViewer(render::Renderer& renderer, const LoadedMap& map, const Start& start) : name(map.name), extent(map.terrain.map.width, map.terrain.map.height), object_count(map.objects.instances.size()), camera(glm::vec2(float(extent.y), 0.0f), glm::vec2(extent))
{
	renderer.set_terrain(map.terrain);
	renderer.set_models(map.objects);
	camera.show_all();
	if (start.distance) camera.set_distance(*start.distance);
	if (start.target) camera.look_at(*start.target);
}

void MapViewer::handle_input(const vkte::EventHandler& event_handler, float seconds)
{
	const auto get_direction = [&](vkte::Key positive, vkte::Key other_positive, vkte::Key negative, vkte::Key other_negative)
	{
		const bool is_positive = event_handler.is_key_down(positive) || event_handler.is_key_down(other_positive);
		const bool is_negative = event_handler.is_key_down(negative) || event_handler.is_key_down(other_negative);
		return float(is_positive) - float(is_negative);
	};
	const glm::vec2 direction(get_direction(vkte::Key::Right, vkte::Key::D, vkte::Key::Left, vkte::Key::A), get_direction(vkte::Key::Up, vkte::Key::W, vkte::Key::Down, vkte::Key::S));
	camera.move(direction * (seconds * move_per_second));
	if (event_handler.is_key_down(vkte::Key::MouseLeft) || event_handler.is_key_down(vkte::Key::MouseMiddle))
	{
		const vkte::MouseVector motion = event_handler.get_mouse_motion();
		camera.move(glm::vec2(-motion.x, motion.y) * move_per_pixel);
	}
	camera.zoom(event_handler.get_mouse_wheel_motion().y);
	if (event_handler.was_key_pressed(vkte::Key::Space)) camera.show_all();
	elapsed_seconds += seconds;
}

render::View MapViewer::get_view(vk::Extent2D resolution) const
{
	const glm::mat4 view_projection = camera.get_view_projection(float(resolution.width) / float(resolution.height));
	return render::View{
		.model = {.view_projection = view_projection, .animation_position = elapsed_seconds * animation_frames_per_second},
		.terrain = {.view_projection = view_projection, .seconds = elapsed_seconds}
	};
}

void MapViewer::draw_debug_ui()
{
	ImGui::Text("%s", name.c_str());
	ImGui::Text("%u x %u, %zu objects", extent.x, extent.y, object_count);
	ImGui::Text("Arrows, WASD or dragging move, scroll to zoom, space shows the whole map");
}
} // namespace app
