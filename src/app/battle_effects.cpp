#include "app/battle_effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <set>

#include <glm/gtc/matrix_transform.hpp>

#include "app/animator.hpp"

namespace app
{
namespace
{
constexpr float lying_seconds = 9.0f;
// those that a script lights
constexpr float fire_seconds = 40.0f;
constexpr float ship_sink_seconds = 5.0f;
constexpr float ship_sink_depth = 1.2f;
constexpr float crash_seconds = 1.3f;
constexpr float burn_seconds = 0.6f;
constexpr float sink_seconds = 2.5f;
constexpr float sink_depth = 0.3f;
constexpr float collapse_seconds = 1.6f;
constexpr float rubble_seconds = 60.0f;
constexpr float rubble_sink_seconds = 8.0f;
constexpr float rubble_sink_depth = 0.35f;
constexpr float unit_height = 0.35f;
constexpr float building_height_per_cell = 0.7f;
constexpr std::size_t max_effect_count = 400;
constexpr float seconds_per_trail = 0.03f;
// burns below that part of its hit points
constexpr float burning_part = 0.5f;
// what hits more around it is no usual bomb
constexpr float nuclear_radius = 3.0f;

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

bool is_weapon(const sim::EntityType& type, formats::WeaponType weapon)
{
	return type.weapon == uint32_t(weapon);
}

float get_height(const sim::EntityType& type)
{
	return type.speed > sim::Fixed() ? unit_height : float(type.size) * building_height_per_cell;
}
} // namespace

BattleEffects::BattleEffects(const GameData& data, const GameRules& rules, ModelLibrary& models, render::Renderer& renderer, const sim::World& world) : data(data), models(models), renderer(renderer), particles(data, renderer), powers(data, rules, models, particles)
{
	for (const formats::SoundEntry& sound : data.sounds)
	{
		std::string path = sound.path;
		std::ranges::transform(path, path.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; });
		if (path.contains("laser")) laser_sounds.insert(sound.number);
	}
	skip_to(world);
}

void BattleEffects::add_explosion(glm::vec3 position, float radius, bool is_nuclear)
{
	if (is_nuclear) particles.add_nuclear_explosion(position, radius);
	else particles.add_explosion(position, radius);
}

void BattleEffects::skip_to(const sim::World& world)
{
	powers.skip_to(world);
	known.clear();
	for (const sim::Entity& entity : world.get_entities()) known.push_back({.ticks_until_attack = entity.ticks_until_attack, .is_alive = entity.is_on_map()});
}

void BattleEffects::update(const sim::World& world, const FogOfWar& fog, const std::vector<std::optional<DrawnEntity>>& drawn_entities, const std::function<float(glm::vec2)>& get_ground_height)
{
	const std::span<const sim::Entity> entities = world.get_entities();
	const auto was_drawn = [&](std::size_t id) { return id < drawn_entities.size() && drawn_entities[id]; };
	const auto get_target_position = [&](sim::EntityId id) { return glm::vec3(drawn_entities[id]->instance.transform[3]) + glm::vec3(0.0f, 0.0f, get_height(world.get_type(entities[id])) * 0.6f); };
	for (Projectile& projectile : projectiles)
	{
		if (projectile.target && entities[*projectile.target].is_on_map() && was_drawn(*projectile.target)) projectile.end = get_target_position(*projectile.target);
	}
	// what was shot in this tick
	std::set<sim::EntityId> shooters;
	for (const sim::Shot& shot : world.get_shots())
	{
		if (shot.ticks_left < shot.total_ticks) continue;
		if (shot.weapon_type)
		{
			// everybody sees missiles
			const bool is_seen = !shot.start || fog.is_cell_visible(uint32_t(shot.target_position.x.floor()), uint32_t(shot.target_position.y.floor()));
			if (is_seen && projectiles.size() < max_effect_count) add_special_weapon(shot, world, get_ground_height);
			continue;
		}
		shooters.insert(shot.attacker);
		if (was_drawn(shot.attacker) && was_drawn(shot.target) && projectiles.size() < max_effect_count) add_projectile(shot, world, *drawn_entities[shot.attacker], drawn_entities[shot.target]->instance.transform);
	}
	for (std::size_t i = 0; i < known.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		if (!was_drawn(i)) continue;
		const sim::EntityType& type = world.get_type(entity);
		if (known[i].is_alive && !entity.is_alive && remains.size() < max_effect_count && fog.is_cell_visible(uint32_t(entity.position.x.floor()), uint32_t(entity.position.y.floor())))
		{
			// what is used up just vanishes
			if (type.hit_points == 0 || (entity.ticks_to_build > 0 && entity.ticks_to_build == entity.total_ticks_to_build)) continue;
			const DrawnEntity& drawn = *drawn_entities[i];
			Remains::Kind kind = Remains::Kind::Vehicle;
			if (type.speed == sim::Fixed()) kind = Remains::Kind::Building;
			else if (drawn.graphics->animations[std::size_t(Animator::Action::Death)].seconds_per_frame > 0.0f) kind = Remains::Kind::Unit;
			else if (type.medium == sim::Medium::Water) kind = Remains::Kind::Ship;
			else if (type.medium == sim::Medium::Air) kind = Remains::Kind::Aircraft;
			Remains& remain = remains.emplace_back(Remains{.instance = drawn.instance, .kind = kind, .graphics = drawn.graphics, .height = drawn.height});
			if (kind == Remains::Kind::Unit) remain.instance.model_index = drawn.usual_model;
			if (remain.instance.layer != render::ModelLayer::Submerged) remain.instance.layer = render::ModelLayer::Normal;
			const glm::vec3 position(drawn.instance.transform[3]);
			if (kind == Remains::Kind::Building)
			{
				particles.add_collapse(position, float(std::max(type.size, 1u)));
				if (entity.ticks_to_build == 0 && type.medium != sim::Medium::Water) add_rubble(type, drawn.instance);
			}
			// wooden ships and siege engines don't explode
			else if (kind != Remains::Kind::Unit)
			{
				if (is_weapon(type, formats::WeaponType::Gun) || is_weapon(type, formats::WeaponType::Missile) || is_weapon(type, formats::WeaponType::Laser) || kind == Remains::Kind::Aircraft) particles.add_explosion(position + glm::vec3(0.0f, 0.0f, 0.2f), 0.7f);
				else particles.add_dust(position, 0.6f);
			}
		}
		if (entity.is_on_map() && fog.is_seen_now(entity)) show_damage(entity, type, *drawn_entities[i]);
		const bool has_attacked = entity.is_alive && entity.ticks_until_attack > known[i].ticks_until_attack && !type.converts;
		if (!has_attacked || !was_drawn(entity.target)) continue;
		const sim::Entity& target = entities[entity.target];
		const glm::vec3 target_position = get_target_position(entity.target);
		show_shot(entity, world, *drawn_entities[i], target_position);
		if (!shooters.contains(sim::EntityId(i))) show_hit(find_hit(type, world.get_type(target)), target_position);
	}
	if (known.size() < entities.size()) remove_rubble(world);
	powers.update(world, fog, get_ground_height);
	for (const PowerEffects::Noise& noise : powers.take_noises()) impacts.push_back({.position = noise.position, .sound = noise.sound});
	for (const PowerEffects::Rock& rock : powers.take_rocks())
	{
		if (projectiles.size() >= max_effect_count) break;
		projectiles.push_back({.model = rock.model, .target = std::nullopt, .start = rock.start, .end = rock.end, .arc = rock.arc, .duration = rock.duration, .scale = rock.scale, .sound = rock.sound, .hit = {.kind = Hit::Kind::Explosion, .size = 0.9f}, .has_trail = true});
	}
	skip_to(world);
}

void BattleEffects::add_rubble(const sim::EntityType& type, const render::ModelInstance& building)
{
	const uint32_t size = std::max(type.size, 1u);
	const auto object = std::ranges::find(data.objects, std::format("Amb - Debris {}x", std::min(size, 4u)), &formats::ObjectEntry::name);
	if (object == data.objects.end()) return;
	const std::optional<uint32_t> model = models.find(uint32_t(object - data.objects.begin()), UINT32_MAX);
	if (!model) return;
	render::ModelInstance instance{.model_index = *model, .player_color = building.player_color, .brightness = building.brightness};
	// not all of them look the same
	const float angle = glm::half_pi<float>() * std::floor(particles.get_random() * 4.0f);
	instance.transform = glm::translate(glm::mat4(1.0f), glm::vec3(building.transform[3]));
	instance.transform = glm::scale(glm::rotate(instance.transform, angle, glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(float(size)));
	remains.push_back(Remains{.instance = instance, .kind = Remains::Kind::Rubble, .graphics = nullptr, .height = 0.0f, .size = size});
}

void BattleEffects::remove_rubble(const sim::World& world)
{
	for (const sim::Entity& entity : world.get_entities().subspan(known.size()))
	{
		const sim::EntityType& type = world.get_type(entity);
		if (type.speed > sim::Fixed()) continue;
		std::erase_if(remains, [&](const Remains& remain)
		{
			if (remain.kind != Remains::Kind::Rubble) return false;
			const glm::vec2 offset = glm::abs(glm::vec2(remain.instance.transform[3]) - glm::vec2(to_float(entity.position.x), to_float(entity.position.y)));
			const float reach = float(remain.size + type.size) / 2.0f - 0.1f;
			return offset.x < reach && offset.y < reach;
		});
	}
}

BattleEffects::Hit BattleEffects::find_hit(const sim::EntityType& attacker_type, const sim::EntityType& target_type) const
{
	const float splash = to_float(attacker_type.splash_radius);
	const bool is_gun = is_weapon(attacker_type, formats::WeaponType::Gun);
	const bool is_missile = is_weapon(attacker_type, formats::WeaponType::Missile);
	if (splash >= nuclear_radius) return {.kind = Hit::Kind::NuclearExplosion, .size = splash};
	if (is_missile || (is_gun && splash > 0.0f)) return {.kind = Hit::Kind::Explosion, .size = std::clamp(splash * 0.7f, 0.35f, 1.2f)};
	if (splash > 0.0f) return {.kind = Hit::Kind::Dust, .size = std::clamp(splash * 0.6f, 0.3f, 1.0f)};
	if (is_gun || is_weapon(attacker_type, formats::WeaponType::Laser)) return {.kind = Hit::Kind::Sparks, .size = target_type.speed > sim::Fixed() ? 0.14f : 0.25f};
	return {};
}

void BattleEffects::show_hit(const Hit& hit, glm::vec3 position)
{
	switch (hit.kind)
	{
	case Hit::Kind::None: break;
	case Hit::Kind::Sparks: particles.add_sparks(position, hit.size); break;
	case Hit::Kind::Dust: particles.add_dust(position, hit.size); break;
	case Hit::Kind::Explosion: particles.add_explosion(position, hit.size); break;
	case Hit::Kind::NuclearExplosion: particles.add_nuclear_explosion(position, hit.size); break;
	}
}

std::optional<render::Muzzle> BattleEffects::find_muzzle(const sim::EntityType& type, const DrawnEntity& drawn)
{
	if (type.speed == sim::Fixed()) return std::nullopt;
	const std::vector<render::Muzzle> muzzles = renderer.find_muzzles(drawn.instance);
	if (muzzles.empty()) return std::nullopt;
	return muzzles[std::min(std::size_t(particles.get_random() * float(muzzles.size())), muzzles.size() - 1)];
}

void BattleEffects::show_shot(const sim::Entity& attacker, const sim::World& world, const DrawnEntity& drawn, glm::vec3 target_position)
{
	const sim::EntityType& type = world.get_type(attacker);
	// Late tanks and helicopters have guns for the damage, but sound like lasers. What has something to shoot shows that.
	const bool sounds_like_laser = drawn.graphics->attack_sound && laser_sounds.contains(*drawn.graphics->attack_sound);
	const bool has_projectile = attacker.type < data.objects.size() && data.objects[attacker.type].projectile_id;
	const bool is_laser = is_weapon(type, formats::WeaponType::Laser) || (sounds_like_laser && !has_projectile);
	if (!is_weapon(type, formats::WeaponType::Gun) && !is_laser) return;
	const glm::vec3 position = glm::vec3(drawn.instance.transform[3]) + glm::vec3(0.0f, 0.0f, get_height(type) * 0.8f);
	const glm::vec3 way = target_position - position;
	if (glm::length(way) < 0.1f) return;
	const glm::vec3 direction = glm::normalize(way);
	// soldiers have an animation for their death
	const bool is_soldier = drawn.graphics->animations[std::size_t(Animator::Action::Death)].seconds_per_frame > 0.0f;
	// bombs only fall
	if (type.ammunition > 0) return;
	// the vehicles of the second game are larger
	const float size = (is_soldier ? 0.16f : data.second_game ? 0.55f : 0.34f) * (type.splash_radius > sim::Fixed() ? 1.4f : 1.0f);
	if (const std::optional<render::Muzzle> muzzle = find_muzzle(type, drawn))
	{
		if (is_laser) particles.add_laser(muzzle->position, target_position, size);
		else particles.add_muzzle_flash(muzzle->position, is_soldier || data.second_game ? direction : muzzle->direction, size);
		return;
	}
	const float reach = type.size > 0 ? float(type.size) * 0.3f : to_float(type.radius) * 0.9f;
	if (is_laser) particles.add_laser(position + direction * reach, target_position, size);
	else particles.add_muzzle_flash(position + direction * reach, direction, size);
}

void BattleEffects::show_damage(const sim::Entity& entity, const sim::EntityType& type, const DrawnEntity& drawn)
{
	const glm::vec3 position(drawn.instance.transform[3]);
	const bool is_vehicle = type.speed > sim::Fixed() && (is_weapon(type, formats::WeaponType::Gun) || is_weapon(type, formats::WeaponType::Missile)) && type.damage > 0;
	const float part = std::min(float(entity.hit_points) / float(std::max(type.hit_points, 1u)), entity.burning_ticks > 0 ? burning_part * 0.6f : 1.0f);
	if (type.is_building && entity.ticks_to_build == 0 && particles.get_random() < 0.12f)
	{
		const std::vector<glm::vec3> chimneys = renderer.find_points(drawn.instance, render::ModelPoint::Chimney);
		if (!chimneys.empty()) particles.add_smoke(chimneys[std::size_t(particles.get_random() * float(chimneys.size())) % chimneys.size()], 0.22f);
	}
	if (type.hit_points == 0 || entity.ticks_to_build > 0 || part >= burning_part || (!type.is_building && !is_vehicle)) return;
	const float strength = 1.0f - part / burning_part;
	if (type.is_building)
	{
		const float size = float(std::max(type.size, 1u));
		// in the second game, they know where they burn
		const std::vector<glm::vec3> places = renderer.find_points(drawn.instance, render::ModelPoint::Fire);
		if (!places.empty())
		{
			// the more of them, the worse it is
			const std::size_t count = std::clamp(std::size_t(strength * float(places.size()) + 1.0f), std::size_t(1), places.size());
			const glm::vec3 place = places[std::size_t(particles.get_random() * float(count)) % count];
			if (particles.get_random() < 0.25f + 0.1f * float(count)) particles.add_fire(place, 0.45f + 0.3f * strength);
			if (particles.get_random() < 0.12f + 0.08f * float(count)) particles.add_smoke(place + glm::vec3(0.0f, 0.0f, 0.7f), 0.6f);
			return;
		}
		const auto get_place = [&](float height) { return position + glm::vec3((particles.get_random() - 0.5f) * size * 0.6f, (particles.get_random() - 0.5f) * size * 0.6f, size * height); };
		if (particles.get_random() < 0.08f + 0.2f * strength * size) particles.add_fire(get_place(0.15f + 0.25f * particles.get_random()), 0.22f + 0.12f * strength);
		if (particles.get_random() < 0.08f + 0.14f * strength * size) particles.add_smoke(get_place(0.45f), 0.4f);
		return;
	}
	// soldiers have guns as well, but don't smoke
	if (entity.type >= data.objects.size() || !data.objects[entity.type].graphics_index) return;
	const formats::GraphicsEntry* const graphics = models.find_graphics(entity.type);
	if (!graphics || graphics->animations[std::size_t(Animator::Action::Death)].seconds_per_frame > 0.0f) return;
	if (particles.get_random() < 0.1f + 0.15f * strength) particles.add_smoke(position + glm::vec3(0.0f, 0.0f, unit_height), 0.18f);
}

void BattleEffects::add_special_weapon(const sim::Shot& shot, const sim::World& world, const std::function<float(glm::vec2)>& get_ground_height)
{
	constexpr float missile_arc = 9.0f;
	const sim::EntityType& type = world.get_rules().types[*shot.weapon_type];
	const auto get_place = [&](sim::Vec2 position)
	{
		const glm::vec2 place(to_float(position.x), to_float(position.y));
		return glm::vec3(place, get_ground_height(place));
	};
	Hit hit = find_hit(type, type);
	if (hit.kind != Hit::Kind::NuclearExplosion) hit = {.kind = Hit::Kind::Explosion, .size = 1.6f};
	const bool has_object = *shot.weapon_type < data.objects.size();
	projectiles.push_back({
		.model = models.find(*shot.weapon_type, UINT32_MAX),
		.target = std::nullopt,
		.start = get_place(shot.start.value_or(world.get_entities()[shot.attacker].position)),
		.end = get_place(shot.target_position),
		.arc = shot.start ? 0.0f : missile_arc,
		.duration = float(shot.total_ticks) / float(sim::ticks_per_second),
		.scale = has_object ? data.objects[*shot.weapon_type].scale : 1.0f,
		.sound = has_object ? data.objects[*shot.weapon_type].death_sound : std::nullopt,
		.hit = hit,
		.has_trail = !shot.start,
		.is_planted = shot.start.has_value()
	});
}

void BattleEffects::add_projectile(const sim::Shot& shot, const sim::World& world, const DrawnEntity& attacker_drawn, const glm::mat4& target_transform)
{
	const sim::Entity& attacker = world.get_entities()[shot.attacker];
	const sim::EntityType& type = world.get_type(attacker);
	const sim::EntityType& target_type = world.get_type(world.get_entities()[shot.target]);
	if (attacker.type >= data.objects.size() || !data.objects[attacker.type].projectile_id) return;
	const auto object = std::ranges::find(data.objects, *data.objects[attacker.type].projectile_id, &formats::ObjectEntry::id);
	if (object == data.objects.end()) return;
	const std::optional<render::Muzzle> muzzle = shot.start ? std::nullopt : find_muzzle(type, attacker_drawn);
	Projectile projectile{
		.model = models.find(uint32_t(object - data.objects.begin()), UINT32_MAX),
		.target = shot.hits_place ? std::nullopt : std::optional(shot.target),
		.start = muzzle ? muzzle->position : glm::vec3(attacker_drawn.instance.transform[3]) + glm::vec3(0.0f, 0.0f, get_height(type)),
		.end = glm::vec3(target_transform[3]) + glm::vec3(0.0f, 0.0f, get_height(target_type) * 0.6f),
		.arc = 0.0f,
		.duration = float(shot.total_ticks) / float(sim::ticks_per_second),
		.scale = object->scale,
		.sound = object->death_sound,
		.hit = find_hit(type, target_type),
		.has_trail = is_weapon(type, formats::WeaponType::Missile) && type.ammunition == 0
	};
	// the slow ones fly in a high arc
	projectile.arc = std::min(glm::length(projectile.end - projectile.start) * 0.2f / std::max(object->speed, 0.5f), 3.0f);
	if (shot.start)
	{
		projectile.end = glm::vec3(to_float(shot.target_position.x), to_float(shot.target_position.y), target_transform[3].z);
		projectile.arc = 0.0f;
		projectile.is_bomb = true;
	}
	projectiles.push_back(projectile);
}

void BattleEffects::draw(float seconds, std::vector<render::ModelInstance>& instances)
{
	powers.draw(seconds, instances);
	for (Projectile& projectile : projectiles) projectile.age += seconds;
	std::erase_if(projectiles, [&](const Projectile& projectile)
	{
		if (projectile.age < projectile.duration) return false;
		show_hit(projectile.hit, projectile.end);
		if (projectile.sound) impacts.push_back({.position = glm::vec2(projectile.end), .sound = *projectile.sound});
		return true;
	});
	for (Projectile& projectile : projectiles)
	{
		if (projectile.is_planted && projectile.model)
		{
			render::ModelInstance& bomb = instances.emplace_back(render::ModelInstance{.model_index = *projectile.model});
			bomb.transform = glm::scale(glm::translate(glm::mat4(1.0f), projectile.end), glm::vec3(projectile.scale));
			continue;
		}
		const glm::vec3 way = projectile.end - projectile.start;
		if (!projectile.model || glm::length(way) < 0.01f) continue;
		const float part = projectile.age / projectile.duration;
		glm::vec3 position = glm::mix(projectile.start, projectile.end, part) + glm::vec3(0.0f, 0.0f, 4.0f * projectile.arc * part * (1.0f - part));
		if (projectile.is_bomb) position.z = glm::mix(projectile.start.z, projectile.end.z, part * part);
		// like units, these models point along their second axis
		const glm::vec3 forward = glm::normalize(projectile.is_bomb ? glm::vec3(way.x, way.y, 2.0f * part * way.z) : way + glm::vec3(0.0f, 0.0f, 4.0f * projectile.arc * (1.0f - 2.0f * part)));
		const glm::vec3 helper = std::abs(forward.z) > 0.99f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
		const glm::vec3 left = glm::normalize(glm::cross(helper, forward));
		render::ModelInstance& instance = instances.emplace_back(render::ModelInstance{.model_index = *projectile.model});
		instance.transform = glm::scale(glm::mat4(glm::vec4(-left, 0.0f), glm::vec4(forward, 0.0f), glm::vec4(glm::cross(forward, left), 0.0f), glm::vec4(position, 1.0f)), glm::vec3(projectile.scale));
		if (!projectile.has_trail) continue;
		for (projectile.trail_seconds += seconds; projectile.trail_seconds >= seconds_per_trail; projectile.trail_seconds -= seconds_per_trail) particles.add_trail(position - forward * 0.15f);
	}

	const auto get_duration = [](const Remains& remain)
	{
		switch (remain.kind)
		{
		case Remains::Kind::Building: return collapse_seconds;
		case Remains::Kind::Rubble: return rubble_seconds + rubble_sink_seconds;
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
		case Remains::Kind::Rubble:
			instance.transform[3].z -= std::max((remain.age - rubble_seconds) / rubble_sink_seconds, 0.0f) * rubble_sink_depth;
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
	for (Fire& fire : fires)
	{
		constexpr float seconds_per_flame = 0.12f;
		fire.age += seconds;
		for (fire.seconds += seconds; fire.seconds >= seconds_per_flame; fire.seconds -= seconds_per_flame)
		{
			const glm::vec3 position = fire.position + glm::vec3(particles.get_random() - 0.5f, particles.get_random() - 0.5f, 0.0f) * 0.8f;
			if (!fire.only_smokes) particles.add_fire(position, 0.45f);
			if (fire.only_smokes || particles.get_random() < 0.4f) particles.add_smoke(position + glm::vec3(0.0f, 0.0f, 0.3f), 0.7f);
		}
	}
	std::erase_if(fires, [](const Fire& fire) { return fire.age > fire_seconds; });
	particles.update(seconds);
}
} // namespace app
