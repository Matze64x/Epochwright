#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "app/fog_of_war.hpp"
#include "app/game_setup.hpp"
#include "app/map_assets.hpp"
#include "app/particle_effects.hpp"
#include "render/renderer.hpp"
#include "sim/world.hpp"

namespace app
{
// What the powers of units look like, such as the calamities of prophets.
class PowerEffects
{
public:
	// what a volcano throws, or a meteor
	struct Rock
	{
		std::optional<uint32_t> model;
		glm::vec3 start;
		glm::vec3 end;
		float arc;
		float duration;
		float scale;
		std::optional<uint32_t> sound;
	};
	struct Noise
	{
		glm::vec2 position;
		// formats::SoundEntry::number
		uint32_t sound;
	};

	PowerEffects(const GameData& data, const GameRules& rules, ModelLibrary& models, ParticleEffects& particles);

	// has to be called after every tick
	void update(const sim::World& world, const FogOfWar& fog, const std::function<float(glm::vec2)>& get_ground_height);
	// without what happened meanwhile
	void skip_to(const sim::World& world);
	// adds to what is drawn
	void draw(float seconds, std::vector<render::ModelInstance>& instances);
	std::vector<Rock> take_rocks() { return std::exchange(rocks, {}); }
	std::vector<Noise> take_noises() { return std::exchange(noises, {}); }

private:
	struct Model
	{
		std::optional<uint32_t> index;
		float scale = 1.0f;
		// above the ground
		float height = 0.0f;
		std::optional<uint32_t> death_sound;
	};
	// a calamity that has a model
	struct Shown
	{
		sim::Power::Kind kind;
		glm::vec3 position;
		glm::vec3 goal;
		// from 0 to 1, as it appears and vanishes
		float size = 0.0f;
		bool is_over = false;
		bool is_visible = true;
	};

	const GameRules& rules;
	ParticleEffects& particles;
	// by sim::Rules::powers
	std::vector<std::optional<uint32_t>> sounds;
	Model hurricane;
	Model storm;
	Model volcano;
	Model rock;
	// by entity, to notice that something was used
	std::vector<uint32_t> energies;
	// by their seed
	std::map<uint64_t, Shown> shown;
	std::vector<Rock> rocks;
	std::vector<Noise> noises;
	float age = 0.0f;

	const Model* find_model(sim::Power::Kind kind) const;
	void show_use(const sim::World& world, const sim::Entity& user, const FogOfWar& fog, const std::function<float(glm::vec2)>& get_ground_height);
	void show_unit(const sim::Entity& entity, glm::vec3 position);
	void show_disaster(const sim::World& world, const sim::Disaster& disaster, const std::function<float(glm::vec2)>& get_ground_height);
	bool happens(float probability) { return particles.get_random() < probability; }
	glm::vec2 get_random_place(glm::vec2 middle, float radius);
};
} // namespace app
