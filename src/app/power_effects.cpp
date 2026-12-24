#include "app/power_effects.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>

#include <glm/gtc/matrix_transform.hpp>

namespace app
{
namespace
{
using Kind = sim::Power::Kind;

constexpr glm::vec3 plague_color(0.45f, 0.62f, 0.2f);
constexpr glm::vec3 malaria_color(0.32f, 0.3f, 0.16f);
constexpr glm::vec3 virus_color(0.2f, 1.0f, 0.75f);
constexpr glm::vec3 cry_color(1.0f, 0.75f, 0.35f);
constexpr glm::vec3 shield_color(0.35f, 0.65f, 1.0f);
constexpr glm::vec3 rally_color(0.4f, 1.0f, 0.45f);
constexpr glm::vec3 work_color(1.0f, 0.8f, 0.35f);
constexpr glm::vec3 spy_color(0.8f, 0.25f, 0.2f);
constexpr glm::vec3 warp_color(0.7f, 0.4f, 1.0f);
constexpr glm::vec3 teleport_color(0.5f, 0.8f, 1.0f);
constexpr float unit_height = 0.35f;
// until a volcano or storm has its size
constexpr float growing_seconds = 1.5f;
constexpr float volcano_scale = 2.2f;
constexpr float crater_height = 1.4f;
constexpr uint32_t rock_ticks = uint32_t(sim::ticks_per_second);

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	return {to_float(value.x), to_float(value.y)};
}

bool is_visible(const FogOfWar& fog, sim::Vec2 position)
{
	return position.x >= sim::Fixed() && position.y >= sim::Fixed() && fog.is_cell_visible(uint32_t(position.x.floor()), uint32_t(position.y.floor()));
}
} // namespace

PowerEffects::PowerEffects(const GameData& data, const GameRules& rules, ModelLibrary& models, ParticleEffects& particles) : rules(rules), particles(particles)
{
	for (const formats::TechEntry* const entry : rules.powers)
	{
		// those of the second game have none
		const auto calamity = entry->power ? std::ranges::find(data.calamities, *entry->power, &formats::CalamityEntry::number) : data.calamities.end();
		sounds.push_back(calamity == data.calamities.end() ? std::nullopt : calamity->sound);
	}
	const auto find = [&](std::string_view name) -> Model
	{
		const auto object = std::ranges::find(data.objects, name, &formats::ObjectEntry::name);
		if (object == data.objects.end()) return {};
		return {.index = models.find(uint32_t(object - data.objects.begin()), UINT32_MAX), .scale = object->scale, .height = object->elevation, .death_sound = object->death_sound};
	};
	hurricane = find("Hurricane");
	storm = find("Anti Matter Storm");
	// the table has a placeholder for it
	volcano = {.index = models.load({.model_path = "models/sfx_volcano_00", .texture_path = "textures/sfx_volcano_00t"}), .scale = volcano_scale};
	rock = find("Volcano - Projectile");
}

const PowerEffects::Model* PowerEffects::find_model(Kind kind) const
{
	const Model* const model = kind == Kind::Hurricane ? &hurricane : kind == Kind::AntiMatterStorm ? &storm : kind == Kind::Volcano ? &volcano : nullptr;
	return model && model->index ? model : nullptr;
}

glm::vec2 PowerEffects::get_random_place(glm::vec2 middle, float radius)
{
	const float angle = particles.get_random() * 2.0f * std::numbers::pi_v<float>;
	return middle + glm::vec2(std::cos(angle), std::sin(angle)) * radius * std::sqrt(particles.get_random());
}

void PowerEffects::skip_to(const sim::World& world)
{
	energies.clear();
	for (const sim::Entity& entity : world.get_entities()) energies.push_back(entity.energy);
}

void PowerEffects::update(const sim::World& world, const FogOfWar& fog, const std::function<float(glm::vec2)>& get_ground_height)
{
	if (rules.powers.empty()) return;
	const auto get_place = [&](sim::Vec2 position)
	{
		const glm::vec2 place = to_vec2(position);
		return glm::vec3(place, get_ground_height(place));
	};
	const std::span<const sim::Entity> entities = world.get_entities();
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		if (i < energies.size() && entity.energy < energies[i] && entity.used_power < rules.powers.size()) show_use(world, entity, fog, get_ground_height);
		const bool is_affected = entity.disease_ticks > 0 || entity.shield_ticks > 0 || entity.warp_ticks > 0 || entity.fear_ticks > 0;
		if (is_affected && entity.is_on_map() && is_visible(fog, entity.position)) show_unit(entity, get_place(entity.position) + glm::vec3(0.0f, 0.0f, unit_height));
	}
	for (auto& [seed, disaster] : shown) disaster.is_over = true;
	for (const sim::Disaster& disaster : world.get_disasters())
	{
		const Kind kind = world.get_rules().powers[disaster.power].kind;
		const bool is_seen = is_visible(fog, disaster.position);
		if (find_model(kind))
		{
			const glm::vec3 position = get_place(disaster.position);
			Shown& entry = shown.try_emplace(disaster.seed, Shown{.kind = kind, .position = position, .goal = position}).first->second;
			entry.goal = position;
			entry.is_over = false;
			entry.is_visible = is_seen;
		}
		if (is_seen) show_disaster(world, disaster, get_ground_height);
	}
	skip_to(world);
}

void PowerEffects::show_use(const sim::World& world, const sim::Entity& user, const FogOfWar& fog, const std::function<float(glm::vec2)>& get_ground_height)
{
	const sim::Power& power = world.get_rules().powers[user.used_power];
	const sim::Vec2 target = sim::has_target(power.kind) ? user.power_target : user.position;
	if (!is_visible(fog, target) && !is_visible(fog, user.position)) return;
	const glm::vec2 place = to_vec2(target);
	const glm::vec3 position(place, get_ground_height(place) + 0.1f);
	const float radius = to_float(power.radius);
	if (sounds[user.used_power]) noises.push_back({.position = place, .sound = *sounds[user.used_power]});
	switch (power.kind)
	{
	case Kind::BattleCry: particles.add_wave(position, radius, cry_color); break;
	case Kind::Shield: particles.add_wave(position, radius, shield_color); break;
	case Kind::Rally: particles.add_wave(position, radius, rally_color); break;
	case Kind::Construction:
	case Kind::Mobilization: particles.add_wave(position, radius, work_color); break;
	case Kind::Sabotage:
	case Kind::Theft: particles.add_wave(position, 2.0f, spy_color); break;
	case Kind::TimeWarp: particles.add_wave(position, radius, warp_color); break;
	case Kind::Teleport:
	{
		const glm::vec2 start = to_vec2(user.position);
		for (const glm::vec2 end : {start, place}) particles.add_wave(glm::vec3(end, get_ground_height(end) + 0.1f), 3.0f, teleport_color);
		break;
	}
	case Kind::Plague:
	case Kind::NanoVirus:
		for (int i = 0; i < (power.kind == Kind::Plague ? 40 : 14); i++)
		{
			const glm::vec2 puff = get_random_place(place, radius);
			particles.add_puff(glm::vec3(puff, get_ground_height(puff) + 0.3f), 0.9f, power.kind == Kind::Plague ? plague_color : virus_color, power.kind == Kind::NanoVirus);
		}
		break;
	default: break;
	}
}

void PowerEffects::show_unit(const sim::Entity& entity, glm::vec3 position)
{
	const glm::vec3 offset((particles.get_random() - 0.5f) * 0.4f, (particles.get_random() - 0.5f) * 0.4f, particles.get_random() * 0.2f);
	if (entity.disease_ticks > 0 && entity.disease && happens(0.35f))
	{
		const bool is_virus = rules.rules.powers[*entity.disease].kind == Kind::NanoVirus;
		particles.add_puff(position + offset, 0.4f, is_virus ? virus_color : plague_color, is_virus);
	}
	if (entity.shield_ticks > 0 && happens(0.12f)) particles.add_puff(position + offset, 0.3f, shield_color, true);
	if (entity.warp_ticks > 0 && happens(0.3f)) particles.add_puff(position + offset, 0.35f, warp_color, true);
	if (entity.fear_ticks > 0 && happens(0.05f)) particles.add_puff(position + offset + glm::vec3(0.0f, 0.0f, 0.3f), 0.12f, cry_color, true);
}

void PowerEffects::show_disaster(const sim::World& world, const sim::Disaster& disaster, const std::function<float(glm::vec2)>& get_ground_height)
{
	const sim::Power& power = world.get_rules().powers[disaster.power];
	const glm::vec2 middle = to_vec2(disaster.position);
	const float radius = to_float(power.radius);
	const auto get_place = [&](float height)
	{
		const glm::vec2 place = get_random_place(middle, radius);
		return glm::vec3(place, get_ground_height(place) + height);
	};
	switch (power.kind)
	{
	case Kind::Malaria:
		for (int i = 0; i < 2; i++) particles.add_puff(get_place(0.2f + 0.4f * particles.get_random()), 0.35f, malaria_color, false);
		break;
	case Kind::Firestorm:
		particles.add_fire(get_place(0.0f), 0.2f + 0.2f * particles.get_random());
		if (happens(0.5f)) particles.add_smoke(get_place(0.5f), 0.4f);
		break;
	case Kind::Earthquake:
		for (int i = 0; i < 2; i++) particles.add_dust(get_place(0.05f), 0.4f + 0.4f * particles.get_random());
		break;
	case Kind::Volcano:
	case Kind::MeteorStorm:
	{
		if (power.kind == Kind::Volcano && happens(0.2f)) particles.add_smoke(glm::vec3(middle, get_ground_height(middle) + crater_height), 0.6f);
		// They fly for a while, so they start before they hit.
		if (disaster.ticks_left <= rock_ticks) break;
		sim::Disaster later = disaster;
		later.ticks_left -= rock_ticks;
		const std::optional<sim::World::Strike> strike = world.find_strike(later);
		if (!strike) break;
		const glm::vec2 place = to_vec2(strike->position);
		const glm::vec3 end(place, get_ground_height(place));
		const bool is_meteor = power.kind == Kind::MeteorStorm;
		const glm::vec3 start = is_meteor ? end + glm::vec3(-5.0f, 3.0f, 12.0f) : glm::vec3(middle, get_ground_height(middle) + crater_height);
		rocks.push_back({.model = rock.index, .start = start, .end = end, .arc = is_meteor ? 0.0f : 2.5f, .duration = float(rock_ticks) / float(sim::ticks_per_second), .scale = rock.scale * (is_meteor ? 2.0f : 1.0f), .sound = rock.death_sound});
		break;
	}
	case Kind::AntiMatterStorm:
		if (happens(0.3f)) particles.add_sparks(get_place(0.2f), 0.5f);
		break;
	default: break;
	}
}

void PowerEffects::draw(float seconds, std::vector<render::ModelInstance>& instances)
{
	age += seconds;
	for (auto& [seed, disaster] : shown)
	{
		disaster.size = std::clamp(disaster.size + (disaster.is_over ? -seconds : seconds) / growing_seconds, 0.0f, 1.0f);
		disaster.position += (disaster.goal - disaster.position) * std::min(seconds * 8.0f, 1.0f);
	}
	std::erase_if(shown, [](const auto& entry) { return entry.second.is_over && entry.second.size <= 0.0f; });
	for (const auto& [seed, disaster] : shown)
	{
		const Model& model = *find_model(disaster.kind);
		if (!disaster.is_visible) continue;
		render::ModelInstance& instance = instances.emplace_back(render::ModelInstance{.model_index = *model.index});
		const bool is_volcano = disaster.kind == Kind::Volcano;
		if (is_volcano) instance.tint = glm::vec3(0.62f, 0.5f, 0.42f);
		// a volcano grows out of the ground, storms turn
		instance.transform = glm::translate(glm::mat4(1.0f), disaster.position + glm::vec3(0.0f, 0.0f, model.height));
		if (!is_volcano) instance.transform = glm::rotate(instance.transform, -age * 2.0f, glm::vec3(0.0f, 0.0f, 1.0f));
		const float width = is_volcano ? 1.0f : std::max(disaster.size, 0.01f);
		instance.transform = glm::scale(instance.transform, model.scale * glm::vec3(width, width, std::max(disaster.size, 0.01f)));
	}
}
} // namespace app
