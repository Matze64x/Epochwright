#include "app/particle_effects.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>

#include "app/second_game.hpp"
#include "formats/sst.hpp"

namespace app
{
namespace
{
constexpr std::size_t max_count = 4000;
constexpr float full_turn = 2.0f * std::numbers::pi_v<float>;
// smoke appears within this part of its time
constexpr float fade_in = 0.12f;
constexpr glm::vec4 fire_light(1.0f, 0.75f, 0.4f, 1.0f);
constexpr glm::vec4 dark_smoke(0.2f, 0.19f, 0.18f, 0.75f);
constexpr glm::vec4 dust(0.62f, 0.54f, 0.43f, 0.7f);

// The beam is upright in its image, but particles go to the right. Its ends are faded, which would be much too long in a stretched one.
formats::PixelImage make_beam(const formats::PixelImage& image)
{
	const uint32_t end_length = image.height / 5;
	formats::PixelImage result{.width = image.height - 2 * end_length, .height = image.width, .has_alpha = image.has_alpha, .pixels = {}};
	result.pixels.reserve(image.pixels.size());
	for (uint32_t y = 0; y < result.height; y++)
	{
		for (uint32_t x = 0; x < result.width; x++)
		{
			const auto pixel = image.pixels.begin() + std::ptrdiff_t((std::size_t(x + end_length) * image.width + y) * 4);
			result.pixels.insert(result.pixels.end(), pixel, pixel + 4);
		}
	}
	return result;
}

// where the second game has something like that
struct SecondSprite
{
	std::string_view texture;
	// all steps of its animation are in one texture
	uint32_t column_count = 1;
	uint32_t row_count = 1;
	// ours are in a color of their own, or are given one when they are used
	glm::vec3 color{1.0f};
	bool is_gray = false;
};

formats::PixelImage cut_out(const formats::PixelImage& image, const SecondSprite& sprite, uint32_t index)
{
	formats::PixelImage result{.width = image.width / sprite.column_count, .height = image.height / sprite.row_count, .has_alpha = true, .pixels = {}};
	result.pixels.reserve(std::size_t(result.width) * result.height * 4);
	const uint32_t left = index % sprite.column_count * result.width;
	const uint32_t top = index / sprite.column_count * result.height;
	for (uint32_t y = 0; y < result.height; y++)
	{
		for (uint32_t x = 0; x < result.width; x++)
		{
			const std::size_t offset = (std::size_t(top + y) * image.width + left + x) * 4;
			const auto get = [&](std::size_t channel) { return std::to_integer<uint32_t>(image.pixels[offset + channel]); };
			const uint32_t brightness = std::max({get(0), get(1), get(2)});
			for (std::size_t i = 0; i < 3; i++) result.pixels.push_back(std::byte(uint8_t(float(sprite.is_gray ? brightness : get(i)) * sprite.color[int(i)])));
			// black is meant to be clear in those without
			result.pixels.push_back(std::byte(uint8_t(image.has_alpha ? get(3) : brightness)));
		}
	}
	return result;
}

// it has none, as its lasers are models
formats::PixelImage make_second_beam()
{
	formats::PixelImage result{.width = 4, .height = 32, .has_alpha = true, .pixels = {}};
	for (uint32_t y = 0; y < result.height; y++)
	{
		const float distance = std::abs((float(y) + 0.5f) / float(result.height) * 2.0f - 1.0f);
		const float core = std::exp(-distance * distance * 40.0f);
		const float glow = std::exp(-distance * distance * 5.0f) * (1.0f - distance);
		for (uint32_t x = 0; x < result.width; x++)
		{
			for (const float value : {0.35f + 0.65f * core, 0.65f + 0.35f * core, 1.0f, std::min(core + 0.6f * glow, 1.0f)}) result.pixels.push_back(std::byte(uint8_t(value * 255.0f)));
		}
	}
	return result;
}

// its lights have few steps between bright and dark, which shows when they are large
formats::PixelImage make_second_glow()
{
	formats::PixelImage result{.width = 128, .height = 128, .has_alpha = true, .pixels = {}};
	for (uint32_t y = 0; y < result.height; y++)
	{
		for (uint32_t x = 0; x < result.width; x++)
		{
			const glm::vec2 place = (glm::vec2(float(x), float(y)) + 0.5f) / float(result.width) * 2.0f - 1.0f;
			const float rest = std::max(1.0f - glm::length(place), 0.0f);
			result.pixels.insert(result.pixels.end(), 3, std::byte(255));
			result.pixels.push_back(std::byte(uint8_t(rest * rest * rest * (3.0f - 2.0f * rest) * 255.0f)));
		}
	}
	return result;
}

glm::vec4 fade(glm::vec4 color)
{
	return {glm::vec3(color), 0.0f};
}
} // namespace

ParticleEffects::ParticleEffects(const GameData& data, render::Renderer& renderer)
{
	// by Sprite
	constexpr std::array<const char*, std::size_t(Sprite::Count)> names{"sfx_muzzle1", "sfx_light_glow", "sfx_fiery explosion", "sfx_smokepuff", "sfx_sparks1", "sfx_fire1", "sfx_shockwave", "fx_laser_00t"};
	renderer.clear_particle_images();
	if (data.second_game)
	{
		constexpr glm::vec3 fire(1.0f, 0.78f, 0.45f);
		// by Sprite
		const std::array<SecondSprite, std::size_t(Sprite::Count)> sprites{{
			{.texture = "flash.tga", .color = fire}, {}, {.texture = "fx_land_explosion1.tga", .column_count = 8, .row_count = 4}, {.texture = "fx_smoke_03.tga", .is_gray = true},
			{.texture = "flash.tga", .color = fire}, {.texture = "fire_1_1024.tga", .column_count = 8, .row_count = 8}, {.texture = "fx_shockwave.tga", .color = glm::vec3(0.55f), .is_gray = true}, {}
		}};
		for (std::size_t i = 0; i < sprites.size(); i++)
		{
			const SecondSprite& sprite = sprites[i];
			const std::optional<formats::PixelImage> image = sprite.texture.empty() ? std::nullopt : data.second_game->load_texture(sprite.texture);
			if (!image && !sprite.texture.empty()) continue;
			images[i].count = sprite.column_count * sprite.row_count;
			for (uint32_t step = 0; step < images[i].count; step++)
			{
				const uint32_t index = renderer.add_particle_image(image ? cut_out(*image, sprite, step) : Sprite(i) == Sprite::Glow ? make_second_glow() : make_second_beam());
				if (step == 0) images[i].first = index;
			}
		}
		return;
	}
	for (std::size_t i = 0; i < names.size(); i++)
	{
		const formats::SsaArchive::Entry* const entry = data.archive.find("textures/" + std::string(names[i]) + ".sst");
		if (!entry) continue;
		for (const formats::PixelImage& image : formats::read_sst(data.archive.read(*entry)).levels.at(0))
		{
			const uint32_t index = renderer.add_particle_image(Sprite(i) == Sprite::Laser ? make_beam(image) : image);
			if (images[i].count++ == 0) images[i].first = index;
		}
	}
}

glm::vec3 ParticleEffects::get_random_offset(bool is_above)
{
	const float z = get_random(is_above ? 0.0f : -1.0f, 1.0f);
	const float angle = get_random(0.0f, full_turn);
	const float side = std::sqrt(1.0f - z * z);
	return std::cbrt(get_random()) * glm::vec3(side * std::cos(angle), side * std::sin(angle), z);
}

void ParticleEffects::add(const Living& particle)
{
	if (living.size() < max_count && images[std::size_t(particle.sprite)].count > 0) living.push_back(particle);
}

void ParticleEffects::add_muzzle_flash(glm::vec3 position, glm::vec3 direction, float size)
{
	// the fire is at the left of its image
	add({.sprite = Sprite::Muzzle, .position = position + direction * size * 0.8f, .duration = 0.12f, .radius = {size, size * 1.1f}, .last_color = glm::vec4(1.0f, 1.0f, 1.0f, 0.6f), .facing = render::Particle::Facing::Direction, .direction = direction, .is_glowing = true});
	add({.sprite = Sprite::Glow, .position = position + direction * size * 0.4f, .duration = 0.12f, .radius = {size * 1.2f, size * 0.8f}, .color = 0.7f * fire_light, .is_glowing = true});
	const glm::vec4 smoke(0.75f, 0.74f, 0.72f, 0.45f);
	for (int i = 0; i < 2; i++) add({.sprite = Sprite::Smoke, .position = position + direction * size * (0.5f + float(i) * 0.6f), .velocity = direction * size * 1.5f + glm::vec3(0.0f, 0.0f, 0.15f), .delay = 0.04f, .duration = get_random(0.5f, 1.0f), .radius = {size * 0.3f, size * 0.9f}, .color = smoke, .last_color = fade(smoke), .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.6f, 0.6f)});
}

void ParticleEffects::add_laser(glm::vec3 start, glm::vec3 end, float size)
{
	const float length = glm::length(end - start);
	if (length < 0.01f) return;
	add({.sprite = Sprite::Laser, .position = (start + end) / 2.0f, .duration = 0.25f, .radius = {size * 0.4f, size * 0.25f}, .last_color = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f), .facing = render::Particle::Facing::Direction, .direction = (end - start) / length, .length = length, .is_glowing = true});
	const glm::vec4 light(0.45f, 0.75f, 1.0f, 0.9f);
	for (const glm::vec3 position : {start, end}) add({.sprite = Sprite::Glow, .position = position, .duration = 0.18f, .radius = {size * 1.2f, size * 0.4f}, .color = light, .last_color = fade(light), .is_glowing = true});
}

void ParticleEffects::add_sparks(glm::vec3 position, float size)
{
	add({.sprite = Sprite::Sparks, .position = position, .duration = 0.2f, .radius = {size * 0.6f, size * 1.2f}, .rotation = get_random(0.0f, full_turn), .is_glowing = true});
	const glm::vec4 smoke(0.5f, 0.48f, 0.45f, 0.4f);
	add({.sprite = Sprite::Smoke, .position = position, .velocity = {0.0f, 0.0f, 0.25f}, .duration = 0.6f, .radius = {size * 0.4f, size}, .color = smoke, .last_color = fade(smoke), .rotation = get_random(0.0f, full_turn)});
}

void ParticleEffects::add_dust(glm::vec3 position, float size)
{
	for (int i = 0; i < 4; i++)
	{
		const glm::vec3 offset = get_random_offset(true);
		add({.sprite = Sprite::Smoke, .position = position + offset * size * 0.3f, .velocity = offset * size + glm::vec3(0.0f, 0.0f, 0.2f), .duration = get_random(0.6f, 1.1f), .radius = {size * 0.3f, size * 0.8f}, .color = dust, .last_color = fade(dust), .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.5f, 0.5f)});
	}
}

void ParticleEffects::add_explosion(glm::vec3 position, float radius)
{
	add({.sprite = Sprite::Glow, .position = position, .duration = 0.25f, .radius = {radius * 1.2f, radius * 2.2f}, .color = fire_light, .last_color = fade(fire_light), .is_glowing = true});
	add({.sprite = Sprite::Sparks, .position = position, .duration = 0.22f, .radius = {radius * 0.8f, radius * 1.6f}, .rotation = get_random(0.0f, full_turn), .is_glowing = true});
	const int count = 4 + int(radius * 3.0f);
	for (int i = 0; i < count; i++)
	{
		const glm::vec3 offset = get_random_offset(true);
		add({.sprite = Sprite::Fireball, .position = position + offset * radius * 0.4f, .velocity = offset * radius * 0.9f, .delay = get_random(0.0f, 0.1f), .duration = get_random(0.3f, 0.6f), .radius = {radius * 0.3f, radius * 0.7f}, .last_color = {0.35f, 0.25f, 0.2f, 0.0f}, .rotation = get_random(0.0f, full_turn), .spin = get_random(-1.5f, 1.5f)});
	}
	for (int i = 0; i < count; i++)
	{
		const glm::vec3 offset = get_random_offset(true);
		add({.sprite = Sprite::Smoke, .position = position + offset * radius * 0.5f, .velocity = offset * radius * 0.4f + glm::vec3(0.0f, 0.0f, 0.5f), .delay = get_random(0.1f, 0.3f), .duration = get_random(1.0f, 2.2f), .radius = {radius * 0.35f, radius * 0.95f}, .color = dark_smoke, .last_color = {0.5f, 0.5f, 0.5f, 0.0f}, .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.5f, 0.5f)});
		// glowing pieces that fly away
		add({.sprite = Sprite::Glow, .position = position, .velocity = get_random_offset(true) * (1.5f + radius * 2.5f) + glm::vec3(0.0f, 0.0f, 1.5f), .gravity = 6.0f, .duration = get_random(0.4f, 0.9f), .radius = {0.07f, 0.03f}, .color = fire_light, .last_color = {1.0f, 0.3f, 0.1f, 0.4f}, .is_glowing = true});
	}
}

void ParticleEffects::add_nuclear_explosion(glm::vec3 position, float radius)
{
	const glm::vec4 light(1.0f, 0.95f, 0.8f, 1.0f);
	for (int i = 0; i < 2; i++) add({.sprite = Sprite::Glow, .position = position + glm::vec3(0.0f, 0.0f, 0.5f), .duration = 1.4f, .radius = {radius * 2.0f, radius * 4.0f}, .color = light, .last_color = {1.0f, 0.6f, 0.3f, 0.0f}, .is_glowing = true});
	add({.sprite = Sprite::Shockwave, .position = position + glm::vec3(0.0f, 0.0f, 0.12f), .duration = 1.1f, .radius = {radius * 0.3f, radius * 2.6f}, .facing = render::Particle::Facing::Ground, .is_glowing = true});
	add_explosion(position, radius);
	const float height = radius * 1.7f;
	for (int i = 0; i < 90; i++)
	{
		const bool is_cap = i % 3 != 0;
		const glm::vec3 offset = get_random_offset();
		const float duration = get_random(4.0f, 7.0f);
		// the cap rises as a whole and spreads, the stem follows it
		const glm::vec3 place = is_cap ? glm::vec3(offset.x * radius * 0.4f, offset.y * radius * 0.4f, offset.z * radius * 0.2f) : glm::vec3(offset.x * radius * 0.25f, offset.y * radius * 0.25f, std::abs(offset.z) * 0.3f);
		const glm::vec3 velocity = is_cap ? glm::vec3(offset.x * radius * 0.2f, offset.y * radius * 0.2f, height / 4.0f) : glm::vec3(0.0f, 0.0f, get_random(0.1f, 0.9f) * height / 4.0f);
		add({.sprite = Sprite::Fireball, .position = position + place, .velocity = velocity, .duration = duration * 0.4f, .radius = {radius * 0.25f, radius * 0.5f}, .last_color = {0.6f, 0.3f, 0.2f, 0.0f}, .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.6f, 0.6f)});
		add({.sprite = Sprite::Smoke, .position = position + place, .velocity = velocity, .delay = get_random(0.1f, 0.5f), .duration = duration, .radius = {radius * 0.25f, radius * (is_cap ? 0.7f : 0.4f)}, .color = {0.38f, 0.33f, 0.3f, 0.8f}, .last_color = {0.6f, 0.58f, 0.55f, 0.0f}, .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.3f, 0.3f)});
	}
}

void ParticleEffects::add_collapse(glm::vec3 position, float size)
{
	const int count = int(size * size * 5.0f) + 4;
	for (int i = 0; i < count; i++)
	{
		const glm::vec3 place(get_random(-0.5f, 0.5f) * size, get_random(-0.5f, 0.5f) * size, get_random(0.0f, 0.4f) * size);
		const glm::vec4 color = glm::vec4(glm::vec3(dust) * get_random(0.7f, 1.05f), dust.a);
		add({.sprite = Sprite::Smoke, .position = position + place, .velocity = glm::vec3(place.x * 0.6f, place.y * 0.6f, get_random(0.15f, 0.7f)), .delay = get_random(0.0f, 0.7f), .duration = get_random(1.6f, 3.4f), .radius = {0.35f, get_random(0.8f, 1.3f)}, .color = color, .last_color = fade(color), .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.4f, 0.4f)});
	}
}

void ParticleEffects::add_fire(glm::vec3 position, float size)
{
	add({.sprite = Sprite::Fire, .position = position + glm::vec3(0.0f, 0.0f, size * 0.7f), .duration = get_random(0.8f, 1.2f), .radius = {size, size * 0.9f}, .color = {1.0f, 0.9f, 0.8f, 1.0f}, .last_color = {1.0f, 0.6f, 0.4f, 0.0f}, .is_glowing = true});
}

void ParticleEffects::add_smoke(glm::vec3 position, float size)
{
	add({.sprite = Sprite::Smoke, .position = position, .velocity = glm::vec3(get_random(0.05f, 0.25f), get_random(-0.05f, 0.15f), get_random(0.5f, 0.8f)), .duration = get_random(1.6f, 2.6f), .radius = {size * 0.4f, size * 1.3f}, .color = {glm::vec3(dark_smoke), 0.5f}, .last_color = {0.45f, 0.45f, 0.45f, 0.0f}, .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.4f, 0.4f)});
}

void ParticleEffects::add_puff(glm::vec3 position, float size, glm::vec3 color, bool is_glowing)
{
	const glm::vec4 first(color, is_glowing ? 0.6f : 0.5f);
	add({.sprite = is_glowing ? Sprite::Glow : Sprite::Smoke, .position = position, .velocity = glm::vec3(get_random(-0.15f, 0.15f), get_random(-0.15f, 0.15f), get_random(0.05f, 0.25f)), .duration = get_random(0.7f, 1.4f), .radius = {size * 0.5f, size}, .color = first, .last_color = fade(first), .rotation = get_random(0.0f, full_turn), .spin = get_random(-0.5f, 0.5f), .is_glowing = is_glowing});
}

void ParticleEffects::add_wave(glm::vec3 position, float radius, glm::vec3 color)
{
	for (int i = 0; i < 3; i++) add({.sprite = Sprite::Shockwave, .position = position, .delay = float(i) * 0.15f, .duration = 0.9f, .radius = {radius * 0.1f, radius}, .color = glm::vec4(color, 1.0f), .last_color = glm::vec4(color, 0.0f), .facing = render::Particle::Facing::Ground, .is_glowing = true});
}

void ParticleEffects::add_trail(glm::vec3 position)
{
	const glm::vec4 smoke(0.8f, 0.79f, 0.77f, 0.5f);
	add({.sprite = Sprite::Smoke, .position = position, .velocity = {0.0f, 0.0f, 0.1f}, .duration = get_random(0.5f, 0.9f), .radius = {0.07f, 0.2f}, .color = smoke, .last_color = fade(smoke), .rotation = get_random(0.0f, full_turn)});
	add({.sprite = Sprite::Glow, .position = position, .duration = 0.08f, .radius = {0.16f, 0.1f}, .color = fire_light, .is_glowing = true});
}

void ParticleEffects::update(float seconds)
{
	for (Living& particle : living)
	{
		const float moving_seconds = particle.delay > 0.0f ? std::max(seconds - particle.delay, 0.0f) : seconds;
		particle.delay = std::max(particle.delay - seconds, 0.0f);
		particle.age += moving_seconds;
		particle.velocity.z -= particle.gravity * moving_seconds;
		particle.position += particle.velocity * moving_seconds;
	}
	std::erase_if(living, [](const Living& particle) { return particle.age >= particle.duration; });
	particles.clear();
	for (const Living& particle : living)
	{
		if (particle.delay > 0.0f) continue;
		const float part = particle.age / particle.duration;
		glm::vec4 color = glm::mix(particle.color, particle.last_color, part);
		if (!particle.is_glowing) color.a *= std::min(part / fade_in, 1.0f);
		const float radius = glm::mix(particle.radius.x, particle.radius.y, std::sqrt(part));
		const Images& sprite = images[std::size_t(particle.sprite)];
		particles.push_back({
			.position = particle.position,
			.radius = radius,
			.facing = particle.facing,
			.direction = particle.direction,
			.stretch = particle.length > 0.0f ? particle.length / (2.0f * radius) : 1.0f,
			.rotation = particle.rotation + particle.spin * particle.age,
			.color = color,
			.image = sprite.first + std::min(uint32_t(part * float(sprite.count)), sprite.count - 1),
			.is_glowing = particle.is_glowing
		});
	}
}
} // namespace app
