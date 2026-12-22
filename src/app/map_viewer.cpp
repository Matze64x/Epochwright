#include "app/map_viewer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <numbers>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

#include "app/replay_file.hpp"

namespace app
{
namespace
{
// in parts of the distance to the ground
constexpr float move_per_second = 0.8f;
constexpr float move_per_pixel = 0.0007f;
constexpr float animation_frames_per_second = 15.0f;
constexpr float animation_frames_per_cell = 24.0f;
constexpr float seconds_per_tick = 1.0f / float(sim::ticks_per_second);
constexpr int max_speed = 8;
// if the machine is too slow, the game slows down instead of falling behind more and more
constexpr int max_ticks_per_frame = 16;
// how far away from a unit a click still selects it, in window coordinates
constexpr float click_radius = 24.0f;
constexpr float min_box_size = 6.0f;

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	return {to_float(value.x), to_float(value.y)};
}

sim::Vec2 to_sim(glm::vec2 value)
{
	const auto convert = [](float v) { return sim::Fixed::from_raw(std::llround(double(v) * double(int64_t(1) << sim::Fixed::fraction_bits))); };
	return {convert(value.x), convert(value.y)};
}

// a flat ring with a radius of 1 that takes on the player's color
render::ModelAsset make_ring()
{
	constexpr uint32_t segment_count = 32;
	constexpr float inner_radius = 0.86f;
	formats::CemFrame frame{};
	std::vector<uint32_t> indices;
	for (uint32_t i = 0; i < segment_count; i++)
	{
		const float angle = 2.0f * std::numbers::pi_v<float> * float(i) / float(segment_count);
		for (const float radius : {inner_radius, 1.0f}) frame.vertices.push_back({.position = {std::cos(angle) * radius, std::sin(angle) * radius, 0.0f}, .normal = {0.0f, 0.0f, 0.0f}, .texture_coordinates = {}});
		const uint32_t first = 2 * i;
		const uint32_t next = 2 * ((i + 1) % segment_count);
		indices.insert(indices.end(), {first, first + 1, next + 1, first, next + 1, next});
	}
	render::ModelAsset ring;
	ring.model.materials.push_back({.name = "player color", .texture_index = 0, .ranges = {{.first = 0, .count = 2 * segment_count}}, .first_vertex = 0, .vertex_count = 2 * segment_count, .texture_name = {}});
	ring.model.levels.push_back(std::move(indices));
	ring.model.frames.push_back(std::move(frame));
	ring.texture = formats::SstTexture{};
	ring.texture->levels.push_back({formats::PixelImage{.width = 1, .height = 1, .has_alpha = false, .pixels = std::vector<std::byte>(4, std::byte(255))}});
	return ring;
}

// The mouse uses window coordinates, whose unit is not always a pixel.
glm::vec2 get_window_size()
{
	const ImVec2 size = ImGui::GetIO().DisplaySize;
	return {std::max(size.x, 1.0f), std::max(size.y, 1.0f)};
}

glm::mat4 get_window_view_projection(const RtsCamera& camera)
{
	const glm::vec2 size = get_window_size();
	return camera.get_view_projection(size.x / size.y);
}

glm::vec2 to_window(const glm::mat4& view_projection, glm::vec3 position)
{
	const glm::vec4 clip = view_projection * glm::vec4(position, 1.0f);
	return glm::vec2(clip.x / clip.w + 1.0f, 1.0f - clip.y / clip.w) / 2.0f * get_window_size();
}
} // namespace

// the map's first corner touches the side of the square that it is stored in
MapViewer::MapViewer(render::Renderer& renderer, LoadedMap loaded_map, Start start) : map(std::move(loaded_map)), start(std::move(start)), camera(glm::vec2(float(map.terrain.map.height), 0.0f), glm::vec2(map.terrain.map.width, map.terrain.map.height)), game(map.setup, map.name), walked_distances(map.objects.size())
{
	selection_model_index = uint32_t(map.models.size());
	map.models.push_back(make_ring());
	renderer.set_terrain(map.terrain);
	renderer.set_models(map.models);
	// they are on the GPU now
	map.models = {};
	map.terrain.textures = {};
	map.terrain.water_frames = {};
	camera.show_all();
	if (this->start.distance) camera.set_distance(*this->start.distance);
	if (this->start.target) camera.look_at(*this->start.target);
	update_instances();
}

MapViewer::~MapViewer()
{
	if (!start.record_path) return;
	try
	{
		save_replay(game.get_replay(), *start.record_path);
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "%s\n", e.what());
	}
}

void MapViewer::handle_input(const vkte::EventHandler& event_handler, float seconds)
{
	const vkte::MouseVector mouse = event_handler.get_mouse_position();
	mouse_position = {mouse.x, mouse.y};
	elapsed_seconds += seconds;
	move_camera(event_handler, seconds);
	give_commands(event_handler);
	run_ticks(seconds);
	update_instances();
}

void MapViewer::move_camera(const vkte::EventHandler& event_handler, float seconds)
{
	const auto get_direction = [&](vkte::Key positive, vkte::Key other_positive, vkte::Key negative, vkte::Key other_negative)
	{
		const bool is_positive = event_handler.is_key_down(positive) || event_handler.is_key_down(other_positive);
		const bool is_negative = event_handler.is_key_down(negative) || event_handler.is_key_down(other_negative);
		return float(is_positive) - float(is_negative);
	};
	const glm::vec2 direction(get_direction(vkte::Key::Right, vkte::Key::D, vkte::Key::Left, vkte::Key::A), get_direction(vkte::Key::Up, vkte::Key::W, vkte::Key::Down, vkte::Key::S));
	camera.move(direction * (seconds * move_per_second));
	if (event_handler.is_key_down(vkte::Key::MouseMiddle))
	{
		const vkte::MouseVector motion = event_handler.get_mouse_motion();
		camera.move(glm::vec2(-motion.x, motion.y) * move_per_pixel);
	}
	camera.zoom(event_handler.get_mouse_wheel_motion().y);
	if (event_handler.was_key_pressed(vkte::Key::Space)) camera.show_all();
}

void MapViewer::give_commands(const vkte::EventHandler& event_handler)
{
	if (event_handler.was_key_pressed(vkte::Key::P)) is_paused = !is_paused;
	if (event_handler.was_key_pressed(vkte::Key::Plus)) speed = std::min(speed * 2, max_speed);
	if (event_handler.was_key_pressed(vkte::Key::Minus)) speed = std::max(speed / 2, 1);

	if (event_handler.was_key_pressed(vkte::Key::MouseLeft)) selection_start = mouse_position;
	if (event_handler.was_key_released(vkte::Key::MouseLeft) && selection_start)
	{
		select(*selection_start, mouse_position, event_handler.is_key_down(vkte::Key::Shift));
		selection_start.reset();
	}
	if (selection.empty()) return;
	const sim::PlayerId player = game.get_world().get_entities()[selection[0]].player;
	if (event_handler.was_key_pressed(vkte::Key::MouseRight))
	{
		if (const std::optional<glm::vec2> target = find_ground(mouse_position)) pending_commands.push_back(sim::MoveCommand{.player = player, .entities = selection, .target = to_sim(*target)});
	}
	if (event_handler.was_key_pressed(vkte::Key::X)) pending_commands.push_back(sim::StopCommand{.player = player, .entities = selection});
}

void MapViewer::run_ticks(float seconds)
{
	if (is_paused) return;
	tick_seconds = std::min(tick_seconds + seconds * float(speed), seconds_per_tick * float(max_ticks_per_frame));
	for (; tick_seconds >= seconds_per_tick; tick_seconds -= seconds_per_tick)
	{
		std::vector<sim::Command> commands = std::exchange(pending_commands, {});
		if (start.replay && next_replay_tick < start.replay->ticks.size())
		{
			const sim::Replay::Tick& tick = start.replay->ticks[next_replay_tick];
			if (tick.index == game.get_world().get_tick_count())
			{
				commands.insert(commands.begin(), tick.commands.begin(), tick.commands.end());
				next_replay_tick++;
			}
		}
		game.tick(std::move(commands));
		const std::span<const sim::Entity> entities = game.get_world().get_entities();
		for (std::size_t i = 0; i < entities.size(); i++)
		{
			if (entities[i].is_moving) walked_distances[i] += to_float(sim::get_length(entities[i].position - entities[i].previous_position));
		}
	}
}

void MapViewer::update_instances()
{
	instances.clear();
	const sim::World& world = game.get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	const float blend = tick_seconds / seconds_per_tick;
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		if (!map.objects[i].model_index) continue;
		const sim::Entity& entity = entities[i];
		render::ModelInstance instance{
			.model_index = *map.objects[i].model_index,
			.transform = map.objects[i].transform,
			.player_color = get_player_color(entity.player),
			// different ones shouldn't move in step
			.animation_position = elapsed_seconds * animation_frames_per_second + float(i % 64)
		};
		if (world.get_type(entity).speed > sim::Fixed())
		{
			const glm::vec2 facing = glm::normalize(glm::mix(to_vec2(entity.previous_facing), to_vec2(entity.facing), blend) + glm::vec2(1e-6f, 0.0f));
			instance.transform = glm::mat4(glm::vec4(facing, 0.0f, 0.0f), glm::vec4(-facing.y, facing.x, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, 1.0f, 0.0f), glm::vec4(get_position(entity), 1.0f));
			instance.animation_position = walked_distances[i] * animation_frames_per_cell + float(i % 64);
		}
		instances.push_back(instance);
	}
	for (const sim::EntityId id : selection)
	{
		const sim::Entity& entity = entities[id];
		const float radius = to_float(world.get_type(entity).radius) * 1.3f + 0.1f;
		const glm::mat4 transform = glm::translate(glm::mat4(1.0f), get_position(entity) + glm::vec3(0.0f, 0.0f, 0.08f));
		instances.push_back({.model_index = selection_model_index, .transform = glm::scale(transform, glm::vec3(radius)), .player_color = glm::vec3(1.0f), .animation_position = 0.0f});
	}
}

void MapViewer::select(glm::vec2 first_corner, glm::vec2 second_corner, bool add)
{
	const sim::World& world = game.get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	const glm::mat4 view_projection = get_window_view_projection(camera);
	const glm::vec2 lower = glm::min(first_corner, second_corner);
	const glm::vec2 upper = glm::max(first_corner, second_corner);
	const bool is_click = upper.x - lower.x < min_box_size && upper.y - lower.y < min_box_size;
	// closest to the click, or to the middle of the box
	const glm::vec2 center = (lower + upper) / 2.0f;
	std::vector<std::pair<float, sim::EntityId>> found;
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		const sim::Entity& entity = entities[id];
		if (!map.objects[id].model_index || world.get_type(entity).speed == sim::Fixed()) continue;
		// about the middle of a unit
		const glm::vec2 position = to_window(view_projection, get_position(entity) + glm::vec3(0.0f, 0.0f, 0.3f));
		const float distance = glm::length(position - center);
		if (is_click ? distance <= click_radius : glm::all(glm::greaterThanEqual(position, lower)) && glm::all(glm::lessThanEqual(position, upper))) found.emplace_back(distance, id);
	}
	if (!add) selection.clear();
	if (found.empty()) return;
	std::ranges::sort(found);
	// animals only if there is nobody else
	const auto owned = std::ranges::find_if(found, [&](const auto& entry) { return entities[entry.second].player != 0; });
	const sim::PlayerId player = !selection.empty() ? entities[selection[0]].player : entities[owned == found.end() ? found[0].second : owned->second].player;
	for (const auto& [distance, id] : found)
	{
		if (entities[id].player != player || std::ranges::contains(selection, id)) continue;
		selection.push_back(id);
		if (is_click) break;
	}
}

glm::vec3 MapViewer::get_position(const sim::Entity& entity) const
{
	const glm::vec2 position = glm::mix(to_vec2(entity.previous_position), to_vec2(entity.position), tick_seconds / seconds_per_tick);
	// ships and planes stay above the water; how high planes fly is up to the simulation later
	const sim::Medium medium = game.get_world().get_type(entity).medium;
	const float ground = medium == sim::Medium::Water ? 0.0f : std::max(get_height(position), 0.0f);
	return {position, medium == sim::Medium::Air ? ground + 2.0f : ground};
}

float MapViewer::get_height(glm::vec2 position) const
{
	const formats::TerrainMap& terrain = map.terrain.map;
	const glm::vec2 inside = glm::clamp(position, glm::vec2(0.0f), glm::vec2(float(terrain.size) - 0.001f));
	const glm::uvec2 cell(inside);
	const glm::vec2 part = inside - glm::vec2(cell);
	const float lower = glm::mix(terrain.get_corner_height(cell.x, cell.y), terrain.get_corner_height(cell.x + 1, cell.y), part.x);
	const float upper = glm::mix(terrain.get_corner_height(cell.x, cell.y + 1), terrain.get_corner_height(cell.x + 1, cell.y + 1), part.x);
	return glm::mix(lower, upper, part.y);
}

std::optional<glm::vec2> MapViewer::find_ground(glm::vec2 window_position) const
{
	const glm::mat4 inverse = glm::inverse(get_window_view_projection(camera));
	const glm::vec2 screen(window_position / get_window_size() * 2.0f - 1.0f);
	const auto unproject = [&](float depth)
	{
		const glm::vec4 position = inverse * glm::vec4(screen.x, -screen.y, depth, 1.0f);
		return glm::vec3(position) / position.w;
	};
	const glm::vec3 near_point = unproject(0.0f);
	const glm::vec3 direction = glm::normalize(unproject(1.0f) - near_point);
	// it always looks down
	if (direction.z >= 0.0f) return std::nullopt;
	constexpr float step = 0.1f;
	glm::vec3 position = near_point;
	while (position.z > std::max(get_height(glm::vec2(position)), 0.0f)) position += direction * step;
	return glm::vec2(position);
}

render::View MapViewer::get_view(vk::Extent2D resolution) const
{
	const glm::mat4 view_projection = camera.get_view_projection(float(resolution.width) / float(resolution.height));
	return render::View{
		.model = {.view_projection = view_projection, .instances = instances},
		.terrain = {.view_projection = view_projection, .seconds = elapsed_seconds}
	};
}

void MapViewer::draw_debug_ui()
{
	const uint64_t game_seconds = game.get_world().get_tick_count() / uint64_t(sim::ticks_per_second);
	ImGui::Text("%s", map.name.c_str());
	ImGui::Text("%u x %u, %zu objects", map.terrain.map.width, map.terrain.map.height, map.objects.size());
	ImGui::Text("%llu:%02llu, %s%dx", static_cast<unsigned long long>(game_seconds / 60), static_cast<unsigned long long>(game_seconds % 60), is_paused ? "paused, " : "", speed);
	if (selection.empty()) ImGui::Text("Nothing selected");
	else ImGui::Text("%zu selected: %s of player %d", selection.size(), map.objects[selection[0]].name.c_str(), int(game.get_world().get_entities()[selection[0]].player));
	ImGui::Text("Left click or drag selects, with shift more; right click moves, X stops");
	ImGui::Text("Arrows, WASD or the middle button move the camera, scroll to zoom, space shows the whole map");
	ImGui::Text("P pauses, + and - change the speed");
}

void MapViewer::draw_overlay()
{
	if (!selection_start) return;
	const glm::vec2 lower = glm::min(*selection_start, mouse_position);
	const glm::vec2 upper = glm::max(*selection_start, mouse_position);
	ImGui::GetForegroundDrawList()->AddRect(ImVec2(lower.x, lower.y), ImVec2(upper.x, upper.y), IM_COL32(255, 255, 255, 220));
}
} // namespace app
