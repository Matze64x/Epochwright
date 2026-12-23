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
#include "app/rts_camera.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "formats/scenario_script.hpp"
#include "sim/world.hpp"

namespace app
{
// What a mission tells and shows: its cinematics, dialogues and objectives. The simulation runs the script, and this does what only concerns whoever watches.
class MissionView
{
public:
	// a graphical effect at a place
	struct Effect
	{
		enum class Kind : uint8_t
		{
			Explosion,
			NuclearExplosion,
			Fire,
			Smoke
		};
		Kind kind;
		glm::vec2 position;
	};
	struct Flare
	{
		glm::vec2 position;
		float seconds_left;
	};

	// the files are none if they can't be read; then the voices are missing
	MissionView(Ui& ui, SoundPlayer& sound_player, formats::ScenarioScript script, std::optional<CampaignFiles> files, std::vector<std::string> player_names, sim::PlayerId player);
	~MissionView();
	MissionView(const MissionView&) = delete;
	MissionView& operator=(const MissionView&) = delete;

	// Has to be called after every tick. If the player doesn't watch, nothing is said and the camera is at its goal at once.
	void update(const sim::World& world, RtsCamera& camera, bool is_watched);
	// lets the time pass; nothing moves while it is paused
	void animate(const sim::World& world, RtsCamera& camera, float seconds, bool is_paused);

	// the player only watches
	bool is_cinematic() const { return cinematic; }
	bool shows_map() const { return map_shown; }
	std::vector<Effect> take_effects() { return std::exchange(effects, {}); }
	const std::vector<Flare>& get_flares() const { return flares; }
	// those that have one of their own
	const std::map<sim::EntityId, std::string>& get_names() const { return names; }

	// Behind the interface. The top is where the resources end.
	void draw_scene(const sim::World& world, float top);
	// the objectives and what belongs to them; adds what the player gives to others
	void draw_windows(const sim::World& world, float top, std::vector<sim::Command>& commands);
	void toggle_objectives() { are_objectives_shown = !are_objectives_shown; }
	// that a cinematic has ended, once
	bool take_end() { return std::exchange(has_ended, false); }
	// closes what covers the game; returns whether there was anything
	bool close_window();

private:
	struct Line
	{
		std::string speaker;
		std::string text;
		std::string sound;
		// if there is no voice
		float seconds;
	};
	struct Message
	{
		std::string text;
		float seconds_left;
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
		History,
		Diplomacy
	};

	Ui& ui;
	SoundPlayer& sound_player;
	formats::ScenarioScript script;
	std::optional<CampaignFiles> files;
	std::vector<std::string> player_names;
	sim::PlayerId player;
	std::size_t event_count = 0;
	bool cinematic = false;
	bool map_shown = false;
	bool has_ended = false;
	// from 0 to 1, and where it goes
	float darkness = 0.0f;
	float darkness_goal = 0.0f;
	std::vector<Effect> effects;
	std::vector<Flare> flares;
	std::map<sim::EntityId, std::string> names;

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
	std::vector<Message> messages;
	std::vector<std::string> objectives;
	bool are_objectives_shown = true;
	bool has_new_objective = false;
	Window window = Window::None;

	void show_text(const formats::ScriptEffect& effect, const sim::World& world, const std::vector<sim::EntityId>& subjects, bool is_watched);
	void move_camera(const formats::ScriptEffect& effect, const sim::World& world, RtsCamera& camera, bool is_watched);
	void add_effect(const formats::ScriptEffect& effect, const sim::World& world);
	void play_sound(const std::string& name);
	std::optional<std::vector<std::byte>> find_sound(const std::string& name) const;
	std::string get_name(const sim::World& world, sim::EntityId id) const;
	std::string get_player_name(std::size_t index) const { return index < player_names.size() && !player_names[index].empty() ? player_names[index] : "Player " + std::to_string(index); }
	std::optional<glm::vec2> find_place(const sim::World& world, std::optional<uint32_t> area, std::optional<uint32_t> selector) const;
	void draw_line(float top) const;
	void draw_text(const char* title, const std::string& text);
	void draw_diplomacy(const sim::World& world, std::vector<sim::Command>& commands);
};
} // namespace app
