#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "app/game_data.hpp"
#include "render/renderer.hpp"

namespace app
{
// Fire, smoke and dust, made of the original's images. Sizes are in cells.
class ParticleEffects
{
public:
	// replaces the images that the renderer had
	ParticleEffects(const GameData& data, render::Renderer& renderer);

	void add_muzzle_flash(glm::vec3 position, glm::vec3 direction, float size);
	// the beam and the light at both ends
	void add_laser(glm::vec3 start, glm::vec3 end, float size);
	// where something without explosives hits
	void add_sparks(glm::vec3 position, float size);
	void add_dust(glm::vec3 position, float size);
	void add_explosion(glm::vec3 position, float radius);
	void add_nuclear_explosion(glm::vec3 position, float radius);
	// what is left of a building
	void add_collapse(glm::vec3 position, float size);
	// for every so often as it burns
	void add_fire(glm::vec3 position, float size);
	void add_smoke(glm::vec3 position, float size);
	// a small cloud that drifts away
	void add_puff(glm::vec3 position, float size, glm::vec3 color, bool is_glowing);
	// a ring that spreads on the ground
	void add_wave(glm::vec3 position, float radius, glm::vec3 color);
	// behind a missile
	void add_trail(glm::vec3 position);

	// lets the time pass
	void update(float seconds);
	std::span<const render::Particle> get_particles() const { return particles; }
	// from 0 to 1
	float get_random() { return std::uniform_real_distribution(0.0f, 1.0f)(random); }

private:
	enum class Sprite : uint8_t
	{
		Muzzle,
		Glow,
		Fireball,
		Smoke,
		Sparks,
		Fire,
		Shockwave,
		Laser,
		Count
	};
	struct Images
	{
		uint32_t first = 0;
		// 0 if the game doesn't have it
		uint32_t count = 0;
	};
	struct Living
	{
		Sprite sprite = Sprite::Smoke;
		glm::vec3 position{0.0f};
		// per second
		glm::vec3 velocity{0.0f};
		float gravity = 0.0f;
		float delay = 0.0f;
		float duration = 1.0f;
		// at first and at last
		glm::vec2 radius{0.1f};
		glm::vec4 color{1.0f};
		glm::vec4 last_color{1.0f, 1.0f, 1.0f, 0.0f};
		float rotation = 0.0f;
		float spin = 0.0f;
		render::Particle::Facing facing = render::Particle::Facing::Viewer;
		glm::vec3 direction{1.0f, 0.0f, 0.0f};
		float length = 0.0f;
		bool is_glowing = false;
		float age = 0.0f;
	};

	std::array<Images, std::size_t(Sprite::Count)> images;
	std::vector<Living> living;
	// as they are drawn now
	std::vector<render::Particle> particles;
	// nothing that matters depends on it
	std::minstd_rand random;

	void add(const Living& particle);
	float get_random(float lower, float upper) { return lower + (upper - lower) * get_random(); }
	// in a ball of radius 1, or its upper half
	glm::vec3 get_random_offset(bool is_above = false);
};
} // namespace app
