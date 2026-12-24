#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "app/campaigns.hpp"
#include "app/mission_screen.hpp"
#include "app/rts_camera.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "formats/scenario_script.hpp"
#include "sim/world.hpp"

namespace app
{
// For the missions of the first game, whose effects say what to show.
class MissionView : public MissionScreen
{
public:
	// the files are none if they can't be read; then the voices are missing
	MissionView(Ui& ui, SoundPlayer& sound_player, formats::ScenarioScript script, std::optional<CampaignFiles> files, sim::PlayerId player);

	void update(const sim::World& world, RtsCamera& camera, bool is_watched) override;
	void animate(const sim::World& world, RtsCamera& camera, float seconds, bool is_paused) override;
	bool shows_map() const override { return map_shown; }
	void draw_scene(const sim::World& world, float top) override;
	void draw_windows(const sim::World& world, RtsCamera& camera, float top) override;
	bool close_window() override;

private:
	struct Line
	{
		std::string speaker;
		std::string text;
		std::string sound;
		// if there is no voice
		float seconds;
	};
	struct Shot
	{
		glm::vec2 target;
		float distance;
		float angle;
	};
	enum class Window : uint8_t
	{
		None,
		Hints,
		History
	};

	formats::ScenarioScript script;
	std::optional<CampaignFiles> files;
	std::size_t event_count = 0;
	bool map_shown = false;
	// where the darkness goes
	float darkness_goal = 0.0f;

	Shot first_shot{};
	Shot last_shot{};
	float shot_age = 0.0f;
	float shot_seconds = 0.0f;
	bool is_camera_moving = false;
	// whom the camera stays at
	std::optional<sim::EntityId> followed;

	// what is said now is the first one
	std::deque<Line> lines;
	float line_seconds_left = 0.0f;
	bool is_line_started = false;
	std::vector<std::string> objectives;
	Window window = Window::None;

	void show_text(const formats::ScriptEffect& effect, const sim::World& world, const std::vector<sim::EntityId>& subjects, bool is_watched);
	void move_camera(const formats::ScriptEffect& effect, const sim::World& world, RtsCamera& camera, bool is_watched);
	void add_effect(const formats::ScriptEffect& effect, const sim::World& world);
	void play_sound(const std::string& name);
	std::optional<std::vector<std::byte>> find_sound(const std::string& name) const;
	std::string get_name(const sim::World& world, sim::EntityId id) const;
	std::optional<glm::vec2> find_place(const sim::World& world, std::optional<uint32_t> area, std::optional<uint32_t> selector) const;
};
} // namespace app
