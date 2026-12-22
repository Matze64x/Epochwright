#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "app/map_loader.hpp"
#include "app/rts_camera.hpp"
#include "app/viewer.hpp"
#include "sim/replay.hpp"

namespace app
{
// Runs the game on the map of a scenario. The units of all players can be selected and moved, but only one player's at a time.
class MapViewer : public Viewer
{
public:
	struct Start
	{
		// in cells; none shows the whole map
		std::optional<float> distance;
		// a cell; none is the middle of the map
		std::optional<glm::vec2> target;
		// its commands are given again
		std::optional<sim::Replay> replay;
		// where the game is written to at the end
		std::optional<std::string> record_path;
	};

	MapViewer(render::Renderer& renderer, LoadedMap loaded_map, Start start);
	~MapViewer() override;

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override;
	void draw_overlay() override;

private:
	LoadedMap map;
	Start start;
	RtsCamera camera;
	sim::Recorder game;
	std::size_t next_replay_tick = 0;
	// given in the next tick
	std::vector<sim::Command> pending_commands;
	std::vector<sim::EntityId> selection;
	// where the left button went down, in window coordinates
	std::optional<glm::vec2> selection_start;
	glm::vec2 mouse_position{0.0f};
	// 0 pauses the game
	int speed = 1;
	bool is_paused = false;
	// since the last tick
	float tick_seconds = 0.0f;
	float elapsed_seconds = 0.0f;
	// how far each entity has moved, for its animation
	std::vector<float> walked_distances;
	uint32_t selection_model_index;
	std::vector<render::ModelInstance> instances;

	void move_camera(const vkte::EventHandler& event_handler, float seconds);
	void give_commands(const vkte::EventHandler& event_handler);
	void run_ticks(float seconds);
	void update_instances();
	void select(glm::vec2 first_corner, glm::vec2 second_corner, bool add);
	// between the last two ticks
	glm::vec3 get_position(const sim::Entity& entity) const;
	float get_height(glm::vec2 position) const;
	std::optional<glm::vec2> find_ground(glm::vec2 window_position) const;
};
} // namespace app
