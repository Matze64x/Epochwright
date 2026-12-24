#pragma once

#include <functional>
#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "app/fog_of_war.hpp"
#include "app/map_assets.hpp"
#include "app/particle_effects.hpp"
#include "app/power_effects.hpp"
#include "render/renderer.hpp"
#include "sim/world.hpp"

namespace app
{
// how an entity was drawn last
struct DrawnEntity
{
	render::ModelInstance instance;
	const formats::GraphicsEntry* graphics;
	// above the ground
	float height;
	// the model that it has when it does nothing special
	uint32_t usual_model;
	// a finished farm
	bool has_crops = false;
	// what else belongs to it, such as the walls at a corner
	std::vector<render::ModelInstance> more_parts{};
};

// What fighting looks like: shots, projectiles in the air, explosions, units that fall over and buildings that burn and collapse. The simulation only knows
// when a shot arrives and what it does.
class BattleEffects
{
public:
	BattleEffects(const GameData& data, const GameRules& rules, ModelLibrary& models, render::Renderer& renderer, const sim::World& world);

	// Has to be called after every tick. The drawn ones are by their id, without those that weren't.
	void update(const sim::World& world, const FogOfWar& fog, const std::vector<std::optional<DrawnEntity>>& drawn_entities, const std::function<float(glm::vec2)>& get_ground_height);
	// without what happened meanwhile
	void skip_to(const sim::World& world);
	// adds to what is drawn
	void draw(float seconds, std::vector<render::ModelInstance>& instances);
	void add_explosion(glm::vec3 position, float radius, bool is_nuclear);
	// for a while
	void add_fire(glm::vec3 position, bool only_smokes) { fires.push_back({.position = position, .only_smokes = only_smokes}); }
	std::span<const render::Particle> get_particles() const { return particles.get_particles(); }
	struct Impact
	{
		glm::vec2 position;
		uint32_t sound;
	};
	// what hit since the last time
	std::vector<Impact> take_impacts() { return std::exchange(impacts, {}); }

private:
	struct Known
	{
		uint32_t ticks_until_attack;
		bool is_alive;
	};
	// what is to be seen where an attack hits
	struct Hit
	{
		enum class Kind : uint8_t
		{
			None,
			Sparks,
			Dust,
			Explosion,
			NuclearExplosion
		};
		Kind kind = Kind::None;
		float size = 0.0f;
	};
	struct Projectile
	{
		// none if nothing can be seen of it
		std::optional<uint32_t> model;
		// whom it follows
		std::optional<sim::EntityId> target;
		glm::vec3 start;
		glm::vec3 end;
		// how far up it flies in the middle
		float arc;
		float duration;
		float scale;
		// when it hits
		std::optional<uint32_t> sound;
		Hit hit;
		bool has_trail;
		// falls faster and faster, instead of flying in an arc
		bool is_bomb = false;
		// lies there until it explodes
		bool is_planted = false;
		float age = 0.0f;
		float trail_seconds = 0.0f;
	};
	struct Fire
	{
		glm::vec3 position;
		bool only_smokes;
		float age = 0.0f;
		float seconds = 0.0f;
	};
	struct Remains
	{
		render::ModelInstance instance;
		enum class Kind : uint8_t
		{
			Building,
			// what is left of one
			Rubble,
			// has an animation for it
			Unit,
			Vehicle,
			Ship,
			Aircraft
		};
		Kind kind;
		const formats::GraphicsEntry* graphics;
		float height;
		float age = 0.0f;
		// in cells, only for rubble
		uint32_t size = 0;
	};

	const GameData& data;
	ModelLibrary& models;
	const render::Renderer& renderer;
	// formats::SoundEntry::number
	std::set<uint32_t> laser_sounds;
	ParticleEffects particles;
	PowerEffects powers;
	std::vector<Known> known;
	std::vector<Fire> fires;
	std::vector<Projectile> projectiles;
	std::vector<Impact> impacts;
	std::vector<Remains> remains;

	void add_rubble(const sim::EntityType& type, const render::ModelInstance& building);
	// where something new stands
	void remove_rubble(const sim::World& world);
	Hit find_hit(const sim::EntityType& attacker_type, const sim::EntityType& target_type) const;
	void show_hit(const Hit& hit, glm::vec3 position);
	// where a unit shoots from, one of them if it has several guns
	std::optional<render::Muzzle> find_muzzle(const sim::EntityType& type, const DrawnEntity& drawn);
	void show_shot(const sim::Entity& attacker, const sim::World& world, const DrawnEntity& drawn, glm::vec3 target_position);
	// what is badly damaged
	void show_damage(const sim::Entity& entity, const sim::EntityType& type, const DrawnEntity& drawn);
	// a bomb or missile that isn't the usual weapon of the attacker
	void add_special_weapon(const sim::Shot& shot, const sim::World& world, const std::function<float(glm::vec2)>& get_ground_height);
	void add_projectile(const sim::Shot& shot, const sim::World& world, const DrawnEntity& attacker_drawn, const glm::mat4& target_transform);
};
} // namespace app
