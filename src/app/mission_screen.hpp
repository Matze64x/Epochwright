#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "app/rts_camera.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "sim/world.hpp"

namespace app
{
// What a mission tells and shows, in any of the games: its cinematics, what is said, messages and objectives. The simulation runs the mission, and this does what only
// concerns whoever watches.
class MissionScreen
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
	// what the player gets to know of the map, for good
	struct Discovery
	{
		glm::vec2 position;
		// in cells
		float radius;
	};

	MissionScreen(Ui& ui, SoundPlayer& sound_player, sim::PlayerId player) : ui(ui), sound_player(sound_player), player(player) {}
	virtual ~MissionScreen();
	MissionScreen(const MissionScreen&) = delete;
	MissionScreen& operator=(const MissionScreen&) = delete;

	// Has to be called after every tick. If the player doesn't watch, nothing is said and the camera is at its goal at once.
	virtual void update(const sim::World& world, RtsCamera& camera, bool is_watched) = 0;
	// lets the time pass; nothing moves while it is paused
	virtual void animate(const sim::World& world, RtsCamera& camera, float seconds, bool is_paused) = 0;

	// the player only watches
	bool is_cinematic() const { return cinematic; }
	// the game waits for the player to read something
	virtual bool is_waiting() const { return false; }
	virtual bool shows_map() const { return false; }
	std::vector<Effect> take_effects() { return std::exchange(effects, {}); }
	std::vector<Discovery> take_discoveries() { return std::exchange(discoveries, {}); }
	const std::vector<Flare>& get_flares() const { return flares; }
	// those that have one of their own
	const std::map<sim::EntityId, std::string>& get_names() const { return names; }

	// Behind the interface. The top is where the resources end.
	virtual void draw_scene(const sim::World& world, float top) = 0;
	// the objectives and what belongs to them
	virtual void draw_windows(const sim::World& world, RtsCamera& camera, float top) = 0;
	// that the window with the players is to be opened or closed, once
	bool takes_diplomacy() { return std::exchange(wants_diplomacy, false); }
	void toggle_objectives() { are_objectives_shown = !are_objectives_shown; }
	// that a cinematic has ended, once
	bool take_end() { return std::exchange(has_ended, false); }
	// closes what covers the game; returns whether there was anything
	virtual bool close_window() = 0;

protected:
	Ui& ui;
	SoundPlayer& sound_player;
	sim::PlayerId player;
	bool cinematic = false;
	bool has_ended = false;
	bool are_objectives_shown = true;
	bool has_new_objective = false;
	bool wants_diplomacy = false;
	// from 0 to 1
	float darkness = 0.0f;
	std::vector<Effect> effects;
	std::vector<Discovery> discoveries;
	std::vector<Flare> flares;
	std::map<sim::EntityId, std::string> names;

	void add_message(std::string text, float seconds);
	void clear_messages() { messages.clear(); }
	// messages and flares get older
	void let_pass(float seconds);
	void draw_frame() const;
	void draw_line(const std::string& speaker, const std::string& text, float top) const;
	void draw_messages(float top) const;
	// at the left; returns whether its content is to be drawn, and end_objectives() has to follow in any case
	bool begin_objectives(float top);
	void end_objectives();
	// returns whether it stays open
	bool draw_text(const char* title, const std::string& text) const;

	static std::string trim(std::string_view text);
	static float get_reading_seconds(const std::string& text);

private:
	struct Message
	{
		std::string text;
		float seconds_left;
	};
	std::vector<Message> messages;
};
} // namespace app
