#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "app/fog_of_war.hpp"
#include "app/map_assets.hpp"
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
};

// What fighting looks like: projectiles in the air, units that fall over and buildings that collapse. The simulation has none of
// it, as its attacks hit at once.
class BattleEffects
{
public:
	BattleEffects(const GameData& data, ModelLibrary& models, const sim::World& world);

	// Has to be called after every tick. The drawn ones are by their id, without those that weren't.
	void update(const sim::World& world, const FogOfWar& fog, const std::vector<std::optional<DrawnEntity>>& drawn_entities);
	// without what happened meanwhile
	void skip_to(const sim::World& world);
	// adds to what is drawn
	void draw(float seconds, std::vector<render::ModelInstance>& instances);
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
	struct Projectile
	{
		render::ModelInstance instance;
		glm::vec3 start;
		glm::vec3 end;
		// how far up it flies in the middle
		float arc;
		float duration;
		float scale;
		// when it hits
		std::optional<uint32_t> sound;
		float age = 0.0f;
	};
	struct Remains
	{
		render::ModelInstance instance;
		enum class Kind : uint8_t
		{
			Building,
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
	};

	const GameData& data;
	ModelLibrary& models;
	std::vector<Known> known;
	std::vector<Projectile> projectiles;
	std::vector<Impact> impacts;
	std::vector<Remains> remains;

	void add_projectile(const sim::Entity& attacker, const sim::Entity& target, const sim::World& world, const glm::mat4& attacker_transform, const glm::mat4& target_transform);
};
} // namespace app
