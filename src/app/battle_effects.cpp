#include "app/battle_effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include <glm/gtc/matrix_transform.hpp>

#include "app/animator.hpp"

namespace app
{
namespace
{
// the table's speeds are per tick or so; this looks right
constexpr float cells_per_second_per_speed = 9.0f;
constexpr float lying_seconds = 9.0f;
constexpr float ship_sink_seconds = 5.0f;
constexpr float ship_sink_depth = 1.2f;
constexpr float crash_seconds = 1.3f;
constexpr float burn_seconds = 0.6f;
constexpr float sink_seconds = 2.5f;
constexpr float sink_depth = 0.3f;
constexpr float collapse_seconds = 1.6f;
constexpr float unit_height = 0.35f;
constexpr float building_height_per_cell = 0.7f;
constexpr std::size_t max_effect_count = 400;

float get_height(const sim::EntityType& type)
{
	return type.speed > sim::Fixed() ? unit_height : float(type.size) * building_height_per_cell;
}
} // namespace

BattleEffects::BattleEffects(const GameData& data, ModelLibrary& models, const sim::World& world) : data(data), models(models)
{
	skip_to(world);
}

void BattleEffects::skip_to(const sim::World& world)
{
	known.clear();
	for (const sim::Entity& entity : world.get_entities()) known.push_back({.ticks_until_attack = entity.ticks_until_attack, .is_alive = entity.is_on_map()});
}

void BattleEffects::update(const sim::World& world, const FogOfWar& fog, const std::vector<std::optional<DrawnEntity>>& drawn_entities)
{
	const std::span<const sim::Entity> entities = world.get_entities();
	const auto was_drawn = [&](std::size_t id) { return id < drawn_entities.size() && drawn_entities[id]; };
	for (std::size_t i = 0; i < known.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		if (!was_drawn(i)) continue;
		const sim::EntityType& type = world.get_type(entity);
		if (known[i].is_alive && !entity.is_alive && remains.size() < max_effect_count && fog.is_cell_visible(uint32_t(entity.position.x.floor()), uint32_t(entity.position.y.floor())))
		{
			// what is used up just vanishes
			if (type.hit_points == 0) continue;
			const DrawnEntity& drawn = *drawn_entities[i];
			Remains::Kind kind = Remains::Kind::Vehicle;
			if (type.speed == sim::Fixed()) kind = Remains::Kind::Building;
			else if (drawn.graphics->animations[std::size_t(Animator::Action::Death)].seconds_per_frame > 0.0f) kind = Remains::Kind::Unit;
			else if (type.medium == sim::Medium::Water) kind = Remains::Kind::Ship;
			else if (type.medium == sim::Medium::Air) kind = Remains::Kind::Aircraft;
			Remains& remain = remains.emplace_back(Remains{.instance = drawn.instance, .kind = kind, .graphics = drawn.graphics, .height = drawn.height});
			if (kind == Remains::Kind::Unit) remain.instance.model_index = drawn.usual_model;
		}
		const bool has_attacked = entity.is_alive && entity.ticks_until_attack > known[i].ticks_until_attack && !type.converts;
		if (has_attacked && was_drawn(entity.target) && projectiles.size() < max_effect_count) add_projectile(entity, entities[entity.target], world, drawn_entities[i]->instance.transform, drawn_entities[entity.target]->instance.transform);
	}
	skip_to(world);
}

void BattleEffects::add_projectile(const sim::Entity& attacker, const sim::Entity& target, const sim::World& world, const glm::mat4& attacker_transform, const glm::mat4& target_transform)
{
	if (attacker.type >= data.objects.size() || !data.objects[attacker.type].projectile_id) return;
	const auto object = std::ranges::find(data.objects, *data.objects[attacker.type].projectile_id, &formats::ObjectEntry::id);
	if (object == data.objects.end()) return;
	const std::optional<uint32_t> model = models.find(uint32_t(object - data.objects.begin()), UINT32_MAX);
	if (!model) return;
	Projectile projectile{
		.instance = {.model_index = *model},
		.start = glm::vec3(attacker_transform[3]) + glm::vec3(0.0f, 0.0f, get_height(world.get_type(attacker))),
		.end = glm::vec3(target_transform[3]) + glm::vec3(0.0f, 0.0f, get_height(world.get_type(target)) * 0.6f),
		.arc = 0.0f,
		.duration = 0.0f,
		.scale = object->scale,
		.sound = object->death_sound
	};
	const float distance = glm::length(projectile.end - projectile.start);
	if (distance < 0.3f) return;
	// the slow ones fly in a high arc
	const float speed = std::max(object->speed, 0.5f);
	projectile.arc = std::min(distance * 0.2f / speed, 3.0f);
	projectile.duration = distance / (speed * cells_per_second_per_speed);
	projectiles.push_back(projectile);
}

void BattleEffects::draw(float seconds, std::vector<render::ModelInstance>& instances)
{
	for (Projectile& projectile : projectiles) projectile.age += seconds;
	std::erase_if(projectiles, [&](const Projectile& projectile)
	{
		if (projectile.age < projectile.duration) return false;
		if (projectile.sound) impacts.push_back({.position = glm::vec2(projectile.end), .sound = *projectile.sound});
		return true;
	});
	for (const Projectile& projectile : projectiles)
	{
		const float part = projectile.age / projectile.duration;
		const glm::vec3 position = glm::mix(projectile.start, projectile.end, part) + glm::vec3(0.0f, 0.0f, 4.0f * projectile.arc * part * (1.0f - part));
		// like units, these models point along their second axis
		const glm::vec3 forward = glm::normalize(projectile.end - projectile.start + glm::vec3(0.0f, 0.0f, 4.0f * projectile.arc * (1.0f - 2.0f * part)));
		const glm::vec3 helper = std::abs(forward.z) > 0.99f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
		const glm::vec3 left = glm::normalize(glm::cross(helper, forward));
		render::ModelInstance& instance = instances.emplace_back(projectile.instance);
		instance.transform = glm::scale(glm::mat4(glm::vec4(-left, 0.0f), glm::vec4(forward, 0.0f), glm::vec4(glm::cross(forward, left), 0.0f), glm::vec4(position, 1.0f)), glm::vec3(projectile.scale));
	}

	const auto get_duration = [](const Remains& remain)
	{
		switch (remain.kind)
		{
		case Remains::Kind::Building: return collapse_seconds;
		case Remains::Kind::Ship: return ship_sink_seconds;
		case Remains::Kind::Aircraft: return crash_seconds;
		default: return lying_seconds + sink_seconds;
		}
	};
	for (Remains& remain : remains) remain.age += seconds;
	std::erase_if(remains, [&](const Remains& remain) { return remain.age >= get_duration(remain); });
	for (const Remains& remain : remains)
	{
		render::ModelInstance& instance = instances.emplace_back(remain.instance);
		const float part = remain.age / get_duration(remain);
		switch (remain.kind)
		{
		case Remains::Kind::Building:
			instance.transform = glm::scale(instance.transform, glm::vec3(1.0f + 0.15f * part, 1.0f + 0.15f * part, std::max((1.0f - part) * (1.0f - part), 0.01f)));
			break;
		case Remains::Kind::Ship:
			instance.transform[3].z -= part * part * ship_sink_depth;
			instance.transform = glm::rotate(instance.transform, part * 0.6f, glm::vec3(1.0f, 0.4f, 0.0f));
			break;
		case Remains::Kind::Aircraft:
			instance.transform[3].z -= remain.height * part * part;
			instance.transform = glm::rotate(instance.transform, part * 0.7f, glm::vec3(0.3f, 1.0f, 0.0f));
			break;
		case Remains::Kind::Unit:
		case Remains::Kind::Vehicle:
			instance.transform[3].z -= std::max((remain.age - lying_seconds) / sink_seconds, 0.0f) * sink_depth;
			if (remain.kind == Remains::Kind::Unit) Animator::animate_death(*remain.graphics, remain.age, instance);
			else
			{
				// a wreck
				const float burnt = std::min(remain.age / burn_seconds, 1.0f);
				instance.brightness *= 1.0f - 0.7f * burnt;
				instance.transform = glm::rotate(instance.transform, burnt * 0.15f, glm::vec3(1.0f, 0.5f, 0.0f));
			}
			break;
		}
	}
}
} // namespace app
