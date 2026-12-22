#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "app/fog_of_war.hpp"
#include "app/map_assets.hpp"
#include "render/renderer.hpp"
#include "sim/world.hpp"

namespace app
{
// What fighting looks like: projectiles in the air, units that fall over and buildings that collapse. The simulation has none of
// it, as its attacks hit at once.
class BattleEffects
{
public:
	BattleEffects(const GameData& data, ModelLibrary& models, const sim::World& world);

	// Has to be called after every tick. The instances are how the entities were drawn last, by their id; those that weren't have
	// no model.
	void update(const sim::World& world, const FogOfWar& fog, const std::vector<std::optional<render::ModelInstance>>& drawn_entities);
	// without what happened meanwhile
	void skip_to(const sim::World& world);
	// adds to what is drawn
	void draw(float seconds, std::vector<render::ModelInstance>& instances);

private:
	struct Known
	{
		uint32_t ticks_until_attack;
		bool is_alive;
	};
	struct Projectile
	{
		render::ModelInstance instance;
		glm::vec3 start;
		glm::vec3 end;
		// how far up it flies in the middle
		float arc;
		float duration;
		float scale;
		float age = 0.0f;
	};
	struct Remains
	{
		render::ModelInstance instance;
		bool is_building;
		float age = 0.0f;
	};

	const GameData& data;
	ModelLibrary& models;
	std::vector<Known> known;
	std::vector<Projectile> projectiles;
	std::vector<Remains> remains;

	void add_projectile(const sim::Entity& attacker, const sim::Entity& target, const sim::World& world, const glm::mat4& attacker_transform, const glm::mat4& target_transform);
};
} // namespace app
