#include "app/game_view.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>
#include <tuple>
#include <exception>
#include <numbers>
#include <map>
#include <set>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <spdlog/spdlog.h>

#include "app/citizen_assignment.hpp"
#include "app/input_script.hpp"
#include "app/replay_file.hpp"
#include "sim/formation.hpp"

namespace app
{
namespace
{
// in parts of the distance to the ground
constexpr float destruction_seconds = 1.0f;
constexpr float move_per_second = 0.8f;
constexpr float move_per_pixel = 0.0007f;
// their lowest parts are flat and would flicker on the ground
constexpr float building_elevation = 0.04f;
constexpr float double_click_seconds = 0.35f;
constexpr float confirmation_seconds = 0.45f;
constexpr float message_seconds = 2.5f;
constexpr std::size_t max_drawn_ways = 40;
// in window coordinates
constexpr float edge_width = 3.0f;
// those of trees and other plants
constexpr std::string_view plant_prefix = "models\\amb_";
constexpr float seconds_per_tick = 1.0f / float(sim::ticks_per_second);
constexpr int max_speed = 8;
// if the machine is too slow, the game slows down instead of falling behind more and more
constexpr int max_ticks_per_frame = 16;
// a client without a connection can go on alone from then on, but it still tries to get it back
constexpr float lost_seconds_to_tell = 5.0f;
// of a cinematic that nobody wants to see
constexpr int skipped_ticks_per_frame = 40;
// how far away from a unit a click still selects it, in window coordinates
constexpr float click_radius = 24.0f;
constexpr float min_box_size = 6.0f;
constexpr float start_distance = 17.0f;
// in cells
constexpr int max_wall_length = 60;
// how much of the ground around their town the player knows at first, in cells
constexpr int64_t explored_radius = 17;
constexpr uint64_t ticks_between_fog_updates = 5;
// relative to how many cells they are wide
constexpr float building_ring_size = 0.6f;
constexpr float max_usual_ring_radius = 3.5f;
// how much of a building is there at the start of its construction
constexpr float min_built_height = 0.15f;
// of what can't be built where the mouse is
constexpr glm::vec3 bad_place_tint(1.6f, 0.3f, 0.25f);

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	return {to_float(value.x), to_float(value.y)};
}

// of a building that isn't turned, the front points along the second axis
float get_angle(sim::Vec2 facing)
{
	return std::atan2(-to_float(facing.x), to_float(facing.y));
}

sim::Vec2 to_sim(glm::vec2 value)
{
	const auto convert = [](float v) { return sim::Fixed::from_raw(std::llround(double(v) * double(int64_t(1) << sim::Fixed::fraction_bits))); };
	return {convert(value.x), convert(value.y)};
}

// birds and insects
std::string_view find_background_sound(std::string_view climate)
{
	if (formats::is_same_name(climate, "Arid")) return "ambloop_land_01_arid";
	return formats::is_same_name(climate, "Tropical") ? "ambloop_land_01_jungle" : "ambloop_land_01_temp";
}

// the average of each texture, for the small map
std::vector<glm::vec3> get_ground_colors(const render::TerrainAsset& ground)
{
	std::vector<glm::vec3> colors;
	for (const std::optional<render::TerrainTexture>& texture : ground.textures)
	{
		glm::vec3 sum(0.0f);
		std::size_t count = 1;
		for (std::size_t i = 0; texture && i + 3 < texture->image.pixels.size(); i += 4, count++)
		{
			for (std::size_t channel = 0; channel < 3; channel++) sum[glm::length_t(channel)] += float(std::to_integer<int>(texture->image.pixels[i + channel])) / 255.0f;
		}
		colors.push_back(sum / float(count));
	}
	return colors;
}

// a flat ring with a radius of 1 that takes on the player's color
render::ModelAsset make_ring(uint32_t segment_count, float inner_radius)
{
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
	ring.casts_shadow = false;
	ring.model.materials.push_back({.name = "player color", .texture_index = 0, .ranges = {{.first = 0, .count = 2 * segment_count}}, .first_vertex = 0, .vertex_count = 2 * segment_count, .texture_name = {}});
	ring.model.levels.push_back(std::move(indices));
	ring.model.frames.push_back(std::move(frame));
	ring.texture = formats::SstTexture{};
	ring.texture->levels.push_back({formats::PixelImage{.width = 1, .height = 1, .has_alpha = false, .pixels = std::vector<std::byte>(4, std::byte(255))}});
	return ring;
}

// a flat strip of the length 1 along the first axis, which takes on the player's color
render::ModelAsset make_border()
{
	constexpr float half_width = 0.5f;
	formats::CemFrame frame{};
	for (const float x : {0.0f, 1.0f})
	{
		for (const float y : {-half_width, half_width}) frame.vertices.push_back({.position = {x, y, 0.0f}, .normal = {0.0f, 0.0f, 0.0f}, .texture_coordinates = {}});
	}
	render::ModelAsset border;
	border.casts_shadow = false;
	border.model.materials.push_back({.name = "player color", .texture_index = 0, .ranges = {{.first = 0, .count = 2}}, .first_vertex = 0, .vertex_count = 4, .texture_name = {}});
	border.model.levels.push_back({0, 2, 3, 0, 3, 1});
	border.model.frames.push_back(std::move(frame));
	border.texture = formats::SstTexture{};
	border.texture->levels.push_back({formats::PixelImage{.width = 1, .height = 1, .has_alpha = false, .pixels = std::vector<std::byte>(4, std::byte(255))}});
	return border;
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

glm::vec3 get_order_color(Pointer order)
{
	switch (order)
	{
	case Pointer::Attack:
	case Pointer::AttackMove: return {1.0f, 0.2f, 0.12f};
	case Pointer::Convert: return {0.8f, 0.45f, 1.0f};
	case Pointer::Gather: return {1.0f, 0.8f, 0.2f};
	case Pointer::Build: return {1.0f, 0.55f, 0.15f};
	case Pointer::Board:
	case Pointer::Unload: return {0.3f, 0.75f, 1.0f};
	default: return {0.3f, 1.0f, 0.3f};
	}
}

Pointer get_pointer(sim::Order order)
{
	switch (order)
	{
	case sim::Order::AttackMove: return Pointer::AttackMove;
	case sim::Order::Attack: return Pointer::Attack;
	case sim::Order::Trade:
	case sim::Order::Gather: return Pointer::Gather;
	case sim::Order::Build: return Pointer::Build;
	case sim::Order::Board: return Pointer::Board;
	case sim::Order::Unload: return Pointer::Unload;
	default: return Pointer::Normal;
	}
}

glm::vec3 get_queued_color(const sim::World& world, const sim::Entity& entity, const sim::QueuedOrder& order)
{
	using Kind = sim::QueuedOrder::Kind;
	switch (order.kind)
	{
	case Kind::AttackMove:
	case Kind::Patrol: return get_order_color(Pointer::AttackMove);
	case Kind::Unload:
	case Kind::Guard: return get_order_color(Pointer::Board);
	case Kind::Interact:
	{
		const sim::Entity& target = world.get_entities()[order.target];
		if (world.can_hurt(entity, target)) return get_order_color(Pointer::Attack);
		const bool is_building_site = target.player == entity.player && world.get_type(target).is_building && !world.get_type(target).resource;
		return get_order_color(is_building_site || target.ticks_to_build > 0 ? Pointer::Build : Pointer::Gather);
	}
	default: return get_order_color(Pointer::Normal);
	}
}

// none for what is behind the camera, which would be mirrored into the window
std::optional<glm::vec2> to_window(const glm::mat4& view_projection, glm::vec3 position)
{
	constexpr float min_distance = 0.1f;
	const glm::vec4 clip = view_projection * glm::vec4(position, 1.0f);
	if (clip.w <= min_distance) return std::nullopt;
	return glm::vec2(clip.x / clip.w + 1.0f, 1.0f - clip.y / clip.w) / 2.0f * get_window_size();
}
} // namespace

// the map's first corner touches the side of the square that it is stored in
GameView::GameView(render::Renderer& renderer, Ui& ui, OptionsWindow& options, SoundPlayer& sound_player, MusicBox& music_box, const GameRules& rules, Match new_match, Start new_start, std::unique_ptr<Kept> kept) :
	renderer(renderer),
	ui(ui),
	keys(ui.get_keys()),
	rules(rules),
	match(std::move(new_match)),
	start(std::move(new_start)),
	terrain(match.scenario.terrain),
	second_terrain(match.second_map ? std::optional(make_second_terrain(*ui.get_data().second_game, *match.second_map)) : std::nullopt),
	camera(glm::vec2(terrain.is_upright ? 0.0f : float(terrain.height), 0.0f), glm::vec2(terrain.width, terrain.height), terrain.is_upright ? glm::vec2(1.0f, 0.0f) : glm::vec2(1.0f, 1.0f)),
	game(kept ? std::move(kept->game) : std::make_unique<sim::Recorder>(make_setup(match, rules), match.name)),
	models(ui.get_data(), renderer),
	effects(ui.get_data(), rules, models, renderer, game->get_world()),
	hud(ui, rules, terrain, second_terrain ? get_ground_colors(second_terrain->ground) : std::vector<glm::vec3>(), renderer),
	cheats(ui, rules),
	diplomacy(ui),
	statistics(ui),
	fog(terrain.size, match.human.value_or(0), match.human && start.has_fog, match.human.has_value()),
	sound_player(sound_player),
	music_box(music_box),
	sounds(sound_player, ui.get_data(), game->get_world(), match.second_map ? find_background_sound(match.second_map->climate) : std::string_view()),
	speed(start.speed),
	net(start.net),
	is_net_game(kept ? kept->is_net_game : start.net != nullptr),
	chat(ui),
	pacer(seconds_per_tick),
	formation(ui.get_formation()),
	options(options),
	saved_games(ui, start.save_directory),
	selection_model_index(renderer.add_model(make_ring(32, 0.86f))),
	large_selection_model_index(renderer.add_model(make_ring(64, 0.94f)))
{
	if (const std::optional<render::ModelAsset> crops = make_crops(ui.get_data())) crops_model_index = renderer.add_model(*crops);
	is_space = is_in_space(terrain);
	ui.set_region(get_region(get_player()));
	find_borders();
	if (match.mission)
	{
		player_names = match.player_names;
		mission = std::make_unique<SecondMissionView>(ui, sound_player, rules, parse_mission(match.name).scenario, player_names, match.civilizations, get_player());
	}
	else if (match.script)
	{
		for (const formats::ScenarioPlayer& player : match.scenario.players) player_names.push_back(player.name);
		mission = std::make_unique<MissionView>(ui, sound_player, *match.scenario.script, std::move(start.campaign_files), get_player());
	}
	if (net)
	{
		const std::array<std::string, net::max_player_count> names = net->get_names();
		player_names.assign(1, "");
		player_names.insert(player_names.end(), names.begin(), names.end());
	}
	player_names.resize(match.players.size());
	for (std::size_t i = 0; i < player_names.size(); i++)
	{
		if (player_names[i].empty()) player_names[i] = std::format("Player {}", i);
	}
	if (second_terrain && second_terrain->rock) rock_model_index = renderer.add_model(*second_terrain->rock);
	if (second_terrain)
	{
		for (const SecondTerrain::Bridge& bridge : second_terrain->bridges) bridge_models.push_back({.middle = renderer.add_model(bridge.middle), .end = renderer.add_model(bridge.end)});
	}
	renderer.set_terrain(second_terrain ? second_terrain->ground : load_terrain(ui.get_data(), terrain));
	camera.show_all();
	const std::span<const sim::Entity> entities = get_world().get_entities();
	if (match.human)
	{
		const auto home = std::ranges::find_if(entities, [&](const sim::Entity& entity) { return entity.player == *match.human && get_world().get_type(entity).is_building; });
		camera.set_distance(start_distance);
		if (home != entities.end())
		{
			camera.look_at(to_vec2(home->position));
			fog.explore(home->position, explored_radius);
		}
	}
	if (kept) take_over(std::move(*kept));
	else if (start.saved_game) resume(*start.saved_game);
	if (start.distance) camera.set_distance(*start.distance);
	if (start.target) camera.look_at(*start.target);
	fog.update(get_world());
	fog.animate(1.0f);
	update_instances(0.0f);
	if (net && !kept) net->set_loaded(get_world().get_hash());
}

void GameView::take_over(Kept kept)
{
	fog = std::move(kept.fog);
	camera = kept.camera;
	selection = std::move(kept.selection);
	groups = std::move(kept.groups);
	formation_directions = std::move(kept.formation_directions);
	pending_commands = std::move(kept.pending_commands);
	next_replay_tick = kept.next_replay_tick;
	player_names = std::move(kept.player_names);
	crown_holders = std::move(kept.crown_holders);
	speed = kept.speed;
	is_paused = kept.is_paused;
	pacer = kept.pacer;
	tick_seconds = kept.tick_seconds;
	is_result_hidden = kept.is_result_hidden;
	is_end_known = kept.is_end_known;
}

GameView::Interrupted GameView::interrupt()
{
	Interrupted interrupted{.start = std::move(start), .match = std::nullopt, .kept = nullptr};
	// only this view would write it otherwise
	start.record_path.reset();
	interrupted.start.campaign_files.reset();
	interrupted.start.distance.reset();
	interrupted.start.target.reset();
	interrupted.start.saved_game.reset();
	interrupted.start.net = net;
	if (mission)
	{
		interrupted.start.saved_game = game->get_replay();
		game.reset();
		return interrupted;
	}
	interrupted.match = std::move(match);
	interrupted.kept = std::make_unique<Kept>(Kept{.game = std::move(game), .fog = std::move(fog), .camera = camera, .selection = std::move(selection), .groups = std::move(groups), .formation_directions = std::move(formation_directions), .pending_commands = std::move(pending_commands), .next_replay_tick = next_replay_tick, .player_names = std::move(player_names), .crown_holders = std::move(crown_holders), .speed = speed, .is_paused = is_paused, .is_net_game = is_net_game, .pacer = pacer, .tick_seconds = tick_seconds, .is_result_hidden = is_result_hidden, .is_end_known = is_end_known});
	return interrupted;
}

GameView::~GameView()
{
	keep_mouse(false);
	music_box.set_mood(music::Mood::Calm);
	if (!game) return;
	// for whoever wonders about a game that stuttered
	if (is_net_game) spdlog::info("Multiplayer: {} ticks, {} gaps, {:.2f} s at most", get_world().get_tick_count(), pacer.get_gap_count(), pacer.get_longest_gap());
	if (!start.record_path) return;
	try
	{
		save_replay(game->get_replay(), *start.record_path);
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "%s\n", e.what());
	}
}

void GameView::handle_input(const vkte::EventHandler& event_handler, float seconds)
{
	const vkte::MouseVector mouse = event_handler.get_mouse_position();
	mouse_position = {mouse.x, mouse.y};
	if (mouse_position != glm::vec2(0.0f)) is_mouse_known = true;
	elapsed_seconds += seconds;
	remove_dead_from_selection();
	if (keys.was_pressed(KeyAction::Menu))
	{
		if (building_tech || is_choosing_ability_target || target_order) stop_placing();
		else if (hud.has_open_group()) hud.close_group();
		else if (cheats.get_creation()) cheats.stop_creating();
		else if (saved_games.is_open()) saved_games.close();
		else if (options.is_open()) options.go_back();
		else if (statistics.close()) {}
		else if (!is_menu_open && ((mission && mission->close_window()) || diplomacy.close())) {}
		else is_menu_open = !is_menu_open;
		selection_start.reset();
	}
	if (mission && keys.was_pressed(KeyAction::Objectives) && !is_menu_open) mission->toggle_objectives();
	if (keys.was_pressed(KeyAction::Diplomacy) && !is_menu_open) diplomacy.toggle();
	// it is free whenever something else than the game itself is shown
	keep_mouse(options.moves_at_edges() && !is_menu_open && !is_watching() && !options.is_open() && !statistics.is_open() && (!get_world().get_winner() || is_result_hidden));
	if (is_watching())
	{
		stop_placing();
		selection_start.reset();
		if (keys.was_pressed(KeyAction::Pause)) toggle_pause();
		if (keys.was_pressed(KeyAction::SkipCinematic) && !is_menu_open) is_skipping = true;
	}
	else if (!is_menu_open)
	{
		move_camera(event_handler, seconds);
		give_commands(event_handler);
	}
	run_ticks(seconds);
	if (mission) mission->animate(get_world(), camera, seconds * float(speed), is_stopped());
	hovered_order = !is_menu_open && !is_watching() && !building_tech && !is_choosing_ability_target && !target_order && !cheats.get_creation() && !selection_start && can_command() && !ImGui::GetIO().WantCaptureMouse ? find_order(mouse_position) : FoundOrder();
	fog.animate(seconds);
	sound_player.update();
	music_box.set_mood(sounds.get_mood());
	update_instances(is_stopped() || is_starved ? 0.0f : seconds * float(speed));
}

sim::PlayerId GameView::get_player() const
{
	if (match.human) return *match.human;
	return selection.empty() ? sim::PlayerId(std::min<std::size_t>(1, get_world().get_players().size() - 1)) : get_world().get_entities()[selection[0]].player;
}

void GameView::give_command(sim::Command command)
{
	sounds.play_order(get_world(), get_world().get_entities()[selection[0]]);
	pending_commands.push_back(std::move(command));
}

bool GameView::can_command() const
{
	return !selection.empty() && get_world().get_entities()[selection[0]].player == get_player();
}

void GameView::move_camera(const vkte::EventHandler& event_handler, float seconds)
{
	const auto get_direction = [&](KeyAction positive, KeyAction negative) { return float(keys.is_down(positive)) - float(keys.is_down(negative)); };
	const glm::vec2 direction(get_direction(KeyAction::MoveRight, KeyAction::MoveLeft), get_direction(KeyAction::MoveUp, KeyAction::MoveDown));
	camera.move(direction * (seconds * move_per_second));
	if (keys.is_down(KeyAction::DragCamera))
	{
		const vkte::MouseVector motion = event_handler.get_mouse_motion();
		camera.move(glm::vec2(-motion.x, motion.y) * move_per_pixel);
	}
	if (options.moves_at_edges() && is_mouse_known && (mouse_window || InputScript::is_prepared()))
	{
		const glm::vec2 size = get_window_size();
		const glm::vec2 edge(float(mouse_position.x >= size.x - edge_width) - float(mouse_position.x < edge_width), float(mouse_position.y < edge_width) - float(mouse_position.y >= size.y - edge_width));
		camera.move(edge * (seconds * move_per_second));
	}
	camera.zoom(event_handler.get_mouse_wheel_motion().y);
	if (keys.was_pressed(KeyAction::ShowAll)) camera.show_all();
	if (keys.was_pressed(KeyAction::LastAttack))
	{
		if (const std::optional<glm::vec2> attack = sounds.get_last_attack()) camera.look_at(*attack);
		else show_message("Nobody has attacked you yet");
	}
}

void GameView::keep_mouse(bool is_kept)
{
	// not in a window behind others, and a script has a mouse of its own
	SDL_Window* const window = is_kept && !InputScript::is_prepared() ? SDL_GetKeyboardFocus() : nullptr;
	if (window == mouse_window) return;
	if (mouse_window) SDL_SetWindowMouseGrab(mouse_window, false);
	mouse_window = window && SDL_SetWindowMouseGrab(window, true) ? window : nullptr;
}

void GameView::set_formation(sim::Formation new_formation)
{
	const bool has_new_places = new_formation.keeps_pace == formation.keeps_pace;
	formation = new_formation;
	if (!can_command()) return;
	const sim::World& world = get_world();
	// ships and helicopters have places of their own, and so has who does something else
	std::map<std::pair<sim::Medium, sim::Order>, std::vector<sim::EntityId>> parts;
	for (const sim::EntityId id : selection)
	{
		const sim::Entity& entity = world.get_entities()[id];
		const sim::EntityType& type = world.get_type(entity);
		if (entity.player != get_player() || type.speed == sim::Fixed() || type.is_plane || entity.guarded || !entity.orders.empty()) continue;
		const bool is_on_way = entity.is_moving && (entity.order == sim::Order::Move || entity.order == sim::Order::AttackMove);
		if (is_on_way || (entity.order == sim::Order::Idle && has_new_places)) parts[{type.medium, entity.order}].push_back(id);
	}
	for (const auto& [kind, group] : parts)
	{
		if (group.size() < 2) continue;
		const bool is_idle = kind.second == sim::Order::Idle;
		const float count = float(group.size());
		glm::vec2 position(0.0f);
		glm::vec2 goal(0.0f);
		glm::vec2 facing(0.0f);
		std::vector<sim::Fixed> radii;
		for (const sim::EntityId id : group)
		{
			const sim::Entity& entity = world.get_entities()[id];
			position += to_vec2(entity.position) / count;
			goal += to_vec2(is_idle ? entity.position : entity.destination) / count;
			const auto direction = formation_directions.find(id);
			facing += direction == formation_directions.end() ? to_vec2(entity.facing) : direction->second;
			radii.push_back(world.get_type(entity).radius);
		}
		glm::vec2 forward = is_idle ? facing : goal - position;
		// they look in all directions, or have almost arrived
		if (glm::length(forward) < 0.1f) forward = to_vec2(world.get_entities()[group[0]].facing);
		forward = glm::normalize(forward + glm::vec2(1e-6f, 0.0f));
		for (const sim::EntityId id : group) formation_directions[id] = forward;
		// The target is where the middle of the first row goes, so it is ahead of the middle of all.
		glm::vec2 middle(0.0f);
		float extent = 0.0f;
		for (const std::vector<sim::Vec2>& row : sim::make_formation(nullptr, {.goal = {}, .forward = to_sim(forward), .formation = formation, .kind = sim::Terrain::Land}, radii))
		{
			for (const sim::Vec2 place : row)
			{
				middle += to_vec2(place) / count;
				extent = std::max(extent, glm::length(to_vec2(place)));
			}
		}
		// Those who stand in different places of the map aren't called together.
		constexpr float max_distance = 10.0f;
		if (is_idle && std::ranges::any_of(group, [&](sim::EntityId id) { return glm::distance(to_vec2(world.get_entities()[id].position), position) > max_distance + extent; })) continue;
		// never quite where they are, as the direction to it is where they look
		constexpr float min_step = 0.05f;
		const glm::vec2 target = goal + forward * std::max(-glm::dot(middle, forward), min_step);
		give_command(sim::MoveCommand{.player = get_player(), .entities = group, .target = to_sim(target), .attacks = kind.second == sim::Order::AttackMove, .formation = formation});
	}
}

void GameView::remember_direction(std::span<const sim::EntityId> group, glm::vec2 target)
{
	if (group.empty()) return;
	glm::vec2 position(0.0f);
	for (const sim::EntityId id : group) position += to_vec2(get_world().get_entities()[id].position) / float(group.size());
	if (glm::distance(target, position) < 0.1f) return;
	for (const sim::EntityId id : group) formation_directions[id] = glm::normalize(target - position);
}

void GameView::find_healed()
{
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	const std::size_t known_count = healths.size();
	healths.resize(entities.size());
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		const uint32_t full_hit_points = world.get_type(entities[i]).hit_points;
		Health& health = healths[i];
		if (i < known_count && entities[i].hit_points > health.hit_points && full_hit_points == health.full_hit_points) health.last_healed_tick = world.get_tick_count();
		health.hit_points = entities[i].hit_points;
		health.full_hit_points = full_hit_points;
	}
}

glm::vec3 GameView::get_healing_tint(std::size_t entity) const
{
	constexpr glm::vec3 healing_tint(0.7f, 1.7f, 0.75f);
	// they are healed once per second
	constexpr float seconds_per_pulse = 1.0f;
	constexpr float seconds_shown = 1.5f;
	constexpr float seconds_to_fade = 0.5f;
	if (entity >= healths.size() || !healths[entity].last_healed_tick) return glm::vec3(1.0f);
	const float seconds = float(get_world().get_tick_count() - *healths[entity].last_healed_tick) / float(sim::ticks_per_second) + tick_seconds;
	if (seconds >= seconds_shown) return glm::vec3(1.0f);
	const float pulse = 0.5f - 0.5f * std::cos(elapsed_seconds / seconds_per_pulse * glm::two_pi<float>());
	return glm::mix(glm::vec3(1.0f), healing_tint, pulse * std::min((seconds_shown - seconds) / seconds_to_fade, 1.0f));
}

void GameView::give_commands(const vkte::EventHandler& event_handler)
{
	if (keys.was_pressed(KeyAction::Pause)) toggle_pause();
	if (keys.was_pressed(KeyAction::Faster)) change_speed(std::min(speed * 2, max_speed));
	if (keys.was_pressed(KeyAction::Slower)) change_speed(std::max(speed / 2, 1));
	if (net && keys.was_pressed(KeyAction::SkipCinematic)) chat.open();

	if (keys.was_pressed(KeyAction::IdleCitizen)) select_idle_worker();
	// a replay has its own commands
	if (keys.was_pressed(KeyAction::Cheats) && !start.replay && !is_net_game) cheats.toggle();

	const bool is_shift_down = keys.is_down(KeyAction::Add);
	for (std::size_t i = 0; i < groups.size(); i++)
	{
		if (!keys.was_pressed(KeyAction(std::size_t(KeyAction::Group0) + i))) continue;
		if (keys.is_down(KeyAction::SetGroup)) groups[i] = selection;
		else if (is_shift_down)
		{
			for (const sim::EntityId id : selection)
			{
				if (!std::ranges::contains(groups[i], id)) groups[i].push_back(id);
			}
		}
		else select_group(i);
	}

	if (const std::optional<CheatWindow::Creation> creation = cheats.get_creation())
	{
		stop_placing();
		if (event_handler.was_key_pressed(vkte::Key::MouseRight)) cheats.stop_creating();
		else if (event_handler.was_key_pressed(vkte::Key::MouseLeft))
		{
			if (const std::optional<glm::vec2> ground = find_ground(mouse_position)) pending_commands.push_back(sim::CheatCommand{.player = get_player(), .cheat = sim::Cheat::Create, .target = creation->owner, .value = creation->type, .position = to_sim(*ground)});
		}
		return;
	}
	if (building_tech)
	{
		if (event_handler.was_key_pressed(vkte::Key::MouseRight))
		{
			stop_placing();
		}
		else if (is_placing_wall())
		{
			if (event_handler.was_key_pressed(vkte::Key::MouseLeft)) wall_start = find_ground(mouse_position);
			if (event_handler.was_key_released(vkte::Key::MouseLeft) && wall_start)
			{
				place_wall();
				wall_start.reset();
				if (!is_shift_down) building_tech.reset();
			}
		}
		else if (event_handler.was_key_pressed(vkte::Key::MouseLeft)) place_building(is_shift_down);
		else if (!is_placing_gate() && !is_placing_bridge() && keys.was_pressed(KeyAction::TurnGate)) building_direction = (building_direction + 1) % sim::World::building_direction_count;
		else if (is_placing_bridge() && keys.was_pressed(KeyAction::TurnGate))
		{
			// only those that go over this water
			const std::optional<BridgePlace> current = find_bridge_place();
			const uint32_t first = current ? current->direction : 0;
			for (uint32_t i = 1; i <= sim::World::bridge_direction_count; i++)
			{
				gate_direction = (first + i) % sim::World::bridge_direction_count;
				if (find_bridge_place()) break;
			}
		}
		else if (is_placing_gate() && keys.was_pressed(KeyAction::TurnGate))
		{
			const std::optional<GatePlace> gate = find_gate_place();
			gate_direction = ((gate ? gate->direction : 0) + 1) % sim::World::gate_direction_count;
		}
		return;
	}
	if (is_choosing_ability_target)
	{
		if (event_handler.was_key_pressed(vkte::Key::MouseRight) || !can_command()) stop_placing();
		else if (event_handler.was_key_pressed(vkte::Key::MouseLeft))
		{
			if (const std::optional<glm::vec2> ground = find_ground(mouse_position)) chosen_power ? use_power(*ground) : use_ability(*ground);
		}
		return;
	}
	if (target_order)
	{
		if (event_handler.was_key_pressed(vkte::Key::MouseRight) || !can_command())
		{
			stop_placing();
			return;
		}
		if (event_handler.was_key_pressed(vkte::Key::MouseLeft))
		{
			if (const std::optional<glm::vec2> ground = find_ground(mouse_position))
			{
				const std::optional<sim::EntityId> target = target_order == TargetOrder::Guard ? find_guarded(mouse_position) : find_order(mouse_position).target;
				give_target_order(*ground, target, is_shift_down);
			}
			return;
		}
	}
	else if (event_handler.was_key_pressed(vkte::Key::MouseLeft)) selection_start = mouse_position;
	if (event_handler.was_key_released(vkte::Key::MouseLeft) && selection_start)
	{
		select(*selection_start, mouse_position, is_shift_down);
		selection_start.reset();
		const bool is_again = elapsed_seconds - last_click_time < double_click_seconds && glm::length(mouse_position - last_click) < min_box_size;
		last_click = mouse_position;
		last_click_time = elapsed_seconds;
		if (is_again) select_same_kind();
		if (!selection.empty()) sounds.play_selection(get_world(), get_world().get_entities()[selection[0]]);
	}
	if (!can_command())
	{
		destruction_start.reset();
		return;
	}
	if (event_handler.was_key_pressed(vkte::Key::MouseRight))
	{
		hud.close_group();
		give_order(mouse_position, is_shift_down);
	}
	// the keys mean other things for buildings and while one is chosen
	if (!hud.has_open_group() && get_world().get_type(get_world().get_entities()[selection[0]]).speed > sim::Fixed()) give_unit_orders(is_shift_down);
	if (keys.was_pressed(KeyAction::Ability) && !hud.has_open_group())
	{
		if (const std::optional<glm::vec2> ground = find_ground(mouse_position)) use_ability(*ground);
	}
	// held for a while, so that it doesn't happen by accident
	if (keys.was_pressed(KeyAction::Destroy)) destruction_start = elapsed_seconds;
	if (!keys.is_down(KeyAction::Destroy)) destruction_start.reset();
	if (destruction_start && elapsed_seconds - *destruction_start >= destruction_seconds)
	{
		destruction_start.reset();
		pending_commands.push_back(sim::DestroyCommand{.player = get_player(), .entities = selection});
	}
	constexpr std::array<std::pair<KeyAction, sim::Stance>, 3> stances{{{KeyAction::Aggressive, sim::Stance::Aggressive}, {KeyAction::Guard, sim::Stance::Guard}, {KeyAction::Peaceful, sim::Stance::Peaceful}}};
	for (const auto& [action, stance] : stances)
	{
		if (keys.was_pressed(action)) pending_commands.push_back(sim::StanceCommand{.player = get_player(), .entities = selection, .stance = stance});
	}
}

void GameView::select_group(std::size_t index)
{
	if (groups[index].empty()) return;
	const bool is_again = last_group == index && elapsed_seconds - last_group_time < double_click_seconds;
	last_group = index;
	last_group_time = elapsed_seconds;
	selection = groups[index];
	remove_dead_from_selection();
	if (is_again && !selection.empty()) camera.look_at(to_vec2(get_world().get_entities()[selection[0]].position));
}

// Those that can be given with a key. Citizens have others for buildings.
void GameView::give_unit_orders(bool is_queued)
{
	const sim::World& world = get_world();
	const sim::EntityType& type = world.get_type(world.get_entities()[selection[0]]);
	const auto choose = [&](TargetOrder order)
	{
		stop_placing();
		target_order = order;
	};
	if (keys.was_pressed(KeyAction::Unload))
	{
		if (const std::optional<glm::vec2> ground = find_ground(mouse_position)) unload(to_sim(*ground), is_queued);
	}
	if (keys.was_pressed(KeyAction::Move)) choose(TargetOrder::Move);
	if (keys.was_pressed(KeyAction::Stop))
	{
		stop_placing();
		pending_commands.push_back(sim::StopCommand{.player = get_player(), .entities = selection});
	}
	if (type.is_worker) return;
	if (keys.was_pressed(KeyAction::Patrol)) choose(TargetOrder::Patrol);
	if (std::ranges::none_of(selection, [&](sim::EntityId id) { return world.get_type(world.get_entities()[id]).damage > 0; })) return;
	if (keys.was_pressed(KeyAction::AttackMove)) choose(TargetOrder::AttackMove);
	if (type.is_plane) return;
	if (keys.was_pressed(KeyAction::GuardTarget)) choose(TargetOrder::Guard);
	if (keys.was_pressed(KeyAction::Scout)) give_command(sim::ScoutCommand{.player = get_player(), .entities = selection, .is_queued = is_queued});
	if (keys.was_pressed(KeyAction::HoldPosition))
	{
		pending_commands.push_back(sim::StopCommand{.player = get_player(), .entities = selection});
		pending_commands.push_back(sim::StanceCommand{.player = get_player(), .entities = selection, .stance = sim::Stance::Hold});
	}
}

std::optional<sim::EntityId> GameView::find_guarded(glm::vec2 window_position) const
{
	const sim::World& world = get_world();
	return find_entity_at(window_position, [&](sim::EntityId id)
	{
		const sim::Entity& entity = world.get_entities()[id];
		return entity.player != 0 && world.shares_sight(entity.player, get_player()) && !std::ranges::contains(selection, id);
	});
}

void GameView::give_target_order(glm::vec2 ground, std::optional<sim::EntityId> target, bool is_queued)
{
	const TargetOrder order = *target_order;
	// with Shift, more can follow
	if (!is_queued) stop_placing();
	const sim::World& world = get_world();
	const bool is_enemy = target && world.are_enemies(get_player(), world.get_entities()[*target].player);
	switch (order)
	{
	case TargetOrder::Guard:
		if (!target)
		{
			show_message("Click on a unit or building of your team");
			return;
		}
		give_command(sim::GuardCommand{.player = get_player(), .entities = selection, .target = *target, .is_queued = is_queued});
		confirm(to_vec2(world.get_entities()[*target].position), Pointer::Board);
		return;
	case TargetOrder::AttackMove:
		if (is_enemy)
		{
			give_command(sim::InteractCommand{.player = get_player(), .entities = selection, .target = *target, .is_queued = is_queued});
			confirm(to_vec2(world.get_entities()[*target].position), Pointer::Attack);
			return;
		}
		break;
	default: break;
	}
	remember_direction(selection, ground);
	give_command(sim::MoveCommand{.player = get_player(), .entities = selection, .target = to_sim(ground), .attacks = order == TargetOrder::AttackMove, .patrols = order == TargetOrder::Patrol, .is_queued = is_queued, .formation = formation});
	confirm(ground, order == TargetOrder::Move ? Pointer::Normal : Pointer::AttackMove);
}

std::optional<sim::EntityId> GameView::find_rally_target(glm::vec2 window_position) const
{
	const sim::World& world = get_world();
	return find_entity_at(window_position, [&](sim::EntityId id)
	{
		const sim::Entity& entity = world.get_entities()[id];
		const sim::EntityType& type = world.get_type(entity);
		if (std::ranges::contains(selection, id)) return false;
		if (entity.player == get_player()) return type.resource.has_value() || type.capacity > 0 || (type.is_building && (entity.ticks_to_build > 0 || entity.hit_points < type.hit_points));
		return entity.player == 0 && type.resource.has_value();
	});
}

std::optional<GameView::FoundOrder> GameView::find_target_order(sim::EntityId target_id) const
{
	const sim::World& world = get_world();
	const sim::PlayerId player = get_player();
	const std::span<const sim::Entity> entities = world.get_entities();
	const sim::Entity& target = entities[target_id];
	const sim::EntityType& type = world.get_type(target);
	if (world.are_enemies(player, target.player))
	{
		if (type.hit_points == 0) return std::nullopt;
		std::optional<Pointer> pointer;
		for (const sim::EntityId id : selection)
		{
			if (!world.can_attack(entities[id], target)) continue;
			if (!world.get_type(entities[id]).converts) return FoundOrder{.pointer = Pointer::Attack, .target = target_id, .problem = {}};
			pointer = Pointer::Convert;
		}
		if (pointer) return FoundOrder{.pointer = *pointer, .target = target_id, .problem = {}};
		return FoundOrder{.pointer = Pointer::Invalid, .target = target_id, .problem = "They can't attack that"};
	}
	// the most useful one that any of them can do
	std::optional<FoundOrder> best;
	for (const sim::EntityId id : selection)
	{
		const sim::Entity& entity = entities[id];
		const sim::EntityType& own_type = world.get_type(entity);
		if (target.player == player && type.capacity > 0 && own_type.medium == sim::Medium::Land && id != target_id)
		{
			if (target.passengers.size() < type.capacity) return FoundOrder{.pointer = Pointer::Board, .target = target_id, .problem = {}};
			best = FoundOrder{.pointer = Pointer::Invalid, .target = target_id, .problem = "It is full"};
		}
		if (own_type.is_plane && target.player == player && type.hangar_capacity > 0 && target.ticks_to_build == 0) return FoundOrder{.pointer = Pointer::Board, .target = target_id, .problem = {}};
		if (own_type.gold_per_trip > 0 && world.can_trade_at(entity, target))
		{
			if (world.find_trade_partner(entity, target_id)) return FoundOrder{.pointer = Pointer::Gather, .target = target_id, .problem = {}};
			best = FoundOrder{.pointer = Pointer::Invalid, .target = target_id, .problem = "There has to be another market that is farther away, of you or an ally"};
			continue;
		}
		if (!own_type.is_worker && world.can_hurt(entity, target)) return FoundOrder{.pointer = Pointer::Attack, .target = target_id, .problem = {}};
		if (!own_type.is_worker) continue;
		const bool is_own_building = target.player == player && type.is_building;
		if (is_own_building && (target.ticks_to_build > 0 || target.hit_points < type.hit_points)) return FoundOrder{.pointer = Pointer::Build, .target = target_id, .problem = {}};
		const bool is_source = type.resource && (target.player == player || target.player == 0) && (type.medium == sim::Medium::Water) == (own_type.medium == sim::Medium::Water);
		const bool is_storage = is_own_building && entity.carried_amount > 0 && entity.carried_resource && type.accepts[std::size_t(*entity.carried_resource)];
		if (is_source && !is_storage && !world.has_room_for_worker(target_id, id))
		{
			if (!best) best = FoundOrder{.pointer = Pointer::Invalid, .target = target_id, .problem = type.max_workers == 1 ? std::string("Somebody already works there") : std::format("Only {} citizens can work there", type.max_workers)};
			continue;
		}
		if (is_source || is_storage) return FoundOrder{.pointer = Pointer::Gather, .target = target_id, .problem = {}};
	}
	return best;
}

GameView::FoundOrder GameView::find_order(glm::vec2 window_position) const
{
	const sim::EntityType& type = get_world().get_type(get_world().get_entities()[selection[0]]);
	if (type.is_building)
	{
		const std::optional<sim::EntityId> target = find_rally_target(window_position);
		if (!target) return {};
		const sim::EntityType& target_type = get_world().get_type(get_world().get_entities()[*target]);
		return {.pointer = target_type.capacity > 0 ? Pointer::Board : target_type.resource && get_world().get_entities()[*target].ticks_to_build == 0 ? Pointer::Gather : Pointer::Build, .target = target, .problem = {}};
	}
	// others may stand in front of it
	if (const std::optional<sim::EntityId> target = find_entity_at(window_position, [&](sim::EntityId id) { return find_target_order(id).has_value(); })) return *find_target_order(*target);
	const std::optional<glm::vec2> ground = find_ground(window_position);
	if (ground && is_landing(*ground)) return {.pointer = Pointer::Unload, .target = {}, .problem = {}};
	return {.pointer = Pointer::Normal, .target = {}, .problem = {}};
}

void GameView::give_order(glm::vec2 window_position, bool is_queued)
{
	const std::optional<glm::vec2> ground = find_ground(window_position);
	if (!ground) return;
	const FoundOrder order = find_order(window_position);
	if (!order.target || get_world().get_type(get_world().get_entities()[selection[0]]).is_building)
	{
		give_ground_order(*ground, is_queued, order.target);
		return;
	}
	if (order.pointer == Pointer::Invalid)
	{
		show_message(order.problem);
		return;
	}
	give_command(sim::InteractCommand{.player = get_player(), .entities = selection, .target = *order.target, .is_queued = is_queued});
	confirm(to_vec2(get_world().get_entities()[*order.target].position), order.pointer);
}

// ships only go to the land to put their passengers there
bool GameView::is_landing(glm::vec2 ground) const
{
	const sim::World& world = get_world();
	const std::optional<sim::CellIndex> cell = world.get_grid().find_cell(to_sim(ground));
	return cell && world.get_grid().get_terrain(*cell) == sim::Terrain::Land && world.get_type(world.get_entities()[selection[0]]).medium == sim::Medium::Water && std::ranges::any_of(selection, [&](sim::EntityId id) { return !world.get_entities()[id].passengers.empty() && world.get_type(world.get_entities()[id]).capacity > 0; });
}

void GameView::give_ground_order(glm::vec2 ground, bool is_queued, std::optional<sim::EntityId> rally_target)
{
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	if (world.get_type(entities[selection[0]]).is_building)
	{
		sounds.play_order(world, entities[selection[0]]);
		const sim::Vec2 place = rally_target ? entities[*rally_target].position : to_sim(ground);
		for (const sim::EntityId id : selection) pending_commands.push_back(sim::RallyCommand{.player = get_player(), .building = id, .target = place, .target_entity = rally_target.value_or(sim::no_entity)});
		confirm(to_vec2(place), rally_target ? hovered_order.pointer : Pointer::Normal);
		return;
	}
	if (is_landing(ground) && unload(to_sim(ground), is_queued)) return;
	remember_direction(selection, ground);
	give_command(sim::MoveCommand{.player = get_player(), .entities = selection, .target = to_sim(ground), .is_queued = is_queued, .formation = formation});
	confirm(ground, Pointer::Normal);
}

bool GameView::unload(sim::Vec2 target, bool is_queued)
{
	const auto has_passengers = [&](sim::EntityId id) { return !get_world().get_entities()[id].passengers.empty() && get_world().get_type(get_world().get_entities()[id]).capacity > 0; };
	if (std::ranges::none_of(selection, has_passengers)) return false;
	give_command(sim::UnloadCommand{.player = get_player(), .entities = selection, .target = target, .is_queued = is_queued});
	confirm(to_vec2(target), Pointer::Unload);
	return true;
}

std::optional<sim::Vec2> GameView::find_building_place() const
{
	const std::optional<glm::vec2> ground = find_ground(mouse_position);
	if (!ground || !building_tech) return std::nullopt;
	if (is_placing_gate())
	{
		const std::optional<GatePlace> gate = find_gate_place();
		return gate ? std::optional(gate->position) : std::nullopt;
	}
	if (is_placing_bridge()) return to_sim(*ground);
	return sim::World::align_building(get_world().get_rules().types[*rules.rules.techs[*building_tech].type], to_sim(*ground));
}

bool GameView::is_placing_wall() const
{
	if (!building_tech) return false;
	const uint32_t type = *rules.rules.techs[*building_tech].type;
	return ui.get_data().second_game ? rules.rules.types[type].is_wall || rules.rules.types[type].is_road : ui.get_data().objects[type].name.contains("Wall");
}

bool GameView::is_placing_road() const
{
	return building_tech && rules.rules.types[*rules.rules.techs[*building_tech].type].is_road;
}

bool GameView::is_placing_gate() const
{
	return building_tech && get_world().get_rules().types[*rules.rules.techs[*building_tech].type].is_gate;
}

bool GameView::is_placing_bridge() const
{
	return building_tech && rules.rules.types[*rules.rules.techs[*building_tech].type].is_bridge;
}

std::optional<GameView::BridgePlace> GameView::find_bridge_place() const
{
	const std::optional<glm::vec2> ground = find_ground(mouse_position);
	if (!ground) return std::nullopt;
	std::optional<BridgePlace> best;
	for (uint32_t direction = 0; direction < sim::World::bridge_direction_count; direction++)
	{
		if (gate_direction && direction != *gate_direction) continue;
		const std::optional<sim::World::Bridge> bridge = get_world().find_bridge(to_sim(*ground), direction);
		if (!bridge) continue;
		const BridgePlace place{.position = to_sim(*ground), .direction = direction, .bridge = *bridge, .fits = get_world().can_build_bridge(*bridge)};
		if (!best || std::pair(!place.fits, sim::get_length(bridge->span)) < std::pair(!best->fits, sim::get_length(best->bridge.span))) best = place;
	}
	return best;
}

std::pair<float, float> GameView::get_bridge_heights(glm::vec2 middle, glm::vec2 span) const
{
	// above the water, even if the banks are flat
	constexpr float min_height = 0.3f;
	return {std::max(get_ground_height(middle - span), min_height), std::max(get_ground_height(middle + span), min_height)};
}

std::vector<render::ModelInstance> GameView::make_bridge(uint32_t type, glm::vec2 middle, glm::vec2 span, float built) const
{
	std::vector<render::ModelInstance> parts;
	const std::vector<formats::ObjectEntry>& objects = ui.get_data().objects;
	std::size_t version = 0;
	while (version < type && objects[type - version - 1].name == objects[type].name) version++;
	const float length = 2.0f * glm::length(span);
	if (version >= bridge_models.size() || length <= 0.0f) return parts;
	constexpr float model_length = 100.0f;
	constexpr float scale = 0.0145f;
	// their deck has to be as wide as the way over it in the simulation
	constexpr float side_scale = 0.024f;
	const int count = std::max(int(std::round(length / (model_length * scale))), 2);
	const glm::vec2 way = span * 2.0f / length;
	const auto [lower, upper] = get_bridge_heights(middle, span);
	const auto get_point = [&](float part) { return glm::vec3(middle + span * (2.0f * part - 1.0f), glm::mix(lower, upper, part)); };
	for (int i = 0; i < count; i++)
	{
		// it grows from both banks
		const float place = (float(i) + 0.5f) / float(count);
		if (std::min(place, 1.0f - place) > std::max(0.5f * built, 0.5f / float(count) + 0.001f)) continue;
		const glm::vec3 from = get_point(float(i) / float(count));
		const glm::vec3 end = get_point(float(i + 1) / float(count));
		// the last one is turned around
		const float turn = i == count - 1 ? -1.0f : 1.0f;
		const glm::mat4 transform(glm::vec4(way.y * side_scale * turn, -way.x * side_scale * turn, 0.0f, 0.0f), glm::vec4((end - from) / model_length * turn, 0.0f), glm::vec4(0.0f, 0.0f, scale, 0.0f), glm::vec4((from + end) / 2.0f, 1.0f));
		const bool is_end = i == 0 || i == count - 1;
		parts.push_back({.model_index = is_end ? bridge_models[version].end : bridge_models[version].middle, .transform = transform, .layer = render::ModelLayer::Building});
	}
	return parts;
}

// where it fits best into the walls around the mouse
std::optional<GameView::GatePlace> GameView::find_gate_place() const
{
	const std::optional<glm::vec2> ground = find_ground(mouse_position);
	if (!ground) return std::nullopt;
	const sim::EntityType& type = get_world().get_rules().types[*rules.rules.techs[*building_tech].type];
	const sim::Vec2 mouse_cell = sim::World::align_building(type, to_sim(*ground));
	const auto has_wall = [&](sim::Vec2 cell)
	{
		const int64_t x = cell.x.floor();
		const int64_t y = cell.y.floor();
		return x >= 0 && y >= 0 && x < terrain.size && y < terrain.size && wall_cells[std::size_t(y) * terrain.size + std::size_t(x)];
	};
	std::optional<GatePlace> best;
	int highest_score = -1;
	for (uint32_t direction = 0; direction < sim::World::gate_direction_count; direction++)
	{
		if (gate_direction && direction != *gate_direction) continue;
		const sim::Vec2 step = sim::World::get_gate_cells({}, direction)[1];
		// the mouse is in the passage if possible
		for (const int64_t offset : {1, 2, 0, 3})
		{
			const sim::Vec2 position = mouse_cell - step * sim::Fixed::from_int(offset);
			int score = get_world().can_build_gate(get_player(), type, position, direction) ? 100 : 0;
			for (const sim::Vec2 cell : sim::World::get_gate_cells(position, direction)) score += has_wall(cell) ? 2 : 0;
			score += has_wall(position - step) ? 1 : 0;
			score += has_wall(position + step * sim::Fixed::from_int(int64_t(sim::World::gate_length))) ? 1 : 0;
			if (score <= highest_score) continue;
			highest_score = score;
			best = GatePlace{.position = position, .direction = direction};
		}
	}
	return best;
}

std::vector<sim::Vec2> GameView::find_wall_places() const
{
	const std::optional<glm::vec2> end = find_ground(mouse_position);
	if (!end) return {};
	const glm::vec2 first = glm::floor(wall_start.value_or(*end));
	const glm::vec2 way = glm::floor(*end) - first;
	const int step_count = int(std::max(std::abs(way.x), std::abs(way.y)));
	std::vector<sim::Vec2> places;
	for (int i = 0; i <= std::min(step_count, max_wall_length); i++)
	{
		const glm::vec2 cell = first + glm::round(way * (step_count == 0 ? 0.0f : float(i) / float(step_count)));
		places.push_back(to_sim(cell + 0.5f));
	}
	return places;
}

void GameView::place_wall()
{
	if (!can_command()) return;
	bool is_first = true;
	uint32_t count = 0;
	const std::vector<sim::Vec2> places = find_wall_places();
	for (const sim::Vec2 place : places)
	{
		if (!can_place(place, count)) continue;
		count++;
		if (is_first) sounds.play_order(get_world(), get_world().get_entities()[selection[0]]);
		is_first = false;
		pending_commands.push_back(sim::BuildCommand{.player = get_player(), .entities = selection, .tech = *building_tech, .position = place, .is_queued = keys.is_down(KeyAction::Add)});
	}
	if (count > 0 || places.empty()) return;
	if (const std::optional<std::string> obstacle = find_obstacle(places.front(), 0)) show_message(*obstacle);
}

std::optional<std::string> GameView::find_obstacle(sim::Vec2 place, uint32_t earlier_count) const
{
	const sim::World& world = get_world();
	const sim::Tech& tech = rules.rules.techs[*building_tech];
	const sim::EntityType& type = get_world().get_rules().types[*tech.type];
	sim::Resources costs = world.get_costs(get_player(), tech);
	for (uint32_t& cost : costs) cost *= earlier_count + 1;
	if (!world.can_afford(get_player(), costs)) return describe_missing(world.get_players()[get_player()].resources, costs);
	if (type.is_bridge)
	{
		const std::optional<BridgePlace> bridge = find_bridge_place();
		if (!bridge) return "It has to go over water that isn't too wide, from one bank to the other";
		if (!bridge->fits) return "Something is in its way";
		const auto reaches = [&](sim::Vec2 end) { return std::ranges::any_of(selection, [&](sim::EntityId id) { return world.can_reach(world.get_entities()[id], end, 1); }); };
		if (!reaches(bridge->bridge.middle - bridge->bridge.span) && !reaches(bridge->bridge.middle + bridge->bridge.span)) return "Nobody can get there";
		if (world.check_territory(get_player(), type, bridge->bridge.middle) != sim::World::TerritoryCheck::Allowed) return "This territory belongs to somebody else";
		return std::nullopt;
	}
	const std::optional<GatePlace> gate = type.is_gate ? find_gate_place() : std::nullopt;
	const auto is_unknown = [&](sim::Vec2 cell) { return !world.get_grid().find_cell(cell) || !fog.is_explored(uint32_t(cell.x.floor()), uint32_t(cell.y.floor())); };
	if (is_unknown(place)) return "Nobody has been there yet";
	if (type.is_gate && gate && !world.can_build_gate(get_player(), type, place, gate->direction))
	{
		const std::string key = keys.get_name(KeyAction::TurnGate);
		return "There is no room for it" + (key.empty() ? "" : ". " + key + " turns it.");
	}
	if (!type.is_gate && !world.can_build_at(type, place, building_direction) && !world.can_replace_wall(get_player(), type, place)) return type.medium == sim::Medium::Water ? is_space ? "It has to be in space, next to a planet" : "It has to be in the water, next to the coast" : "There is no room for it";
	switch (world.check_territory(get_player(), type, place))
	{
	using enum sim::World::TerritoryCheck;
	case Allowed: break;
	case Foreign: return "This territory belongs to " + player_names[world.get_territory_owners()[*world.get_territory(place)]];
	case Unclaimed: return "Nobody owns this territory yet. A city center claims it.";
	case Held: return "An outpost of an enemy holds this territory";
	case Claimed: return "There can only be one city center in a territory";
	case Unclaimable: return "Nobody can build here";
	}
	if (std::ranges::none_of(selection, [&](sim::EntityId id) { return world.can_reach(world.get_entities()[id], place, type.size); })) return "Nobody can get there";
	return std::nullopt;
}

void GameView::use_ability(glm::vec2 target)
{
	const sim::World& world = get_world();
	const sim::Entity& first = world.get_entities()[selection[0]];
	is_choosing_ability_target = false;
	if (std::ranges::none_of(selection, [&](sim::EntityId id) { return world.can_use_ability(world.get_entities()[id]); })) return;
	const sim::Ability ability = world.get_type(first).skills.ability;
	pending_commands.push_back(sim::AbilityCommand{.player = get_player(), .entities = selection, .target = to_sim(target)});
	if (sim::has_target(ability)) confirm(target, ability == sim::Ability::LaunchMissile ? Pointer::Attack : Pointer::Unload);
}

void GameView::use_power(glm::vec2 target)
{
	const sim::World& world = get_world();
	const uint32_t power = *std::exchange(chosen_power, std::nullopt);
	is_choosing_ability_target = false;
	const sim::Vec2 place = to_sim(target);
	if (!world.can_use_power_at(get_player(), power, place))
	{
		const sim::Power::Kind kind = world.get_rules().powers[power].kind;
		const std::optional<sim::CellIndex> cell = world.get_grid().find_cell(place);
		const bool is_water = cell && world.get_grid().get_terrain(*cell) == sim::Terrain::Water;
		show_message(sim::needs_building(kind) ? "It needs a building of an enemy" : kind == sim::Power::Kind::Hurricane && !is_water ? "It has to start on the water" : kind == sim::Power::Kind::Volcano && is_water ? "It has to be on land" : "A temple protects this place");
		return;
	}
	pending_commands.push_back(sim::PowerCommand{.player = get_player(), .entities = selection, .power = power, .target = place});
	confirm(target, Pointer::Attack);
}

void GameView::stop_placing()
{
	building_tech.reset();
	target_order.reset();
	is_choosing_ability_target = false;
	chosen_power.reset();
	wall_start.reset();
	gate_direction.reset();
	building_direction = 0;
}

void GameView::find_walls()
{
	wall_cells.assign(std::size_t(terrain.size) * terrain.size, false);
	const std::span<const sim::Entity> entities = get_world().get_entities();
	for (const sim::Entity& entity : entities)
	{
		if (!entity.is_on_map() || entity.player == 0 || !get_world().get_type(entity).is_building || entity.type >= ui.get_data().objects.size()) continue;
		const std::string& name = ui.get_data().objects[entity.type].name;
		const bool is_in_wall = ui.get_data().second_game ? is_second_wall(entity.type) : name.contains("Wall") || name.contains("Gate") || name.contains("Tower");
		if (is_in_wall) wall_cells[std::size_t(entity.position.y.floor()) * terrain.size + std::size_t(entity.position.x.floor())] = true;
	}
}

void GameView::find_roads()
{
	const sim::World& world = get_world();
	const std::span<const sim::CellIndex> roads = world.get_roads();
	// cells, and whether there can be a road
	std::vector<std::pair<uint32_t, bool>> planned;
	if (rules.rules.types.size() > 0 && ui.get_data().second_game)
	{
		for (const sim::Entity& entity : world.get_entities())
		{
			if (entity.is_alive && world.get_type(entity).is_road && fog.is_visible(sim::EntityId(&entity - world.get_entities().data()))) planned.emplace_back(*world.get_grid().find_cell(entity.position), true);
		}
		if (is_placing_road())
		{
			uint32_t count = 0;
			for (const sim::Vec2 place : find_wall_places())
			{
				const std::optional<sim::CellIndex> cell = world.get_grid().find_cell(place);
				if (!cell || world.get_grid().is_road(*cell)) continue;
				const bool fits = can_place(place, count);
				if (fits) count++;
				planned.emplace_back(*cell, fits);
			}
		}
	}
	uint32_t epoch = 0;
	for (std::size_t i = 1; i < world.get_players().size(); i++) epoch = std::max(epoch, world.get_players()[i].epoch);
	std::tuple<std::size_t, std::vector<std::pair<uint32_t, bool>>, uint32_t> current(roads.size(), std::move(planned), epoch);
	if (current == known_roads) return;
	known_roads = std::move(current);

	std::vector<render::RoadCell> cells(std::size_t(terrain.size) * terrain.size);
	// the best roads that anybody can build by now
	constexpr uint32_t first_stone_epoch = 4;
	constexpr uint32_t first_modern_epoch = 9;
	const render::RoadStyle style = epoch >= first_modern_epoch ? render::RoadStyle::Modern : epoch >= first_stone_epoch ? render::RoadStyle::Stone : render::RoadStyle::Dirt;
	for (const uint32_t cell : match.scenario.terrain.paths) cells[cell] = {.is_road = true, .style = render::RoadStyle::Path};
	for (const auto& [cell, fits] : std::get<1>(known_roads)) cells[cell] = {.is_road = true, .style = style, .is_planned = true, .is_impossible = !fits};
	for (const sim::CellIndex cell : roads) cells[cell] = {.is_road = true, .style = style};

	// see RoadCell::links
	constexpr std::array<glm::ivec2, 8> directions{{{1, 0}, {0, 1}, {1, 1}, {-1, 1}, {-1, 0}, {0, -1}, {-1, -1}, {1, -1}}};
	const int size = int(terrain.size);
	const auto has_road = [&](glm::ivec2 cell) { return cell.x >= 0 && cell.y >= 0 && cell.x < size && cell.y < size && cells[std::size_t(cell.y) * terrain.size + std::size_t(cell.x)].is_road; };
	std::vector<std::size_t> used;
	for (std::size_t i = 0; i < cells.size(); i++)
	{
		if (!cells[i].is_road) continue;
		used.push_back(i);
		const glm::ivec2 cell(int(i % terrain.size), int(i / terrain.size));
		for (std::size_t link = 0; link < directions.size(); link++)
		{
			const glm::ivec2 direction = directions[link];
			if (!has_road(cell + direction)) continue;
			// around a corner, there is no shortcut
			if (direction.x != 0 && direction.y != 0 && (has_road(cell + glm::ivec2(direction.x, 0)) || has_road(cell + glm::ivec2(0, direction.y)))) continue;
			cells[i].links |= uint8_t(1u << link);
		}
	}
	// what goes on between two others bends less than the cells do
	constexpr int smoothing_steps = 4;
	for (int step = 0; step < smoothing_steps; step++)
	{
		std::vector<std::pair<std::size_t, glm::vec2>> changes;
		for (const std::size_t i : used)
		{
			if (std::popcount(cells[i].links) != 2) continue;
			glm::vec2 sum(0.0f);
			for (std::size_t link = 0; link < directions.size(); link++)
			{
				if ((cells[i].links & (1u << link)) == 0) continue;
				const std::size_t other = std::size_t(int64_t(i) + int64_t(directions[link].y) * size + directions[link].x);
				sum += glm::vec2(directions[link]) + cells[other].offset;
			}
			changes.emplace_back(i, glm::clamp((cells[i].offset + sum / 2.0f) / 2.0f, -0.45f, 0.45f));
		}
		for (const auto& [i, offset] : changes) cells[i].offset = offset;
	}
	packed_roads = render::pack_roads(terrain.size, cells);
}

bool GameView::is_second_wall(uint32_t type) const
{
	const sim::EntityType& rule = rules.rules.types[type];
	return ui.get_data().second_game && (rule.is_wall || rule.is_gate || rule.replaces_walls);
}

std::optional<uint32_t> GameView::find_second_wall_part(uint32_t type, std::string_view name) const
{
	// their versions come one after the other, in the same epochs
	const std::vector<formats::ObjectEntry>& objects = ui.get_data().objects;
	uint32_t version = 0;
	while (version < type && objects[type - version - 1].name == objects[type].name) version++;
	const auto part = std::ranges::find(objects, name, &formats::ObjectEntry::name);
	const std::size_t index = std::size_t(part - objects.begin()) + version;
	return index < objects.size() && objects[index].name == name ? std::optional(uint32_t(index)) : std::nullopt;
}

std::vector<render::ModelInstance> GameView::make_second_wall(uint32_t type, sim::PlayerId player, glm::ivec2 cell, const std::function<bool(glm::ivec2)>& has_wall)
{
	const bool is_third = ui.get_data().second_game->is_third();
	const float segment_length = is_third ? 1.0f : 34.64f;
	constexpr std::array<glm::ivec2, 8> directions{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}}};
	std::vector<glm::ivec2> links;
	for (const glm::ivec2 direction : directions)
	{
		if (!has_wall(cell + direction)) continue;
		// around a corner, there is no shortcut
		const bool is_diagonal = direction.x != 0 && direction.y != 0;
		if (is_diagonal && (has_wall(cell + glm::ivec2(direction.x, 0)) || has_wall(cell + glm::ivec2(0, direction.y)))) continue;
		links.push_back(direction);
	}
	const sim::EntityType& rule = rules.rules.types[type];
	const std::string& name = ui.get_data().objects[type].name;
	const std::optional<uint32_t> segment = rule.is_wall ? std::optional(type) : find_second_wall_part(type, is_third ? name.substr(0, name.rfind('_')) : name.starts_with("Palisade") ? "Palisade" : "Wall");
	const std::optional<uint32_t> connector = rule.is_wall ? find_second_wall_part(type, name + (is_third ? "_connector" : "_Connector")) : rule.is_gate ? std::nullopt : std::optional(type);
	const uint32_t region = get_region(player);
	const glm::vec3 color = get_player_color(ui.get_data(), match.colors, player);
	const glm::vec2 center = glm::vec2(cell) + 0.5f;
	const auto get_ground = [&](glm::vec2 place) { return glm::vec3(place, std::max(get_height(place), 0.0f)); };
	std::vector<render::ModelInstance> parts;
	const auto add_segment = [&](glm::vec2 from, glm::vec2 to)
	{
		const std::optional<uint32_t> model = segment ? models.find(*segment, region) : std::nullopt;
		if (!model) return;
		const glm::vec3 lower = get_ground(from);
		const glm::vec3 upper = get_ground(to);
		const glm::vec2 way = glm::normalize(to - from);
		const float scale = ui.get_data().objects[*segment].scale;
		const glm::mat4 transform(glm::vec4(way.y * scale, -way.x * scale, 0.0f, 0.0f), glm::vec4((upper - lower) / segment_length, 0.0f), glm::vec4(0.0f, 0.0f, scale, 0.0f), glm::vec4((lower + upper) / 2.0f, 1.0f));
		parts.push_back({.model_index = *model, .transform = transform, .player_color = color, .layer = render::ModelLayer::Building});
	};
	if (rule.is_wall && links.size() == 2 && links[0] == -links[1])
	{
		const glm::vec2 half = glm::vec2(links[0]) / 2.0f;
		add_segment(center - half, center + half);
		return parts;
	}
	if (const std::optional<uint32_t> model = connector ? models.find(*connector, region) : std::nullopt)
	{
		const glm::mat4 transform = glm::scale(glm::translate(glm::mat4(1.0f), get_ground(center)), glm::vec3(ui.get_data().objects[*connector].scale));
		parts.push_back({.model_index = *model, .transform = transform, .player_color = color, .layer = render::ModelLayer::Building});
	}
	for (const glm::ivec2 link : links) add_segment(center, center + glm::vec2(link) / 2.0f);
	return parts;
}

std::optional<render::ModelInstance> GameView::make_second_gate(uint32_t type, sim::PlayerId player, glm::vec2 first, glm::vec2 last, float opening)
{
	const std::optional<uint32_t> model = models.find(type, get_region(player));
	if (!model) return std::nullopt;
	// it reaches half a cell beyond both ends
	const float gate_length = ui.get_data().second_game->is_third() ? 3.3f : 150.0f;
	const glm::vec2 margin = (last - first) / float(sim::World::gate_length - 1) * 0.55f;
	const auto get_ground = [&](glm::vec2 place) { return glm::vec3(place, std::max(get_height(place), 0.0f)); };
	const glm::vec3 lower = get_ground(first - margin);
	const glm::vec3 upper = get_ground(last + margin);
	const glm::vec2 way = glm::normalize(last - first);
	const float scale = ui.get_data().objects[type].scale;
	render::ModelInstance gate{.model_index = *model, .player_color = get_player_color(ui.get_data(), match.colors, player), .layer = render::ModelLayer::Building};
	gate.transform = glm::mat4(glm::vec4(way.y * scale, -way.x * scale, 0.0f, 0.0f), glm::vec4((upper - lower) / gate_length, 0.0f), glm::vec4(0.0f, 0.0f, scale, 0.0f), glm::vec4((lower + upper) / 2.0f, 1.0f));
	if (const formats::GraphicsEntry* const graphics = models.find_graphics(type))
	{
		const formats::GraphicsEntry::Animation& animation = graphics->animations[std::size_t(gate_action)];
		if (animation.seconds_per_frame > 0.0f)
		{
			const float frame = float(animation.first_frame) + opening * float(animation.last_frame - animation.first_frame);
			gate.frame = uint32_t(frame);
			gate.next_frame = std::min(gate.frame + 1, uint32_t(animation.last_frame));
			gate.frame_blend = frame - std::floor(frame);
		}
	}
	return gate;
}

std::vector<render::ModelInstance> GameView::draw_second_wall(const sim::Entity& entity, std::size_t id, float seconds)
{
	const sim::World& world = get_world();
	const sim::EntityType& type = world.get_type(entity);
	std::vector<render::ModelInstance> parts;
	const glm::ivec2 own_cell(glm::floor(to_vec2(entity.position)));
	const auto has_wall = [&](glm::ivec2 cell) { return cell.x >= 0 && cell.y >= 0 && cell.x < int(terrain.size) && cell.y < int(terrain.size) && wall_cells[std::size_t(cell.y) * terrain.size + std::size_t(cell.x)]; };
	if (!type.is_gate) parts = make_second_wall(entity.type, entity.player, own_cell, has_wall);
	else if (entity.gate_group && *entity.gate_group == id)
	{
		constexpr float seconds_to_open = 0.8f;
		float& opening = door_openings[id];
		const float goal = world.is_gate_open(entity) ? 1.0f : 0.0f;
		opening += std::clamp(goal - opening, -seconds / seconds_to_open, seconds / seconds_to_open);
		// the others are behind it
		const glm::vec2 first = to_vec2(entity.position);
		const glm::vec2 last = to_vec2(world.get_entities()[id + sim::World::gate_length - 1].position);
		if (const std::optional<render::ModelInstance> gate = make_second_gate(entity.type, entity.player, first, last, opening)) parts.push_back(*gate);
	}
	else if (const std::optional<uint32_t> model = models.find(entity.type, get_region(entity.player)))
	{
		// the first part draws all of the gate, but effects need to know where this one is
		parts.push_back({.model_index = *model, .transform = glm::scale(glm::translate(glm::mat4(1.0f), get_position(entity)), glm::vec3(0.0f))});
	}
	if (type.is_gate && entity.is_gate_tower)
	{
		// The gate itself reaches walls that go on straight ahead, but not those around a corner.
		const glm::ivec2 way(glm::sign(glm::round(to_vec2(entity.facing) * 2.0f)));
		const auto has_other_wall = [&](glm::ivec2 cell) { return cell != own_cell + way && cell != own_cell - way && has_wall(cell); };
		parts.append_range(make_second_wall(entity.type, entity.player, own_cell, has_other_wall));
	}
	const float built = entity.ticks_to_build == 0 ? 1.0f : glm::mix(min_built_height, 1.0f, 1.0f - float(entity.ticks_to_build) / float(entity.total_ticks_to_build));
	for (render::ModelInstance& part : parts)
	{
		part.transform = glm::scale(part.transform, glm::vec3(1.0f, 1.0f, built));
		part.brightness = fog.get_brightness(entity.position);
	}
	return parts;
}

std::pair<uint32_t, float> GameView::get_wall_look(int64_t x, int64_t y) const
{
	// in GraphicsEntry::alternative_looks
	constexpr uint32_t straight_look = 9;
	constexpr uint32_t diagonal_look = 10;
	constexpr uint32_t connector_look = 11;
	const auto has_wall = [&](int64_t dx, int64_t dy)
	{
		const int64_t other_x = x + dx;
		const int64_t other_y = y + dy;
		return other_x >= 0 && other_y >= 0 && other_x < terrain.size && other_y < terrain.size && wall_cells[std::size_t(other_y) * terrain.size + std::size_t(other_x)];
	};
	const auto goes_through = [&](int64_t dx, int64_t dy) { return has_wall(dx, dy) && has_wall(-dx, -dy); };
	if (goes_through(0, 1)) return {straight_look, 0.0f};
	if (goes_through(1, 0)) return {straight_look, 90.0f};
	if (goes_through(1, -1)) return {diagonal_look, 45.0f};
	if (goes_through(1, 1)) return {diagonal_look, 135.0f};
	return {connector_look, 0.0f};
}

std::pair<uint32_t, float> GameView::get_gate_look(sim::Vec2 facing, bool is_tower)
{
	const glm::vec2 way = to_vec2(facing);
	const bool is_diagonal = std::abs(way.x) > 0.1f && std::abs(way.y) > 0.1f;
	// nothing can be seen of what is between the towers but their doors
	return {!is_tower ? 11 : is_diagonal ? 10 : 9, glm::degrees(std::atan2(-way.x, way.y))};
}

void GameView::place_building(bool keeps_going)
{
	const std::optional<sim::Vec2> place = find_building_place();
	if (!place || !can_command()) return;
	if (const std::optional<std::string> obstacle = find_obstacle(*place, 0))
	{
		show_message(*obstacle);
		return;
	}
	confirm(to_vec2(*place), Pointer::Build);
	give_command(sim::BuildCommand{.player = get_player(), .entities = selection, .tech = *building_tech, .position = *place, .direction = is_placing_gate() ? find_gate_place()->direction : is_placing_bridge() ? find_bridge_place()->direction : building_direction, .is_queued = keeps_going});
	if (!keeps_going) stop_placing();
}

void GameView::resume(const sim::Replay& saved_game)
{
	std::size_t next_tick = 0;
	const uint64_t tick_count = saved_game.checkpoints.empty() ? 0 : saved_game.checkpoints.back().tick_count;
	auto checkpoint = saved_game.checkpoints.begin();
	const auto check = [&]
	{
		if (checkpoint == saved_game.checkpoints.end() || checkpoint->tick_count != get_world().get_tick_count()) return;
		if (checkpoint->hash != get_world().get_hash()) throw std::runtime_error("The game was saved by a different version, or with another copy of Empire Earth");
		++checkpoint;
	};
	check();
	for (uint64_t i = 0; i < tick_count; i++)
	{
		// they have to remember what they did; their commands are in the saved game
		for (ai::ComputerPlayer& computer : match.computers) computer.play(get_world());
		std::vector<sim::Command> commands;
		if (next_tick < saved_game.ticks.size() && saved_game.ticks[next_tick].index == i) commands = saved_game.ticks[next_tick++].commands;
		game->tick(std::move(commands));
		check();
		update_mission(false);
		if (i % ticks_between_fog_updates == 0) fog.update(get_world());
	}
	sounds.skip_to(get_world());
	effects.skip_to(get_world());
}

void GameView::draw_saved_games()
{
	const SavedGames::Result result = saved_games.draw();
	if (result.is_saving)
	{
		saved_games.write_game(game->get_replay());
		if (!saved_games.is_open())
		{
			show_message("The game is saved");
			is_menu_open = false;
		}
	}
	chosen_game = result.loaded_game;
}

// the next one after the last one, so that all of them can be visited
void GameView::send_citizens(sim::Resource resource, uint32_t count)
{
	const auto is_known = [&](const sim::Entity& entity) { return fog.is_explored(uint32_t(entity.position.x.floor()), uint32_t(entity.position.y.floor())); };
	// they only have their new work in the next tick
	std::vector<sim::InteractCommand> sent;
	while (sent.size() < count)
	{
		std::optional<sim::InteractCommand> command = assign_citizen(get_world(), get_player(), resource, is_known, sent);
		if (!command) break;
		sent.push_back(std::move(*command));
	}
	if (sent.empty()) show_message("No citizen can get more of that, or you know no place where there is any");
	pending_commands.insert(pending_commands.end(), sent.begin(), sent.end());
}

void GameView::watch_crowns()
{
	const std::span<const sim::World::CrownState> crowns = get_world().get_crowns();
	const bool is_first_look = crown_holders.empty();
	crown_holders.resize(crowns.size());
	for (std::size_t i = 0; i < crowns.size() && i < rules.crowns.size(); i++)
	{
		const sim::PlayerId holder = crowns[i].holder;
		const sim::PlayerId previous = std::exchange(crown_holders[i], holder);
		if (previous == holder || holder == 0 || is_first_look) continue;
		if (holder == get_player()) show_message(std::format("You have won the {}: {}", rules.crowns[i].name, rules.crowns[i].description));
		else show_message(std::format("{} has {} the {}", player_names[holder], previous == get_player() ? "taken" : "won", rules.crowns[i].name) + (previous == get_player() ? " from you" : ""));
	}
}

void GameView::select_idle_worker()
{
	const std::span<const sim::Entity> entities = get_world().get_entities();
	for (std::size_t i = 1; i <= entities.size(); i++)
	{
		const sim::EntityId id = sim::EntityId((last_idle_worker + i) % entities.size());
		const sim::Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.player != get_player() || entity.order != sim::Order::Idle || !get_world().get_type(entity).is_worker) continue;
		last_idle_worker = id;
		selection = {id};
		stop_placing();
		camera.look_at(to_vec2(entity.position));
		return;
	}
}

void GameView::keep_going(float seconds)
{
	if (!net) return;
	net->update();
	run_net_ticks(seconds);
}

void GameView::go_on_unseen(float seconds)
{
	run_ticks(seconds);
	sound_player.update();
}

bool GameView::is_worth_saving() const
{
	constexpr uint64_t min_ticks = 30 * uint64_t(sim::ticks_per_second);
	if (!match.human || start.replay || is_net_game || get_world().get_tick_count() < min_ticks) return false;
	if (mission)
	{
		const sim::ScriptState::Player& result = get_world().get_script_state().players[*match.human];
		return !result.has_won && !result.has_lost;
	}
	return !get_world().get_winner() && !get_world().get_players()[*match.human].is_defeated;
}

void GameView::toggle_pause()
{
	if (net) net->toggle_pause();
	else is_paused = !is_paused;
}

void GameView::change_speed(int new_speed)
{
	if (!net) speed = new_speed;
	else if (net->is_host()) net->set_speed(new_speed);
	else show_message("Only the host can change the speed");
}

std::vector<sim::Command> GameView::take_computer_commands()
{
	std::vector<sim::Command> commands;
	for (ai::ComputerPlayer& computer : match.computers)
	{
		for (sim::Command& command : computer.play(get_world())) commands.push_back(std::move(command));
	}
	return commands;
}

// Everybody runs the ticks that the host sends. The commands of whoever is here go to the host first, unless it is here.
void GameView::run_net_ticks(float seconds)
{
	// the newest there is
	net->update();
	is_paused = net->is_paused();
	speed = net->get_speed();
	// what has already arrived still counts
	const bool is_closed = net->is_closed();
	if (is_closed && net->get_waiting_tick_count() == 0) return;
	if (!net->is_host() && catch_up()) return;
	net->send_commands(net->is_host() ? std::vector<sim::Command>() : std::exchange(pending_commands, {}));
	const std::string waiting_text = net->get_waiting_text();
	waiting_seconds = waiting_text.empty() ? 0.0f : waiting_seconds + seconds;
	if (net->is_host())
	{
		for (const sim::PlayerId player : net->take_leavers()) replace_person(match, player, uint32_t(get_world().get_tick_count()));
		for (const sim::PlayerId player : net->take_returners()) return_person(match, player);
		if (net->take_difference())
		{
			// everybody has had the same commands, so this one is enough to look for the reason
			const std::filesystem::path path = start.save_directory.parent_path() / "difference.rep";
			try
			{
				save_replay(game->get_replay(), path.string());
				spdlog::error("The game of somebody differs. The replay is in {}", path.string());
			}
			catch (const std::exception& e)
			{
				spdlog::error("The game of somebody differs, and there is no replay: {}", e.what());
			}
		}
		is_starved = net->is_blocked();
		if (is_paused || is_starved) return;
		tick_seconds = std::min(tick_seconds + seconds * float(speed) * net->get_pace(), seconds_per_tick * float(max_ticks_per_frame));
		for (; tick_seconds >= seconds_per_tick; tick_seconds -= seconds_per_tick)
		{
			std::vector<sim::Command> commands = std::exchange(pending_commands, {});
			std::ranges::move(net->take_commands(), std::back_inserter(commands));
			std::ranges::move(take_computer_commands(), std::back_inserter(commands));
			net->send_tick(commands);
			run_tick(std::move(commands));
			net->report(get_world().get_tick_count(), [&] { return game->get_hash(); });
		}
		return;
	}
	const float passed = is_closed ? seconds_per_tick * float(max_ticks_per_frame) : pacer.advance(seconds, tick_seconds, net->get_waiting_tick_count(), uint32_t(speed));
	is_starved = pacer.is_starved() && !is_closed;
	// also those that are there wait until there are enough
	if (is_starved) return;
	tick_seconds = std::min(tick_seconds + passed, seconds_per_tick * float(max_ticks_per_frame));
	for (; tick_seconds >= seconds_per_tick; tick_seconds -= seconds_per_tick)
	{
		std::optional<std::vector<sim::Command>> commands = net->take_tick();
		if (!commands)
		{
			// everything stays where the last tick has brought it
			tick_seconds = seconds_per_tick;
			if (!is_paused) pacer.starve();
			is_starved = !is_paused;
			return;
		}
		run_tick(std::move(*commands));
		net->report(get_world().get_tick_count(), [&] { return game->get_hash(); });
	}
}

bool GameView::catch_up()
{
	// what comes after a short time without a connection is only run faster
	constexpr std::size_t min_ticks = 15 * std::size_t(sim::ticks_per_second);
	constexpr std::size_t ticks_left = std::size_t(sim::ticks_per_second);
	if (!is_catching_up && net->get_waiting_tick_count() < min_ticks) return false;
	is_catching_up = true;
	// nobody would know what they are about
	pending_commands.clear();
	const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + std::chrono::milliseconds(80);
	while (net->get_waiting_tick_count() > ticks_left * std::size_t(speed) && std::chrono::steady_clock::now() < end)
	{
		game->tick(*net->take_tick());
		net->report(get_world().get_tick_count(), [&] { return game->get_hash(); });
		if (get_world().get_tick_count() % ticks_between_fog_updates == 0) fog.update(get_world());
	}
	fog.update(get_world());
	sounds.skip_to(get_world());
	effects.skip_to(get_world());
	healths.clear();
	is_starved = true;
	is_catching_up = net->get_waiting_tick_count() > ticks_left * std::size_t(speed);
	return true;
}

void GameView::run_ticks(float seconds)
{
	if (net)
	{
		run_net_ticks(seconds);
		return;
	}
	if (is_stopped() && (is_paused || match.human)) return;
	if (is_skipping && !is_watching()) is_skipping = false;
	tick_seconds = std::min(tick_seconds + seconds * float(speed), seconds_per_tick * float(max_ticks_per_frame));
	if (is_skipping) tick_seconds = seconds_per_tick * float(skipped_ticks_per_frame);
	const bool was_skipping = is_skipping;
	for (; tick_seconds >= seconds_per_tick; tick_seconds -= seconds_per_tick)
	{
		std::vector<sim::Command> commands = std::exchange(pending_commands, {});
		// scripts may ask for it
		if (mission && !start.replay && selection != told_selection)
		{
			told_selection = selection;
			commands.push_back(sim::SelectCommand{.player = get_player(), .entities = selection});
		}
		if (start.replay)
		{
			if (next_replay_tick < start.replay->ticks.size() && start.replay->ticks[next_replay_tick].index == get_world().get_tick_count())
			{
				const sim::Replay::Tick& tick = start.replay->ticks[next_replay_tick++];
				commands.insert(commands.begin(), tick.commands.begin(), tick.commands.end());
			}
		}
		else std::ranges::move(take_computer_commands(), std::back_inserter(commands));
		run_tick(std::move(commands));
		if (was_skipping && !is_watching())
		{
			// the player goes on from here
			tick_seconds = 0.0f;
			fog.update(get_world());
			break;
		}
	}
}

void GameView::run_tick(std::vector<sim::Command> commands)
{
	game->tick(std::move(commands));
	update_mission(!is_skipping);
	if (get_world().get_tick_count() % ticks_between_fog_updates == 0 || get_world().get_entities().size() != fog.get_visible_entities().size()) fog.update(get_world());
	effects.update(get_world(), fog, drawn_entities, [&](glm::vec2 position) { return std::max(get_height(position), 0.0f); });
	sounds.update(get_world(), get_listener(), fog.get_visible_entities());
	find_healed();
}

void GameView::update_mission(bool is_watched)
{
	if (!mission) return;
	mission->update(get_world(), camera, is_watched);
	if (fog.is_enabled()) fog.reveal(mission->shows_map());
	if (mission->take_end())
	{
		// where the player has somebody, if nobody has been where it ended
		fog.update(get_world());
		const glm::vec2 target = camera.get_target();
		const float limit = float(terrain.size) - 1.0f;
		if (fog.is_explored(uint32_t(std::clamp(target.x, 0.0f, limit)), uint32_t(std::clamp(target.y, 0.0f, limit)))) return;
		const sim::Entity* closest = nullptr;
		for (const sim::Entity& entity : get_world().get_entities())
		{
			if (!entity.is_on_map() || entity.player != get_player() || get_world().get_type(entity).hit_points == 0) continue;
			if (!closest || glm::distance(to_vec2(entity.position), target) < glm::distance(to_vec2(closest->position), target)) closest = &entity;
		}
		if (closest) camera.look_at(to_vec2(closest->position));
	}
	for (const MissionScreen::Discovery& discovery : mission->take_discoveries()) fog.explore(to_sim(discovery.position), std::lround(discovery.radius));
	for (const MissionScreen::Effect& effect : mission->take_effects())
	{
		const glm::vec3 position(effect.position, std::max(get_height(effect.position), 0.0f));
		switch (effect.kind)
		{
		case MissionScreen::Effect::Kind::Explosion: effects.add_explosion(position, 1.5f, false); break;
		case MissionScreen::Effect::Kind::NuclearExplosion: effects.add_explosion(position, 5.0f, true); break;
		case MissionScreen::Effect::Kind::Fire: effects.add_fire(position, false); break;
		case MissionScreen::Effect::Kind::Smoke: effects.add_fire(position, true); break;
		}
	}
}

std::optional<uint32_t> GameView::get_epoch(sim::PlayerId player) const
{
	// some maps don't tell anything about their players
	if (match.players.empty() || player == 0) return std::nullopt;
	return get_world().get_players()[player].epoch;
}

// What it does right now, and with it the place in GraphicsEntry::alternative_looks, as workers look like what they do.
GameView::Activity GameView::get_activity(const sim::Entity& entity, std::size_t id) const
{
	using Action = Animator::Action;
	constexpr uint32_t hunting_look = 0;
	constexpr uint32_t building_look = 1;
	constexpr uint32_t carrying_look = 2;
	constexpr uint32_t chopping_look = 3;
	constexpr uint32_t farming_look = 6;
	constexpr uint32_t mining_look = 9;
	const sim::EntityType& type = get_world().get_type(entity);
	const uint32_t usual_look = id < match.scenario.objects.size() ? match.scenario.objects[id].look_index : UINT32_MAX;
	const Activity usual{.action = entity.is_moving ? Action::Walk : Action::Idle, .look = usual_look};
	if (!type.is_worker || type.medium != sim::Medium::Land) return usual;
	if (entity.order == sim::Order::Gather && entity.is_returning) return {.action = Action::Carry, .look = carrying_look};
	const Activity walking{.action = Action::Walk, .look = UINT32_MAX};
	if (entity.is_moving) return walking;
	switch (entity.order)
	{
	case sim::Order::Attack: return {.action = Action::Attack, .look = hunting_look};
	case sim::Order::Build: return {.action = Action::Build, .look = building_look};
	case sim::Order::Gather:
		if (const sim::Entity& source = get_world().get_entities()[entity.target]; get_world().get_type(source).is_animal && !source.is_carcass) return {.action = Action::Attack, .look = hunting_look};
		if (!entity.carried_resource) break;
		if (*entity.carried_resource == sim::Resource::Wood) return {.action = Action::Chop, .look = chopping_look};
		if (*entity.carried_resource != sim::Resource::Food) return {.action = Action::Mine, .look = mining_look};
		if (get_world().get_type(get_world().get_entities()[entity.target]).is_building) return {.action = Action::Farm, .look = farming_look};
		return {.action = Action::Forage, .look = UINT32_MAX};
	default: break;
	}
	return {.action = Action::Idle, .look = UINT32_MAX};
}

void GameView::animate(const sim::Entity& entity, std::size_t id, const formats::GraphicsEntry& graphics, Animator::Action action, float seconds, render::ModelInstance& instance)
{
	using Action = Animator::Action;
	const sim::EntityType& type = get_world().get_type(entity);
	const auto has = [&](Action wanted) { return graphics.animations[std::size_t(wanted)].seconds_per_frame > 0.0f; };
	if (type.speed == sim::Fixed())
	{
		if (graphics.look.model_path.starts_with(plant_prefix)) Animator::sway(id, elapsed_seconds, instance);
		return;
	}
	if (entity.is_carcass)
	{
		float& age = carcass_ages[id];
		age += seconds;
		if (has(Action::Death)) Animator::animate_death(graphics, age, instance);
		else
		{
			// falls on its side
			constexpr float fall_seconds = 0.6f;
			const float part = std::min(age / fall_seconds, 1.0f);
			instance.transform = glm::rotate(instance.transform, glm::radians(88.0f) * part * part, glm::vec3(0.0f, 1.0f, 0.0f));
		}
		return;
	}
	if (entity.is_moving)
	{
		// slower if something is in its way
		const float part = to_float(sim::get_length(entity.position - entity.previous_position) / type.speed);
		animator.animate(id, graphics, action, seconds * std::min(part, 1.5f), instance);
		return;
	}
	if (type.is_worker && type.medium == sim::Medium::Water && entity.order == sim::Order::Gather && !has(Action::Walk))
	{
		// its nets
		Animator::sway(id, elapsed_seconds, instance);
		return;
	}
	if (type.damage > 0 && has(Action::Attack))
	{
		const float seconds_until = std::max(float(entity.ticks_until_attack) * seconds_per_tick - tick_seconds, 0.0f);
		const Animator::AttackTimes times{.seconds_until = seconds_until, .seconds_since = std::max(float(type.ticks_between_attacks) * seconds_per_tick - seconds_until, 0.0f)};
		if (entity.order == sim::Order::Attack || action == Action::Attack || (action == Action::Idle && !type.is_worker && Animator::is_ending_attack(graphics, times)))
		{
			Animator::animate_attack(graphics, times, instance);
			return;
		}
	}
	animator.animate(id, graphics, action, action == Action::Carry ? 0.0f : seconds, instance);
}

void GameView::level_ground()
{
	// the scenarios have it already
	const std::size_t first = is_skirmish(match.name) ? 0 : match.scenario.objects.size();
	const std::span<const sim::Entity> entities = get_world().get_entities();
	const std::size_t corners_per_side = std::size_t(terrain.size) + 1;
	leveled_entities.resize(entities.size());
	leveled_corners.resize(corners_per_side * corners_per_side);
	bool has_changed = false;
	for (std::size_t i = first; i < entities.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		const sim::EntityType& type = get_world().get_type(entity);
		// walls follow the ground
		if (leveled_entities[i] || !entity.is_on_map() || !type.is_building || type.size < 2 || type.medium == sim::Medium::Water || !fog.is_visible(sim::EntityId(i)) || !fog.is_seen_now(entity)) continue;
		leveled_entities[i] = true;
		const glm::ivec2 corner(glm::round(to_vec2(entity.position) - float(type.size) / 2.0f));
		const glm::ivec2 runway = glm::ivec2(glm::round(to_vec2(sim::World::get_runway_direction(entity.facing)))) * int(type.runway_length);
		const glm::ivec2 lower = glm::max(corner + glm::min(runway, glm::ivec2(0)), glm::ivec2(0));
		const glm::ivec2 upper = glm::min(corner + int(type.size) + glm::max(runway, glm::ivec2(0)), glm::ivec2(int(terrain.size)));
		// other buildings that share corners keep theirs
		float sum = 0.0f;
		float leveled_sum = 0.0f;
		int count = 0;
		int leveled_count = 0;
		const auto for_each_corner = [&](const auto& visit)
		{
			for (int y = lower.y; y <= upper.y; y++)
			{
				for (int x = lower.x; x <= upper.x; x++) visit(std::size_t(y) * corners_per_side + std::size_t(x));
			}
		};
		for_each_corner([&](std::size_t corner)
		{
			sum += terrain.corner_heights[corner];
			count++;
			if (!leveled_corners[corner]) return;
			leveled_sum += terrain.corner_heights[corner];
			leveled_count++;
		});
		const float height = leveled_count > 0 ? leveled_sum / float(leveled_count) : sum / float(count);
		for_each_corner([&](std::size_t corner)
		{
			if (leveled_corners[corner]) return;
			leveled_corners[corner] = true;
			has_changed |= terrain.corner_heights[corner] != height;
			terrain.corner_heights[corner] = height;
		});
	}
	if (has_changed) renderer.update_terrain(terrain);
}

// into its turns, and up or down while it climbs or lands
void GameView::lean(const sim::Entity& plane, std::size_t id, float seconds, glm::mat4& transform)
{
	constexpr float max_roll = glm::radians(40.0f);
	constexpr float max_pitch = glm::radians(14.0f);
	constexpr float changes_per_second = 3.0f;
	const glm::vec2 previous = to_vec2(plane.previous_facing);
	const glm::vec2 facing = to_vec2(plane.facing);
	const float turned = (previous.x * facing.y - previous.y * facing.x) / std::max(to_float(get_world().get_type(plane).turn_rate), 1e-4f);
	const float climbed = to_float(plane.altitude - plane.previous_altitude);
	const glm::vec2 goal(climbed > 0.0f ? max_pitch : climbed < 0.0f ? -max_pitch * 0.4f : 0.0f, -std::clamp(turned, -1.0f, 1.0f) * max_roll);
	glm::vec2& angles = plane_angles[id];
	angles = glm::mix(angles, goal, std::min(seconds * changes_per_second, 1.0f));
	transform = glm::rotate(transform, angles.x, glm::vec3(1.0f, 0.0f, 0.0f));
	transform = glm::rotate(transform, angles.y, glm::vec3(0.0f, 1.0f, 0.0f));
}

// ropes around the place where something is to be built
std::optional<uint32_t> GameView::find_foundation(const sim::EntityType& type)
{
	const std::vector<formats::ObjectEntry>& objects = ui.get_data().objects;
	const uint32_t size = std::clamp(type.size, 1u, 3u);
	const std::string name = type.runway_length > 0 ? "Foundation - Airport" : std::format("Foundation {}x{}", size, size);
	const auto object = std::ranges::find(objects, name, &formats::ObjectEntry::name);
	return object == objects.end() ? std::nullopt : models.find(uint32_t(object - objects.begin()), UINT32_MAX);
}

// towards its target, or back to the front
float GameView::turn_turret(const sim::Entity& entity, std::size_t id, float seconds)
{
	constexpr float radians_per_second = 2.5f;
	constexpr float full_turn = glm::two_pi<float>();
	const std::optional<sim::EntityId> target = entity.order == sim::Order::Attack ? std::optional(entity.target) : entity.aim;
	float goal = 0.0f;
	if (target)
	{
		const glm::vec2 way = to_vec2(get_world().get_entities()[*target].position - entity.position);
		const glm::vec2 facing = to_vec2(entity.facing);
		if (glm::length(way) > 0.01f) goal = std::atan2(facing.x * way.y - facing.y * way.x, glm::dot(facing, way));
	}
	float& angle = turret_angles[id];
	// the short way around
	const float difference = std::remainder(goal - angle, full_turn);
	angle += std::clamp(difference, -radians_per_second * seconds, radians_per_second * seconds);
	return angle;
}

void GameView::add_crops(const DrawnEntity& farm)
{
	if (!crops_model_index) return;
	render::ModelInstance crops = farm.instance;
	crops.model_index = *crops_model_index;
	instances.push_back(crops);
}

void GameView::update_instances(float seconds)
{
	instances.clear();
	if (rock_model_index) instances.push_back({.model_index = *rock_model_index, .transform = glm::mat4(1.0f)});
	drawn_entities.assign(get_world().get_entities().size(), std::nullopt);
	remembered_entities.resize(drawn_entities.size());
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	const float blend = tick_seconds / seconds_per_tick;
	find_walls();
	find_roads();
	level_ground();
	bridge_decks.clear();
	for (const sim::Entity& entity : entities)
	{
		if (entity.is_alive && entity.span != sim::Vec2() && entity.ticks_to_build == 0) bridge_decks.push_back({.middle = to_vec2(entity.position), .span = to_vec2(entity.span), .heights = get_bridge_heights(to_vec2(entity.position), to_vec2(entity.span))});
	}
	const bool is_random_map = is_skirmish(match.name);
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		const sim::EntityType& type = world.get_type(entity);
		// what doesn't move looks as it did when it was seen last
		const bool is_remembered = fog.is_enabled() && type.speed == sim::Fixed();
		if (is_remembered && !fog.is_seen_now(entity) && remembered_entities[i])
		{
			drawn_entities[i] = remembered_entities[i];
			drawn_entities[i]->instance.brightness = fog.get_brightness(entity.position);
			instances.push_back(drawn_entities[i]->instance);
			if (drawn_entities[i]->has_crops) add_crops(*drawn_entities[i]);
			for (render::ModelInstance part : drawn_entities[i]->more_parts)
			{
				part.brightness = drawn_entities[i]->instance.brightness;
				instances.push_back(part);
			}
			continue;
		}
		if (is_remembered) remembered_entities[i].reset();
		if (!entity.is_on_map() || !fog.is_visible(sim::EntityId(i))) continue;
		if (type.is_bridge)
		{
			const float built = entity.ticks_to_build == 0 ? 1.0f : 1.0f - float(entity.ticks_to_build) / float(entity.total_ticks_to_build);
			std::vector<render::ModelInstance> parts = make_bridge(entity.type, to_vec2(entity.position), to_vec2(entity.span), built);
			if (parts.empty()) continue;
			for (render::ModelInstance& part : parts) part.brightness = fog.get_brightness(to_sim(glm::vec2(part.transform[3])));
			instances.append_range(parts);
			drawn_entities[i] = DrawnEntity{.instance = parts[0], .graphics = &bridge_graphics, .height = 0.0f, .usual_model = parts[0].model_index, .has_crops = false, .more_parts = std::vector(parts.begin() + 1, parts.end())};
			remembered_entities[i] = drawn_entities[i];
			continue;
		}
		if (is_second_wall(entity.type) && entity.player != 0)
		{
			std::vector<render::ModelInstance> parts = draw_second_wall(entity, i, seconds);
			const formats::GraphicsEntry* const wall_graphics = models.find_graphics(entity.type);
			if (parts.empty() || !wall_graphics) continue;
			instances.append_range(parts);
			drawn_entities[i] = DrawnEntity{.instance = parts[0], .graphics = wall_graphics, .height = 0.0f, .usual_model = parts[0].model_index, .has_crops = false, .more_parts = std::vector(parts.begin() + 1, parts.end())};
			if (is_remembered) remembered_entities[i] = drawn_entities[i];
			continue;
		}
		// those of the scenarios have a look and a transform already
		const bool is_new_wall = i >= match.scenario.objects.size() && entity.type < ui.get_data().objects.size() && (type.is_gate || ui.get_data().objects[entity.type].name.contains("Wall"));
		const Activity activity = get_activity(entity, i);
		uint32_t look = ui.get_data().second_game ? get_region(entity.player) : activity.look;
		float wall_angle = 0.0f;
		if (is_new_wall)
		{
			std::tie(look, wall_angle) = get_wall_look(entity.position.x.floor(), entity.position.y.floor());
			// it has no connector
			if (type.is_gate && look == 11) look = 9;
			if (type.is_gate && entity.gate_group) std::tie(look, wall_angle) = get_gate_look(entity.facing, entity.is_gate_tower);
		}
		const std::optional<uint32_t> epoch = get_epoch(entity.player);
		const std::optional<uint32_t> model = models.find(entity.type, look, epoch);
		const formats::GraphicsEntry* const graphics = models.find_graphics(entity.type, epoch);
		if (!model || !graphics) continue;
		render::ModelInstance instance{
			.model_index = *model,
			.transform = glm::mat4(1.0f),
			.player_color = get_player_color(ui.get_data(), match.colors, entity.player),
			// one's own hidden ones look like shadows
			.brightness = fog.get_brightness(entity.position) * (entity.is_hidden ? 0.45f : 1.0f),
			.layer = type.speed > sim::Fixed() && entity.player != 0 ? render::ModelLayer::Unit : type.is_building && (type.is_obstacle || type.is_gate) ? render::ModelLayer::Building : render::ModelLayer::Normal
		};
		if (type.speed > sim::Fixed())
		{
			const glm::vec2 facing = glm::normalize(glm::mix(to_vec2(entity.previous_facing), to_vec2(entity.facing), blend) + glm::vec2(1e-6f, 0.0f));
			// the models look along their second axis
			instance.transform = glm::mat4(glm::vec4(facing.y, -facing.x, 0.0f, 0.0f), glm::vec4(facing, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, 1.0f, 0.0f), glm::vec4(get_position(entity), 1.0f));
			if (type.is_plane) lean(entity, i, seconds, instance.transform);
			if (type.fires_on_the_move) instance.turret_angle = turn_turret(entity, i, seconds);
			if (is_submarine(entity))
			{
				// not into the ground, where it is shallow
				constexpr float min_distance_to_ground = 0.3f;
				instance.layer = render::ModelLayer::Submerged;
				instance.transform[3].z = std::clamp(get_height(glm::vec2(instance.transform[3])) + min_distance_to_ground, -get_elevation(entity.type), 0.0f);
			}
		}
		else if (i < match.scenario.objects.size()) instance.transform = get_transform(match.scenario.objects[i], terrain);
		else
		{
			instance.transform = glm::translate(glm::mat4(1.0f), get_position(entity));
			const float angle = is_new_wall ? glm::radians(wall_angle) : type.is_building ? get_angle(entity.facing) : 0.0f;
			instance.transform = glm::rotate(instance.transform, angle, glm::vec3(0.0f, 0.0f, 1.0f));
		}
		if (type.is_gate && entity.is_gate_tower)
		{
			constexpr float seconds_to_open = 0.8f;
			float& opening = door_openings[i];
			const float goal = world.is_gate_open(entity) ? 1.0f : 0.0f;
			opening += std::clamp(goal - opening, -seconds / seconds_to_open, seconds / seconds_to_open);
			instance.door_opening = opening;
		}
		if (type.speed == sim::Fixed())
		{
			// the ground may be another one than when the map was made; those of the campaigns have their own height
			if (is_random_map) instance.transform[3].z = get_position(entity).z;
			if (type.is_building) instance.transform[3].z += building_elevation;
		}
		if (entity.type < ui.get_data().objects.size()) instance.transform = glm::scale(instance.transform, glm::vec3(ui.get_data().objects[entity.type].scale * float(entity.size_percentage) / 100.0f));
		// only marked with ropes until somebody starts
		const bool is_site = entity.ticks_to_build > 0 && entity.ticks_to_build == entity.total_ticks_to_build;
		if (is_site)
		{
			if (const std::optional<uint32_t> foundation = find_foundation(type))
			{
				instance.model_index = *foundation;
				instance.layer = render::ModelLayer::Normal;
				instance.door_opening = 0.0f;
				// it covers two cells, but that of the airport one
				instance.transform = glm::rotate(glm::translate(glm::mat4(1.0f), glm::vec3(instance.transform[3])), get_angle(entity.facing), glm::vec3(0.0f, 0.0f, 1.0f));
				instance.transform = glm::scale(instance.transform, glm::vec3(float(type.size) * (type.runway_length > 0 ? 1.0f : 0.5f)));
			}
		}
		// the second game has nothing for them
		if (entity.ticks_to_build > 0 && (!is_site || ui.get_data().second_game))
		{
			const float built = 1.0f - float(entity.ticks_to_build) / float(entity.total_ticks_to_build);
			instance.transform = glm::scale(instance.transform, glm::vec3(1.0f, 1.0f, glm::mix(min_built_height, 1.0f, built)));
		}
		if (type.speed > sim::Fixed()) instance.tint = get_healing_tint(i);
		animate(entity, i, *graphics, activity.action, seconds, instance);
		instances.push_back(instance);
		drawn_entities[i] = DrawnEntity{.instance = instance, .graphics = graphics, .height = type.medium == sim::Medium::Air ? get_elevation(entity.type) * to_float(entity.altitude) : 0.0f, .usual_model = look == activity.look && look != UINT32_MAX && type.is_worker ? models.find(entity.type, UINT32_MAX, epoch).value_or(*model) : *model, .has_crops = type.is_building && type.resource && entity.ticks_to_build == 0};
		if (drawn_entities[i]->has_crops) add_crops(*drawn_entities[i]);
		if (is_remembered) remembered_entities[i] = drawn_entities[i];
	}
	effects.draw(seconds, instances);
	if (mission)
	{
		for (const MissionScreen::Flare& flare : mission->get_flares())
		{
			const float part = flare.seconds_left - std::floor(flare.seconds_left);
			add_ring(glm::vec3(flare.position, std::max(get_height(flare.position), 0.0f) + 0.05f), 0.6f + 2.0f * part, glm::vec3(1.0f, 0.85f, 0.3f));
		}
	}
	for (const BattleEffects::Impact& impact : effects.take_impacts()) sounds.play_at(impact.sound, impact.position, get_listener());
	for (const sim::EntityId id : selection) add_ring(id, glm::vec3(1.0f));
	add_target_rings();
	add_ghost();
	add_borders();
}

uint32_t GameView::get_region(sim::PlayerId player) const
{
	const std::optional<uint32_t> civilization = player < match.civilizations.size() ? match.civilizations[player] : std::nullopt;
	return civilization ? rules.civilizations[*civilization].region : 0;
}

void GameView::find_borders()
{
	const sim::World& world = get_world();
	if (!world.has_territories()) return;
	border_model_index = renderer.add_model(make_border());
	const auto get_territory = [&](int x, int y) { return x < 0 || y < 0 || x >= int(terrain.size) || y >= int(terrain.size) ? std::nullopt : world.get_territory(to_sim(glm::vec2(x, y) + 0.5f)); };
	for (int y = 0; y < int(terrain.size); y++)
	{
		for (int x = 0; x < int(terrain.size); x++)
		{
			const std::optional<uint32_t> territory = get_territory(x, y);
			if (!territory) continue;
			// cliffs and the sea are borders that can be seen
			const auto is_other = [&](int other_x, int other_y) { const std::optional<uint32_t> other = get_territory(other_x, other_y); return other && other != territory; };
			// each side has its own line, with the start and the end so that the territory is at its left
			if (is_other(x, y - 1)) borders.push_back({.start = {x, y}, .end = {x + 1, y}, .territory = *territory});
			if (is_other(x + 1, y)) borders.push_back({.start = {x + 1, y}, .end = {x + 1, y + 1}, .territory = *territory});
			if (is_other(x, y + 1)) borders.push_back({.start = {x + 1, y + 1}, .end = {x, y + 1}, .territory = *territory});
			if (is_other(x - 1, y)) borders.push_back({.start = {x, y + 1}, .end = {x, y}, .territory = *territory});
		}
	}
}

// inside of the territories, so that those of neighbors are next to each other
void GameView::add_borders()
{
	constexpr float width = 0.09f;
	constexpr float height = 0.06f;
	const std::span<const sim::PlayerId> owners = get_world().get_territory_owners();
	for (const Border& border : borders)
	{
		const glm::vec2 direction = border.end - border.start;
		const glm::vec2 inward(-direction.y, direction.x);
		const glm::ivec2 cell(border.start + direction * 0.5f + inward * 0.5f);
		if (!fog.is_explored(uint32_t(cell.x), uint32_t(cell.y))) continue;
		const glm::vec2 from = border.start + inward * width;
		const glm::vec2 to = border.end + inward * width;
		const glm::vec3 lower(from, std::max(get_height(from), 0.0f) + height);
		const glm::vec3 upper(to, std::max(get_height(to), 0.0f) + height);
		const glm::mat4 transform(glm::vec4(upper - lower, 0.0f), glm::vec4(inward * width, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, 1.0f, 0.0f), glm::vec4(lower, 1.0f));
		const sim::PlayerId owner = owners[border.territory];
		const glm::vec3 color = owner == 0 ? glm::vec3(0.55f, 0.52f, 0.45f) : get_player_color(ui.get_data(), match.colors, owner);
		instances.push_back({.model_index = border_model_index, .transform = transform, .player_color = color});
	}
}

void GameView::add_ring(glm::vec3 position, float radius, glm::vec3 color)
{
	const glm::mat4 transform = glm::translate(glm::mat4(1.0f), position + glm::vec3(0.0f, 0.0f, 0.08f));
	instances.push_back({.model_index = radius > max_usual_ring_radius ? large_selection_model_index : selection_model_index, .transform = glm::scale(transform, glm::vec3(radius)), .player_color = color});
}

void GameView::add_ring(sim::EntityId id, glm::vec3 color)
{
	const sim::Entity& entity = get_world().get_entities()[id];
	const sim::EntityType& type = get_world().get_type(entity);
	if (get_world().is_in_hangar(entity)) return;
	add_ring(get_position(entity), type.size > 0 ? float(type.size) * building_ring_size : to_float(type.radius) * 0.8f + 0.08f, color);
}

void GameView::add_target_rings()
{
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	// what a click would do comes last, so that it isn't hidden
	std::map<sim::EntityId, glm::vec3> targets;
	std::set<std::pair<int, int>> places;
	const auto add_place = [&](sim::Vec2 place, glm::vec3 color)
	{
		// not one for each of a group
		const glm::vec2 position = to_vec2(place);
		if (places.emplace(int(std::floor(position.x * 1.5f)), int(std::floor(position.y * 1.5f))).second) add_ring(glm::vec3(position, std::max(get_height(position), 0.0f)), 0.16f, color);
	};
	for (const sim::EntityId id : selection)
	{
		const sim::Entity& entity = entities[id];
		if (entity.player != get_player()) continue;
		if (entity.rally_point) add_ring(glm::vec3(to_vec2(*entity.rally_point), std::max(get_height(to_vec2(*entity.rally_point)), 0.0f)), 0.3f, get_order_color(Pointer::Normal));
		switch (entity.order)
		{
		case sim::Order::Idle: break;
		case sim::Order::Move: if (entity.is_moving) add_place(entity.destination, get_order_color(Pointer::Normal)); break;
		case sim::Order::AttackMove: add_place(entity.attack_move_destination.value_or(entity.destination), get_order_color(Pointer::AttackMove)); break;
		case sim::Order::Unload: add_place(entity.unload_target, get_order_color(Pointer::Unload)); break;
		// buildings shoot at whatever comes close
		case sim::Order::Attack: if (entity.is_target_automatic || world.get_type(entity).is_building) break; targets[entity.target] = get_order_color(Pointer::Attack); break;
		case sim::Order::Trade:
		case sim::Order::Gather: targets[entity.target] = get_order_color(Pointer::Gather); break;
		case sim::Order::Build: targets[entity.target] = get_order_color(Pointer::Build); break;
		case sim::Order::Guard:
		case sim::Order::Board: targets[entity.target] = get_order_color(Pointer::Board); break;
		case sim::Order::Scout: if (entity.is_moving) add_place(entity.destination, get_order_color(Pointer::Normal)); break;
		case sim::Order::UsePower: add_place(entity.power_target, get_order_color(Pointer::Attack)); break;
		}
		// and what they do then
		for (const sim::QueuedOrder& order : entity.get_pending_orders())
		{
			const bool has_target = order.kind == sim::QueuedOrder::Kind::Interact || order.kind == sim::QueuedOrder::Kind::Guard;
			if (has_target) targets.try_emplace(order.target, get_queued_color(world, entity, order));
			else if (order.kind != sim::QueuedOrder::Kind::Scout) add_place(order.position, get_queued_color(world, entity, order));
		}
	}
	if (hovered_order.target && hovered_order.pointer != Pointer::Invalid) targets[*hovered_order.target] = get_order_color(hovered_order.pointer);
	for (const auto& [id, color] : targets)
	{
		if (id < entities.size() && entities[id].is_on_map() && fog.is_visible(id)) add_ring(id, color);
	}
}

Pointer GameView::find_pointer() const
{
	if (is_menu_open || ImGui::GetIO().WantCaptureMouse) return Pointer::Normal;
	if (const std::optional<CheatWindow::Creation> creation = cheats.get_creation())
	{
		const std::optional<glm::vec2> ground = find_ground(mouse_position);
		const sim::EntityType& type = get_world().get_rules().types[creation->type];
		return ground && (!type.is_building || get_world().can_build_at(type, sim::World::align_building(type, to_sim(*ground)))) ? Pointer::Build : Pointer::Invalid;
	}
	if (target_order) return target_order == TargetOrder::Move ? Pointer::Normal : target_order != TargetOrder::Guard ? Pointer::AttackMove : find_guarded(mouse_position) ? Pointer::Board : Pointer::Invalid;
	if (chosen_power)
	{
		const std::optional<glm::vec2> ground = find_ground(mouse_position);
		return ground && get_world().can_use_power_at(get_player(), *chosen_power, to_sim(*ground)) ? Pointer::Attack : Pointer::Invalid;
	}
	if (is_choosing_ability_target) return Pointer::Attack;
	if (is_placing_wall()) return Pointer::Build;
	if (building_tech)
	{
		const std::optional<sim::Vec2> place = find_building_place();
		return place && can_place(*place, 0) ? Pointer::Build : Pointer::Invalid;
	}
	return hovered_order.pointer;
}

void GameView::confirm(glm::vec2 ground, Pointer order)
{
	confirmations.push_back({.position = glm::vec3(ground, std::max(get_height(ground), 0.0f)), .order = order, .start = elapsed_seconds});
}

std::vector<sim::Vec2> GameView::find_shown_flight(sim::EntityId id)
{
	const sim::Entity& plane = get_world().get_entities()[id];
	std::vector<sim::Vec2> path = get_world().get_flight_path(plane);
	const bool is_starting = !plane.is_on_map() || plane.flight_phase == sim::FlightPhase::TakingOff;
	if (path.empty() || !is_starting)
	{
		planned_flights.erase(id);
		return path;
	}
	// Until it has started, small differences would lead to other bends in every tick. So it stays the same if the goal does.
	const auto [planned, is_new] = planned_flights.try_emplace(id, path);
	if (!is_new && sim::get_length(planned->second.back() - path.back()) > sim::Fixed::from_int(1)) planned->second = path;
	const auto next = std::ranges::min_element(planned->second, {}, [&](sim::Vec2 point) { return sim::get_length(point - plane.position); });
	return {next, planned->second.end()};
}

void GameView::draw_ways()
{
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	if (ways_tick != world.get_tick_count())
	{
		ways.clear();
		ways_tick = world.get_tick_count();
	}
	const float scale = Ui::get_scale();
	const glm::mat4 view_projection = get_window_view_projection(camera);
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	std::vector<ImVec2> points;
	const auto draw = [&](glm::vec3 color)
	{
		const glm::vec3 light = glm::mix(color, glm::vec3(1.0f), 0.35f) * 255.0f;
		list->AddPolyline(points.data(), int(points.size()), IM_COL32(0, 0, 0, 90), 0, 3.2f * scale);
		list->AddPolyline(points.data(), int(points.size()), IM_COL32(int(light.r), int(light.g), int(light.b), 200), 0, 1.4f * scale);
		points.clear();
	};
	const auto draw_way = [&](glm::vec2 start, std::span<const sim::Vec2> way, glm::vec3 color, float extra_height, bool goes_down = false, float start_height = 0.0f)
	{
		points.clear();
		// up and down within these many cells
		constexpr float climb_length = 4.0f;
		float length_left = 0.0f;
		for (glm::vec2 last = start; const sim::Vec2 point : way)
		{
			length_left += glm::length(to_vec2(point) - last);
			last = to_vec2(point);
		}
		float length_done = 0.0f;
		const auto add_line = [&](glm::vec2 end)
		{
			// in small steps, to follow the ground
			const int step_count = std::max(int(std::ceil(glm::length(end - start) * 2.0f)), 1);
			for (int i = 0; i <= step_count; i++)
			{
				const float part = float(i) / float(step_count);
				const glm::vec2 position = glm::mix(start, end, part);
				const float done = length_done + part * glm::length(end - start);
				const float height = goes_down ? glm::mix(start_height, extra_height, std::min(done / climb_length, 1.0f)) * std::clamp((length_left - done) / climb_length, 0.0f, 1.0f) : extra_height;
				const glm::vec4 clip = view_projection * glm::vec4(position, std::max(get_height(position), 0.0f) + 0.08f + height, 1.0f);
				// behind the camera
				if (clip.w <= 0.1f)
				{
					if (points.size() > 1) draw(color);
					points.clear();
					continue;
				}
				const glm::vec2 point = glm::vec2(clip.x / clip.w + 1.0f, 1.0f - clip.y / clip.w) / 2.0f * get_window_size();
				points.emplace_back(point.x, point.y);
			}
			length_done += glm::length(end - start);
			start = end;
		};
		for (const sim::Vec2 point : way)
		{
			// its bends would tell what is where nobody has been yet
			if (!goes_down && !fog.is_explored(uint32_t(point.x.floor()), uint32_t(point.y.floor())))
			{
				add_line(to_vec2(way.back()));
				break;
			}
			add_line(to_vec2(point));
		}
		if (points.size() > 1) draw(color);
	};
	std::size_t count = 0;
	for (const sim::EntityId id : selection)
	{
		const sim::Entity& entity = entities[id];
		if (entity.player != get_player()) continue;
		// more would only be a tangle
		if (++count > max_drawn_ways) break;
		if (entity.rally_point)
		{
			draw_way(to_vec2(entity.position), std::span(&*entity.rally_point, 1), get_order_color(Pointer::Normal), 0.0f);
			continue;
		}
		if (world.get_type(entity).is_plane)
		{
			const auto [path, is_new] = ways.try_emplace(id);
			if (is_new) path->second = find_shown_flight(id);
			const float height = get_elevation(entity.type);
			if (!path->second.empty()) draw_way(entity.is_on_map() ? glm::vec2(get_position(entity)) : to_vec2(path->second.front()), path->second, get_order_color(entity.is_going_home ? Pointer::Board : get_pointer(entity.order)), height, true, height * to_float(entity.altitude));
			continue;
		}
		// what comes afterwards, in straight lines
		const float queued_height = world.get_type(entity).medium == sim::Medium::Air ? get_elevation(entity.type) : 0.0f;
		sim::Vec2 last = entity.is_moving ? entity.destination : entity.position;
		for (const sim::QueuedOrder& order : entity.get_pending_orders())
		{
			if (order.kind == sim::QueuedOrder::Kind::Scout) break;
			draw_way(to_vec2(last), std::span(&order.position, 1), get_queued_color(world, entity, order), queued_height);
			last = order.position;
		}
		if (!entity.is_moving) continue;
		const auto [way, is_new] = ways.try_emplace(id);
		if (is_new) way->second = world.get_way(entity);
		const bool is_flying = world.get_type(entity).medium == sim::Medium::Air;
		draw_way(glm::vec2(get_position(entity)), way->second, get_order_color(get_pointer(entity.order)), is_flying ? get_elevation(entity.type) : 0.0f);
	}
}

void GameView::draw_confirmations()
{
	std::erase_if(confirmations, [&](const Confirmation& confirmation) { return elapsed_seconds - confirmation.start >= confirmation_seconds; });
	const glm::mat4 view_projection = get_window_view_projection(camera);
	for (const Confirmation& confirmation : confirmations)
	{
		// its pictures close in on the place
		constexpr std::size_t picture_count = 3;
		const float part = (elapsed_seconds - confirmation.start) / confirmation_seconds;
		const std::optional<UiImage> image = ui.find_image("textures/clickcommandconfirmation", std::min(std::size_t(part * float(picture_count)), picture_count - 1));
		if (!image) continue;
		const std::optional<glm::vec2> center = to_window(view_projection, confirmation.position);
		if (!center) continue;
		const float radius = 34.0f * Ui::get_scale();
		const glm::vec3 color = glm::mix(get_order_color(confirmation.order), glm::vec3(1.0f), 0.25f) * 255.0f;
		ImGui::GetBackgroundDrawList()->AddImage(image->texture, ImVec2(center->x - radius, center->y - radius), ImVec2(center->x + radius, center->y + radius), image->first, image->second, IM_COL32(int(color.r), int(color.g), int(color.b), 255));
	}
}

void GameView::show_message(std::string text)
{
	message = std::move(text);
	message_end = elapsed_seconds + message_seconds;
}

// how long the key has to be held on
void GameView::draw_destruction()
{
	if (!destruction_start || selection.empty()) return;
	const float scale = Ui::get_scale();
	const std::string text = selection.size() == 1 ? "Hold to destroy it" : std::format("Hold to destroy all {}", selection.size());
	const float part = std::min((elapsed_seconds - *destruction_start) / destruction_seconds, 1.0f);
	ImGui::PushFont(ui.get_text_font());
	const ImVec2 text_size = ImGui::CalcTextSize(text.c_str());
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 size(text_size.x + 36.0f * scale, text_size.y + 16.0f * scale);
	const ImVec2 position((screen.x - size.x) / 2.0f, hud.get_top() - 110.0f * scale);
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	list->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y), IM_COL32(35, 20, 14, 235), 6.0f * scale);
	list->AddRectFilled(position, ImVec2(position.x + size.x * part, position.y + size.y), IM_COL32(150, 35, 20, 255), 6.0f * scale);
	list->AddText(ImVec2(position.x + 18.0f * scale, position.y + 8.0f * scale), IM_COL32(255, 235, 215, 255), text.c_str());
	ImGui::PopFont();
}

void GameView::draw_message()
{
	if (elapsed_seconds >= message_end) return;
	const float scale = Ui::get_scale();
	const int alpha = int(255.0f * std::min((message_end - elapsed_seconds) / 0.4f, 1.0f));
	ImGui::PushFont(ui.get_text_font());
	const ImVec2 size = ImGui::CalcTextSize(message.c_str());
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	// above the panel
	const ImVec2 position((screen.x - size.x) / 2.0f, hud.get_top() - 55.0f * scale);
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	list->AddRectFilled(ImVec2(position.x - 18.0f * scale, position.y - 8.0f * scale), ImVec2(position.x + size.x + 18.0f * scale, position.y + size.y + 8.0f * scale), IM_COL32(70, 24, 14, alpha * 235 / 255), 6.0f * scale);
	list->AddText(position, IM_COL32(255, 235, 215, alpha), message.c_str());
	ImGui::PopFont();
}

// the building that is about to be placed, tinted by whether it fits
void GameView::add_ghost()
{
	if (const std::optional<CheatWindow::Creation> creation = cheats.get_creation())
	{
		const std::optional<glm::vec2> ground = find_ground(mouse_position);
		if (!ground) return;
		const sim::EntityType& type = get_world().get_rules().types[creation->type];
		const sim::Vec2 place = type.is_building ? sim::World::align_building(type, to_sim(*ground)) : to_sim(*ground);
		add_ghost_at(creation->type, place, !type.is_building || get_world().can_build_at(type, place));
		return;
	}
	if (!building_tech) return;
	const uint32_t type = *rules.rules.techs[*building_tech].type;
	// those are drawn on the ground
	if (is_placing_road()) return;
	if (is_placing_wall())
	{
		uint32_t count = 0;
		const std::vector<sim::Vec2> places = find_wall_places();
		const auto has_wall = [&](glm::ivec2 cell)
		{
			if (cell.x < 0 || cell.y < 0 || cell.x >= int(terrain.size) || cell.y >= int(terrain.size)) return false;
			return wall_cells[std::size_t(cell.y) * terrain.size + std::size_t(cell.x)] || std::ranges::contains(places, to_sim(glm::vec2(cell) + 0.5f));
		};
		for (const sim::Vec2 place : places)
		{
			const bool fits = can_place(place, count);
			if (fits) count++;
			if (!ui.get_data().second_game)
			{
				add_ghost_at(type, place, fits);
				continue;
			}
			for (render::ModelInstance& part : make_second_wall(type, get_player(), glm::ivec2(glm::floor(to_vec2(place))), has_wall))
			{
				part.tint = fits ? glm::vec3(1.0f) : bad_place_tint;
				part.layer = render::ModelLayer::Normal;
				instances.push_back(part);
			}
		}
	}
	else if (is_placing_bridge())
	{
		const std::optional<BridgePlace> place = find_bridge_place();
		if (!place) return;
		const bool fits = can_place(place->position, 0);
		for (render::ModelInstance& part : make_bridge(type, to_vec2(place->bridge.middle), to_vec2(place->bridge.span), 1.0f))
		{
			part.tint = fits ? glm::vec3(1.0f) : bad_place_tint;
			part.layer = render::ModelLayer::Normal;
			instances.push_back(part);
		}
	}
	else if (is_placing_gate())
	{
		if (const std::optional<GatePlace> gate = find_gate_place()) add_gate_ghost(type, *gate, can_place(gate->position, 0));
	}
	else if (const std::optional<sim::Vec2> place = find_building_place()) add_ghost_at(type, *place, can_place(*place, 0), UINT32_MAX, glm::degrees(get_angle(sim::World::get_building_facing(building_direction))));
}

void GameView::add_gate_ghost(uint32_t type, const GatePlace& place, bool fits)
{
	const std::array<sim::Vec2, sim::World::gate_length> cells = sim::World::get_gate_cells(place.position, place.direction);
	if (ui.get_data().second_game)
	{
		std::optional<render::ModelInstance> gate = make_second_gate(type, get_player(), to_vec2(cells.front()), to_vec2(cells.back()), 0.0f);
		if (!gate) return;
		gate->tint = fits ? glm::vec3(1.0f) : bad_place_tint;
		gate->layer = render::ModelLayer::Normal;
		instances.push_back(*gate);
		return;
	}
	for (const bool is_last : {false, true})
	{
		const sim::Vec2 way = is_last ? cells[0] - cells[1] : cells[1] - cells[0];
		const auto [look, angle] = get_gate_look(way, true);
		add_ghost_at(type, is_last ? cells.back() : cells.front(), fits, look, angle);
	}
}

void GameView::add_ghost_at(uint32_t type, sim::Vec2 place, bool fits, uint32_t look, float angle)
{
	const glm::vec2 position = to_vec2(place);
	const glm::mat4 transform = glm::translate(glm::mat4(1.0f), glm::vec3(position, std::max(get_height(position), 0.0f) + 0.05f));
	// red all over, as somebody's color may be red as well
	const glm::vec3 tint = fits ? glm::vec3(1.0f) : bad_place_tint;
	const glm::vec3 player_color = get_player_color(ui.get_data(), match.colors, get_player());
	const glm::vec3 color = fits ? player_color : glm::vec3(1.0f, 0.15f, 0.1f);
	if (const std::optional<uint32_t> model = models.find(type, ui.get_data().second_game ? get_region(get_player()) : look, get_epoch(get_player()))) instances.push_back({.model_index = *model, .transform = glm::scale(glm::rotate(transform, glm::radians(angle), glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(ui.get_data().objects[type].scale)), .player_color = player_color, .tint = tint});
	instances.push_back({.model_index = selection_model_index, .transform = glm::scale(transform, glm::vec3(get_world().get_rules().types[type].size > 0 ? float(get_world().get_rules().types[type].size) * building_ring_size : 0.5f)), .player_color = color});
}

void GameView::remove_dead_from_selection()
{
	const std::span<const sim::Entity> entities = get_world().get_entities();
	std::erase_if(selection, [&](sim::EntityId id) { return !get_world().is_in_hangar(entities[id]) && (!entities[id].is_on_map() || !fog.is_visible(id)); });
	const sim::PlayerId player = get_player();
	// who has changed sides doesn't follow orders anymore, and the others wouldn't get any
	if (match.human && selection.size() > 1) std::erase_if(selection, [&](sim::EntityId id) { return entities[id].player != player; });
	// those on a ship come back
	for (std::vector<sim::EntityId>& group : groups) std::erase_if(group, [&](sim::EntityId id) { return !entities[id].is_alive || (match.human && entities[id].player != player); });
	// somebody else is selected now
	if (building_tech && (selection.empty() || !get_world().is_available(player, *building_tech, entities[selection[0]].type))) stop_placing();
}

// everybody of the same kind who can be seen
void GameView::select_same_kind()
{
	if (selection.empty()) return;
	const std::span<const sim::Entity> entities = get_world().get_entities();
	const sim::Entity first = entities[selection[0]];
	if (first.player != get_player()) return;
	const glm::mat4 view_projection = get_window_view_projection(camera);
	const glm::vec2 size = get_window_size();
	selection.clear();
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		if (!entities[id].is_on_map() || entities[id].player != first.player || entities[id].type != first.type) continue;
		const std::optional<glm::vec2> position = to_window(view_projection, get_position(entities[id]));
		if (position && glm::all(glm::greaterThanEqual(*position, glm::vec2(0.0f))) && glm::all(glm::lessThanEqual(*position, size))) selection.push_back(id);
	}
}

void GameView::select(glm::vec2 first_corner, glm::vec2 second_corner, bool add)
{
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	const glm::vec2 lower = glm::min(first_corner, second_corner);
	const glm::vec2 upper = glm::max(first_corner, second_corner);
	if (upper.x - lower.x < min_box_size && upper.y - lower.y < min_box_size)
	{
		const std::optional<sim::EntityId> found = find_entity_at(second_corner);
		const bool fits = add && found && !selection.empty() && entities[*found].player == entities[selection[0]].player && world.get_type(entities[*found]).is_building == world.get_type(entities[selection[0]]).is_building;
		if (!fits) selection.clear();
		if (found && !std::ranges::contains(selection, *found)) selection.push_back(*found);
		return;
	}

	const glm::mat4 view_projection = get_window_view_projection(camera);
	std::vector<sim::EntityId> found;
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		const sim::Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.player == 0 || world.get_type(entity).speed == sim::Fixed() || !fog.is_visible(id)) continue;
		const std::optional<glm::vec2> position = to_window(view_projection, get_position(entity) + glm::vec3(0.0f, 0.0f, 0.2f));
		if (position && glm::all(glm::greaterThanEqual(*position, lower)) && glm::all(glm::lessThanEqual(*position, upper))) found.push_back(id);
	}
	if (found.empty()) return;
	const sim::PlayerId player = match.human ? *match.human : entities[found[0]].player;
	// they get their orders together
	if (!add || (!selection.empty() && (entities[selection[0]].player != player || world.get_type(entities[selection[0]]).is_building))) selection.clear();
	std::erase_if(found, [&](sim::EntityId id) { return entities[id].player != player || std::ranges::contains(selection, id); });
	// soldiers rather than workers, if there are both
	const auto is_worker = [&](sim::EntityId id) { return world.get_type(entities[id]).is_worker; };
	if (!add && !std::ranges::all_of(found, is_worker)) std::erase_if(found, is_worker);
	selection.insert(selection.end(), found.begin(), found.end());
}

// units first, as they are small
std::optional<sim::EntityId> GameView::find_entity_at(glm::vec2 window_position, const std::function<bool(sim::EntityId)>& filter) const
{
	const sim::World& world = get_world();
	const std::span<const sim::Entity> entities = world.get_entities();
	const glm::mat4 view_projection = get_window_view_projection(camera);
	std::optional<sim::EntityId> best;
	// from the middle of a unit, as a part of how far away it may be
	float best_distance = 1.0f;
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		if (!entities[id].is_on_map() || !fog.is_visible(id) || world.get_type(entities[id]).speed == sim::Fixed() || (filter && !filter(id))) continue;
		const glm::vec3 middle = get_position(entities[id]) + glm::vec3(0.0f, 0.0f, 0.2f);
		const std::optional<glm::vec2> window_middle = to_window(view_projection, middle);
		// large ones, such as carriers, can be clicked everywhere; most models are longer than their radius
		const float reach = 1.5f * to_float(world.get_type(entities[id]).radius);
		const std::optional<glm::vec2> window_side = to_window(view_projection, middle + glm::vec3(reach, 0.0f, 0.0f));
		if (!window_middle || !window_side) continue;
		const float size = glm::length(*window_side - *window_middle);
		const float distance = glm::length(*window_middle - window_position) / std::max(click_radius * Ui::get_scale(), size);
		if (distance > best_distance) continue;
		best = id;
		best_distance = distance;
	}
	if (best) return best;
	const std::optional<glm::vec2> ground = find_ground(window_position);
	if (!ground) return std::nullopt;
	float best_cell_distance = 0.0f;
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		const sim::EntityType& type = world.get_type(entities[id]);
		if (!entities[id].is_on_map() || !fog.is_visible(id) || type.size == 0 || (!type.is_building && !type.resource) || (filter && !filter(id))) continue;
		const glm::vec2 offset = glm::abs(to_vec2(sim::World::get_closest_point(entities[id].position, entities[id].span, to_sim(*ground))) - *ground);
		const float distance = std::max(offset.x, offset.y) - float(type.size) / 2.0f;
		// a bit around it as well, since most of them are high
		if (distance > 0.4f || (best && distance >= best_cell_distance)) continue;
		best = id;
		best_cell_distance = distance;
	}
	return best;
}

float GameView::get_elevation(uint32_t type) const
{
	const std::vector<formats::ObjectEntry>& objects = ui.get_data().objects;
	return type < objects.size() ? objects[type].elevation : 0.0f;
}

bool GameView::is_submarine(const sim::Entity& entity) const
{
	return !is_space && get_world().get_type(entity).medium == sim::Medium::Water && get_elevation(entity.type) > 0.0f;
}

glm::vec3 GameView::get_position(const sim::Entity& entity) const
{
	const glm::vec2 position = glm::mix(to_vec2(entity.previous_position), to_vec2(entity.position), tick_seconds / seconds_per_tick);
	// ships and planes stay above the water
	const sim::Medium medium = get_world().get_type(entity).medium;
	const float ground = medium == sim::Medium::Water ? (is_space ? get_elevation(entity.type) : 0.0f) : std::max(get_height(position), 0.0f);
	return {position, medium == sim::Medium::Air ? ground + get_elevation(entity.type) * glm::mix(to_float(entity.previous_altitude), to_float(entity.altitude), tick_seconds / seconds_per_tick) : ground};
}

float GameView::get_height(glm::vec2 position) const
{
	float height = get_ground_height(position);
	for (const BridgeDeck& deck : bridge_decks)
	{
		constexpr float half_width = 1.3f;
		const float length = glm::length(deck.span);
		const glm::vec2 way = deck.span / length;
		const float along = glm::dot(position - deck.middle, way);
		const float beside = glm::dot(position - deck.middle, glm::vec2(-way.y, way.x));
		if (std::abs(along) <= length && std::abs(beside) <= half_width) height = std::max(height, glm::mix(deck.heights.first, deck.heights.second, (along / length + 1.0f) / 2.0f));
	}
	return height;
}

float GameView::get_ground_height(glm::vec2 position) const
{
	const glm::vec2 inside = glm::clamp(position, glm::vec2(0.0f), glm::vec2(float(terrain.size) - 0.001f));
	const glm::uvec2 cell(inside);
	const glm::vec2 part = inside - glm::vec2(cell);
	const float lower = glm::mix(terrain.get_corner_height(cell.x, cell.y), terrain.get_corner_height(cell.x + 1, cell.y), part.x);
	const float upper = glm::mix(terrain.get_corner_height(cell.x, cell.y + 1), terrain.get_corner_height(cell.x + 1, cell.y + 1), part.x);
	return glm::mix(lower, upper, part.y);
}

std::optional<glm::vec2> GameView::find_ground(glm::vec2 window_position) const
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

render::View GameView::get_view(vk::Extent2D resolution) const
{
	const glm::mat4 view_projection = camera.get_view_projection(float(resolution.width) / float(resolution.height));
	return render::View{
		.model = {.view_projection = view_projection, .instances = instances, .seconds = elapsed_seconds},
		.terrain = {.view_projection = view_projection, .seconds = elapsed_seconds, .brightness = fog.get_brightness(), .roads = packed_roads},
		.particles = effects.get_particles(),
		.has_shadows = true
	};
}

void GameView::draw_debug_ui()
{
	const sim::World& world = get_world();
	ImGui::Text("%s", match.name.c_str());
	ImGui::Text("%u x %u, %zu entities, %zu models drawn", terrain.width, terrain.height, world.get_entities().size(), instances.size());
	for (std::size_t i = 1; i < world.get_players().size(); i++)
	{
		const sim::Player& player = world.get_players()[i];
		const auto count = [&](const auto& condition) { return std::ranges::count_if(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == i && condition(world.get_type(entity)); }); };
		ImGui::Text("Player %zu: epoch %u, %d workers, %d soldiers, %d buildings, food %u, wood %u, stone %u, gold %u, iron %u%s", i, player.epoch + 1, int(count([](const sim::EntityType& type) { return type.is_worker; })), int(count([](const sim::EntityType& type) { return !type.is_worker && type.damage > 0 && !type.is_building; })), int(count([](const sim::EntityType& type) { return type.is_building; })), player.resources[0], player.resources[1], player.resources[2], player.resources[3], player.resources[4], player.is_defeated ? ", defeated" : "");
	}
	ImGui::Text("Left click or drag selects, a double click everybody of a kind; right click gives orders; the keys are in the options");
}

void GameView::draw_overlay()
{
	const float hud_top = 40.0f * Ui::get_scale();
	if (is_watching())
	{
		mission->draw_scene(get_world(), hud_top);
		ui.show_pointer(Pointer::Normal);
		if (saved_games.is_open()) draw_saved_games();
		else if (options.is_open()) options.draw();
		else if (is_menu_open) draw_menu();
		return;
	}
	draw_ways();
	draw_health_bars();
	draw_power_area();
	draw_confirmations();
	draw_message();
	draw_destruction();
	if (net) chat.draw_in_game(*net, match.colors, hud.get_top() - 12.0f * Ui::get_scale());
	ui.show_pointer(find_pointer());
	if (selection_start)
	{
		const glm::vec2 lower = glm::min(*selection_start, mouse_position);
		const glm::vec2 upper = glm::max(*selection_start, mouse_position);
		ImGui::GetBackgroundDrawList()->AddRect(ImVec2(lower.x, lower.y), ImVec2(upper.x, upper.y), IM_COL32(255, 255, 255, 220));
	}
	const glm::vec2 size = get_window_size();
	std::vector<glm::vec2> marks;
	if (mission)
	{
		for (const MissionScreen::Flare& flare : mission->get_flares()) marks.push_back(flare.position);
	}
	std::vector<glm::vec2> attacks;
	for (const GameSounds::Attack& attack : sounds.get_attacks()) attacks.push_back(attack.position);
	Hud::State state{.world = get_world(), .fog = fog, .player = get_player(), .selection = selection, .visible_ground = {}, .speed = speed, .is_paused = is_paused, .civilizations = match.civilizations, .colors = match.colors, .names = mission ? &mission->get_names() : nullptr, .marks = marks, .attacks = attacks, .seconds = elapsed_seconds, .groups = groups, .formation = formation, .target_order = target_order, .ignores_keys = is_menu_open || is_watching() || building_tech.has_value() || is_choosing_ability_target};
	const std::array<glm::vec2, 4> corners{glm::vec2(0.0f, 0.0f), glm::vec2(size.x, 0.0f), size, glm::vec2(0.0f, size.y)};
	for (std::size_t i = 0; i < corners.size(); i++) state.visible_ground[i] = find_ground(corners[i]).value_or(glm::vec2(0.0f));
	Hud::Actions actions = hud.draw(state);
	// the menu is in front of it
	if (is_menu_open) actions = {};
	for (sim::Command& command : actions.commands) pending_commands.push_back(std::move(command));
	if (actions.building_tech) building_tech = actions.building_tech;
	if (actions.wants_ability_target || actions.wanted_power)
	{
		stop_placing();
		is_choosing_ability_target = true;
		chosen_power = actions.wanted_power;
	}
	if (actions.target_order)
	{
		stop_placing();
		target_order = actions.target_order;
	}
	if (actions.formation) set_formation(*actions.formation);
	if (actions.group) select_group(*actions.group);
	if (actions.camera_target && target_order && can_command())
	{
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && target_order != TargetOrder::Guard)
		{
			give_target_order(*actions.camera_target, std::nullopt, keys.is_down(KeyAction::Add));
			was_order_on_map = true;
		}
	}
	else if (actions.camera_target && !was_order_on_map) camera.look_at(*actions.camera_target);
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) was_order_on_map = false;
	if (actions.order_target && can_command()) give_ground_order(*actions.order_target, keys.is_down(KeyAction::Add));
	if (!actions.selected_entities.empty()) selection = actions.selected_entities;
	if (actions.message) show_message(*actions.message);
	if (actions.wants_idle_worker) select_idle_worker();
	if (actions.wanted_resource && !start.replay && match.human) send_citizens(actions.wanted_resource->first, actions.wanted_resource->second);
	watch_crowns();
	if (mission)
	{
		mission->draw_scene(get_world(), hud_top);
		mission->draw_windows(get_world(), camera, hud_top);
		if (mission->takes_diplomacy()) diplomacy.toggle();
	}
	if (actions.wants_diplomacy) diplomacy.toggle();
	if (!is_menu_open) diplomacy.draw({.world = get_world(), .player = get_player(), .names = player_names, .colors = match.colors, .civilizations = match.civilizations, .rules = rules, .is_mission = mission != nullptr, .can_give = !start.replay && match.human.has_value()}, pending_commands);
	CheatWindow::Actions cheat_actions = is_menu_open ? CheatWindow::Actions() : cheats.draw(get_world(), get_player(), fog.is_enabled());
	for (sim::Command& command : cheat_actions.commands) pending_commands.push_back(std::move(command));
	if (cheat_actions.reveals_map) fog.disable();
	if (saved_games.is_open()) draw_saved_games();
	else if (options.is_open()) options.draw();
	else if (net && (net->is_closed() || net->get_lost_seconds().value_or(0.0f) > lost_seconds_to_tell) && net->get_waiting_tick_count() == 0 && !get_world().get_winner()) draw_lost_game();
	else if (is_menu_open) draw_menu();
	else draw_result();
	if (net && !net->is_closed()) draw_waiting();
}

// where the power would do something
void GameView::draw_power_area()
{
	const std::optional<glm::vec2> ground = chosen_power && !ImGui::GetIO().WantCaptureMouse ? find_ground(mouse_position) : std::nullopt;
	if (!ground) return;
	constexpr int corner_count = 64;
	const float radius = std::max(to_float(get_world().get_rules().powers[*chosen_power].radius), 0.5f);
	const glm::mat4 view_projection = get_window_view_projection(camera);
	std::vector<ImVec2> corners;
	for (int i = 0; i < corner_count; i++)
	{
		const float angle = float(i) / float(corner_count) * 2.0f * std::numbers::pi_v<float>;
		const glm::vec2 place = *ground + radius * glm::vec2(std::cos(angle), std::sin(angle));
		if (const std::optional<glm::vec2> corner = to_window(view_projection, glm::vec3(place, std::max(get_height(place), 0.0f)))) corners.emplace_back(corner->x, corner->y);
	}
	const bool can_be_there = get_world().can_use_power_at(get_player(), *chosen_power, to_sim(*ground));
	ImGui::GetBackgroundDrawList()->AddPolyline(corners.data(), int(corners.size()), can_be_there ? IM_COL32(255, 170, 60, 230) : IM_COL32(255, 60, 40, 230), ImDrawFlags_Closed, 3.0f * Ui::get_scale());
}

void GameView::draw_health_bars()
{
	const sim::World& world = get_world();
	const glm::mat4 view_projection = get_window_view_projection(camera);
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	const float scale = Ui::get_scale();
	for (sim::EntityId id = 0; id < world.get_entities().size(); id++)
	{
		const sim::Entity& entity = world.get_entities()[id];
		const sim::EntityType& type = world.get_type(entity);
		if (!entity.is_on_map() || entity.player == 0 || type.hit_points == 0 || !fog.is_visible(id) || !fog.is_seen_now(entity)) continue;
		const bool is_selected = std::ranges::contains(selection, id);
		if (!is_selected && (entity.hit_points >= type.hit_points || entity.ticks_to_build > 0)) continue;
		const float height = type.size > 0 ? 0.6f + float(type.size) * 0.5f : 0.6f;
		const std::optional<glm::vec2> window_position = to_window(view_projection, get_position(entity) + glm::vec3(0.0f, 0.0f, height));
		if (!window_position) continue;
		const glm::vec2 position = *window_position;
		const float width = (type.size > 0 ? 34.0f : 20.0f) * scale;
		const float part = float(entity.hit_points) / float(type.hit_points);
		const ImU32 color = part > 0.6f ? IM_COL32(80, 210, 70, 255) : part > 0.3f ? IM_COL32(230, 200, 60, 255) : IM_COL32(220, 60, 40, 255);
		list->AddRectFilled(ImVec2(position.x - width - 1.0f, position.y - 1.0f), ImVec2(position.x + width + 1.0f, position.y + 5.0f * scale), IM_COL32(10, 10, 10, 200));
		list->AddRectFilled(ImVec2(position.x - width, position.y), ImVec2(position.x - width + 2.0f * width * part, position.y + 5.0f * scale - 1.0f), color);
	}
}

void GameView::draw_menu()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 button(460.0f * scale, 84.0f * scale);
	const bool ends_for_all = net && net->is_host();
	const bool has_note = ends_for_all || is_worth_saving();
	const float button_count = can_see_statistics() ? 6.0f : 5.0f;
	const ImVec2 size(button.x + 60.0f * scale, button_count * button.y + (button_count - 5.0f) * ImGui::GetStyle().ItemSpacing.y + (has_note ? 135.0f : 90.0f) * scale);
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), screen, IM_COL32(0, 0, 0, 110));
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.45f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::SetNextWindowFocus();
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 235));
	ImGui::Begin("menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(30.0f * scale, 30.0f * scale));
	if (ui.draw_button("Continue", button)) is_menu_open = false;
	ImGui::SetCursorPosX(30.0f * scale);
	if (ui.draw_button("Save the game", button, !match.computers.empty() && !is_net_game)) saved_games.open_for_saving(suggest_name(start.save_directory, match.name, get_world().get_tick_count()));
	ImGui::SetCursorPosX(30.0f * scale);
	if (ui.draw_button("Load a game", button, !is_net_game)) saved_games.open_for_loading();
	ImGui::SetCursorPosX(30.0f * scale);
	if (ui.draw_button("Options", button)) options.open();
	if (can_see_statistics())
	{
		ImGui::SetCursorPosX(30.0f * scale);
		if (ui.draw_button("Statistics", button))
		{
			statistics.open();
			is_menu_open = false;
		}
	}
	ImGui::SetCursorPosX(30.0f * scale);
	if (ui.draw_button("Leave the game", button)) is_closing = true;
	ImGui::PopFont();
	if (has_note)
	{
		ImGui::PushFont(ui.get_text_font());
		ImGui::SetCursorPosX(30.0f * scale);
		ImGui::TextUnformatted(ends_for_all ? "This ends the game for everybody." : "The game is kept as \"Autosave\".");
		ImGui::PopFont();
	}
	ImGui::End();
	ImGui::PopStyleColor();
}

// who the others wait for
void GameView::draw_waiting()
{
	// not for every delay
	constexpr float min_seconds = 1.0f;
	const uint64_t seconds = get_world().get_tick_count() / uint64_t(sim::ticks_per_second);
	const std::string text = is_catching_up ? std::format("Catching up with the game: {}:{:02}", seconds / 60, seconds % 60) : is_paused ? "The game is paused" : waiting_seconds >= min_seconds ? net->get_waiting_text() : "";
	if (text.empty()) return;
	const float scale = Ui::get_scale();
	ImGui::PushFont(ui.get_title_font());
	const ImVec2 size = ImGui::CalcTextSize(text.c_str());
	const ImVec2 position((ImGui::GetIO().DisplaySize.x - size.x) / 2.0f, 110.0f * scale);
	const ImVec2 margin(26.0f * scale, 12.0f * scale);
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	list->AddRectFilled(ImVec2(position.x - margin.x, position.y - margin.y), ImVec2(position.x + size.x + margin.x, position.y + size.y + margin.y), IM_COL32(30, 22, 14, 225), 8.0f * scale);
	list->AddText(position, IM_COL32(255, 225, 155, 255), text.c_str());
	ImGui::PopFont();
	const sim::PlayerId awaited = is_paused ? sim::PlayerId(0) : net->get_awaited_player();
	if (awaited == 0) return;
	// nobody has to wait forever
	ImGui::PushFont(ui.get_text_font());
	const std::string label = std::format("Let the computer play for {}", net->get_name(awaited));
	const ImVec2 button(ImGui::CalcTextSize(label.c_str()).x + 40.0f * scale, ImGui::GetTextLineHeight() + 20.0f * scale);
	ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x / 2.0f, position.y + size.y + margin.y + 10.0f * scale), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
	ImGui::Begin("awaited", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(145, 105, 52, 255));
	if (ImGui::Button(label.c_str(), button)) net->remove(awaited);
	ImGui::PopStyleColor(2);
	ImGui::End();
	ImGui::PopFont();
}

// the host is gone or doesn't want this player anymore
void GameView::draw_lost_game()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 button(330.0f * scale, 80.0f * scale);
	const float margin = 30.0f * scale;
	const ImVec2 size(2.0f * button.x + 3.0f * margin, 280.0f * scale);
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.4f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 235));
	ImGui::Begin("lost game", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetCursorPos(ImVec2(margin, 36.0f * scale));
	ImGui::PushTextWrapPos(size.x - margin);
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", net->is_closed() ? net->get_error().c_str() : "The connection to the host is lost. Trying to get it back...");
	ImGui::SetCursorPosX(margin);
	ImGui::TextUnformatted("You can go on without the others. The computer plays for them.");
	ImGui::PopTextWrapPos();
	ImGui::PopFont();
	ImGui::PushFont(ui.get_title_font());
	const float y = size.y - button.y - margin;
	ImGui::SetCursorPos(ImVec2(margin, y));
	const bool goes_on = ui.draw_button("Go on alone", button);
	ImGui::SetCursorPos(ImVec2(2.0f * margin + button.x, y));
	if (ui.draw_button("To the menu", button)) is_closing = true;
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleColor();
	if (!goes_on) return;
	// those of the host have done it until now
	match.computers.clear();
	for (sim::PlayerId player = 1; player < get_world().get_players().size(); player++)
	{
		if (player != match.human) replace_person(match, player, uint32_t(get_world().get_tick_count()));
	}
	net->leave();
	net = nullptr;
	is_paused = false;
	is_starved = false;
	speed = 1;
	tick_seconds = 0.0f;
}

bool GameView::can_see_statistics() const
{
	const sim::World& world = get_world();
	if (start.replay || !match.human || world.get_winner() || world.get_players()[*match.human].is_defeated) return true;
	if (!mission) return false;
	const sim::ScriptState::Player& result = world.get_script_state().players[get_player()];
	return result.has_won || result.has_lost;
}

void GameView::draw_result()
{
	const sim::World& world = get_world();
	if (statistics.is_open())
	{
		statistics.draw({.world = world, .names = player_names, .colors = match.colors, .civilizations = match.civilizations, .rules = rules, .is_mission = mission != nullptr});
		return;
	}
	if (mission)
	{
		const sim::ScriptState::Player& result = world.get_script_state().players[get_player()];
		if (result.has_won && !is_end_known)
		{
			is_end_known = true;
			has_new_victory = !start.replay;
		}
		if ((result.has_won || result.has_lost) && !is_result_hidden) draw_mission_result(result.has_won);
		return;
	}
	const std::optional<uint32_t> winner = world.get_winner();
	const bool is_lost = match.human && world.get_players()[*match.human].is_defeated;
	// there is nothing left to hide from
	if (is_lost && fog.is_enabled()) fog.disable();
	// the end comes after a defeat
	if (winner && !is_end_known)
	{
		is_end_known = true;
		is_result_hidden = false;
	}
	if ((match.computers.empty() && !is_net_game) || is_result_hidden || (!winner && !is_lost)) return;
	std::string text = "You have been defeated";
	if (winner && match.human && *winner == world.get_players()[*match.human].team) text = "Victory!";
	else if (winner) text = std::string("Team ") + std::to_string(*winner) + " wins";
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const bool ends_for_all = net && net->is_host() && !winner;
	const ImVec2 size(1050.0f * scale, (ends_for_all ? 300.0f : 260.0f) * scale);
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.35f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 235));
	ImGui::Begin("result", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2((size.x - ImGui::CalcTextSize(text.c_str()).x) / 2.0f, 50.0f * scale));
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", text.c_str());
	const ImVec2 button(310.0f * scale, 80.0f * scale);
	ImGui::SetCursorPos(ImVec2(30.0f * scale, 145.0f * scale));
	if (ui.draw_button("Keep watching", button)) is_result_hidden = true;
	ImGui::SetCursorPos(ImVec2((size.x - button.x) / 2.0f, 145.0f * scale));
	if (ui.draw_button("Statistics", button)) statistics.open();
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 30.0f * scale, 145.0f * scale));
	if (ui.draw_button("To the menu", button)) is_closing = true;
	ImGui::PopFont();
	if (ends_for_all)
	{
		ImGui::PushFont(ui.get_text_font());
		ImGui::SetCursorPosX(30.0f * scale);
		ImGui::TextUnformatted("The others are still playing. The game ends for everybody if you leave.");
		ImGui::PopFont();
	}
	ImGui::End();
	ImGui::PopStyleColor();
}

void GameView::draw_mission_result(bool is_won)
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 button(330.0f * scale, 80.0f * scale);
	const ImVec2 size(4.0f * button.x + 100.0f * scale, 260.0f * scale);
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.4f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 235));
	ImGui::Begin("mission result", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(ui.get_title_font());
	const char* const text = is_won ? "Victory!" : "You have been defeated";
	ImGui::SetCursorPos(ImVec2((size.x - ImGui::CalcTextSize(text).x) / 2.0f, 50.0f * scale));
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", text);
	const float y = 145.0f * scale;
	ImGui::SetCursorPos(ImVec2(20.0f * scale, y));
	if (ui.draw_button("To the menu", button)) is_closing = true;
	ImGui::SetCursorPos(ImVec2(40.0f * scale + button.x, y));
	if (ui.draw_button("Keep playing", button)) is_result_hidden = true;
	ImGui::SetCursorPos(ImVec2(60.0f * scale + 2.0f * button.x, y));
	if (ui.draw_button("Statistics", button)) statistics.open();
	ImGui::SetCursorPos(ImVec2(80.0f * scale + 3.0f * button.x, y));
	if (ui.draw_button(is_won ? "Go on" : "Try again", button))
	{
		continuation = is_won ? Continuation::NextMission : Continuation::SameMission;
		is_closing = true;
	}
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleColor();
}
} // namespace app
