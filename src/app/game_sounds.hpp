#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "app/sound_player.hpp"
#include "music/player.hpp"
#include "sim/world.hpp"

namespace app
{
// Finds out what happens in a game by comparing it with the tick before, and makes it heard.
class GameSounds
{
public:
	// the world as it is at first; what is there already makes no sound
	// the background is the name of what is always heard, or empty for the usual one
	GameSounds(SoundPlayer& player, const GameData& data, const sim::World& world, std::string_view background = {});
	~GameSounds();

	struct Listener
	{
		// what the camera looks at, and from how far away, in cells
		glm::vec2 position;
		float distance;
		sim::PlayerId player;
	};
	// has to be called after every tick; what isn't visible can't be heard
	void update(const sim::World& world, const Listener& listener, const std::vector<bool>& visible_entities);
	// something that isn't part of the simulation, such as a shell that hits
	void play_at(uint32_t number, glm::vec2 position, const Listener& listener);
	struct Attack
	{
		// in cells
		glm::vec2 position;
		uint64_t last_tick;
	};
	// where the player's units and buildings have been hit within the last seconds
	const std::vector<Attack>& get_attacks() const { return attacks; }
	// where the newest attack has begun, also when it is over; none if there hasn't been any
	std::optional<glm::vec2> get_last_attack() const { return last_attack; }
	// without the sounds of what happened meanwhile
	void skip_to(const sim::World& world);
	// from how much the player's own units and buildings fight
	music::Mood get_mood() const;
	void play_selection(const sim::World& world, const sim::Entity& entity);
	void play_order(const sim::World& world, const sim::Entity& entity);

private:
	struct Known
	{
		uint32_t hit_points;
		uint32_t ticks_until_attack;
		bool is_alive;
	};

	SoundPlayer& sounds;
	const GameData& data;
	std::vector<Known> known;
	uint32_t known_epoch = 0;
	// whose epoch that is; none if it isn't known
	std::optional<sim::PlayerId> known_player;
	uint64_t next_alarm_tick = 0;
	std::vector<Attack> attacks;
	std::optional<glm::vec2> last_attack;
	uint32_t variant = 0;
	// rises with every blow and falls over time
	float fighting = 0.0f;

	// the animations with their sounds, as it looks in the epoch of its player; null if it has none
	const formats::GraphicsEntry* find_graphics(const sim::World& world, const sim::Entity& entity) const;
	const GameData::EpochChanges* find_changes(const sim::World& world, const sim::Entity& entity) const;
	void play_movement(const sim::World& world, const Listener& listener, const std::vector<bool>& visible_entities);
	void remember(const sim::World& world);
	void add_attack(glm::vec2 position, uint64_t tick);
	// without a gain, it is for the player and not somewhere on the map
	void play(std::optional<uint32_t> number, std::optional<float> gain = std::nullopt);
	std::optional<uint32_t> find_sound(std::string_view name) const;
	const formats::ObjectEntry* find_object(const sim::Entity& entity) const;
};
} // namespace app
