#include "app/game_sounds.hpp"

#include <algorithm>

namespace app
{
namespace
{
// by formats::SoundEntry::number
constexpr uint32_t mining_sound = 487;
constexpr uint32_t chopping_sound = 486;
constexpr uint32_t building_sound = 488;
constexpr uint32_t foraging_sound = 236;
constexpr uint32_t alarm_sound = 397;
constexpr uint32_t day_sound = 482;
constexpr std::string_view fanfare_path = "sounds\\fanfare-8.wav";

constexpr uint64_t ticks_between_work_sounds = 24;
constexpr uint64_t ticks_between_alarms = 30 * sim::ticks_per_second;
// what is this many times as far away as the camera can't be heard
constexpr float hearing_range = 1.3f;
// half of it is left after about ten seconds
constexpr float fighting_kept_per_tick = 0.9965f;
// in blows
constexpr float tense_fighting = 4.0f;
constexpr float battle_fighting = 40.0f;

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}
} // namespace

GameSounds::GameSounds(SoundPlayer& player, const GameData& data, const sim::World& world) : sounds(player), data(data)
{
	remember(world);
	sounds.set_background(day_sound);
}

GameSounds::~GameSounds()
{
	sounds.set_background(std::nullopt);
}

void GameSounds::remember(const sim::World& world)
{
	known.clear();
	for (const sim::Entity& entity : world.get_entities()) known.push_back({.hit_points = entity.hit_points, .ticks_until_attack = entity.ticks_until_attack, .is_alive = entity.is_on_map()});
}

void GameSounds::update(const sim::World& world, const Listener& listener, const std::vector<bool>& visible_entities)
{
	const std::span<const sim::Entity> entities = world.get_entities();
	bool is_attacked = false;
	fighting *= fighting_kept_per_tick;
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		const formats::ObjectEntry* const object = find_object(entity);
		if (!object) continue;
		const bool is_own = entity.player == listener.player;
		if (i >= known.size())
		{
			// buildings are heard when their construction starts
			if (is_own) play(object->creation_sound);
			continue;
		}
		if (is_own && entity.hit_points < known[i].hit_points)
		{
			is_attacked = entity.is_alive || is_attacked;
			fighting += 1.0f;
		}
		if (is_own && entity.ticks_until_attack > known[i].ticks_until_attack) fighting += 1.0f;
		if (!visible_entities[i]) continue;
		const glm::vec2 position(to_float(entity.position.x), to_float(entity.position.y));
		const float gain = 1.0f - glm::length(position - listener.position) / (listener.distance * hearing_range);
		if (gain <= 0.0f) continue;
		if (known[i].is_alive && !entity.is_alive)
		{
			if (entity.player != 0) play(object->death_sound, gain);
			continue;
		}
		if (!entity.is_on_map()) continue;
		if (entity.ticks_until_attack > known[i].ticks_until_attack)
		{
			if (object->graphics_index && *object->graphics_index < data.graphics.size()) play(data.graphics[*object->graphics_index].attack_sound, gain);
			continue;
		}
		const bool is_working = !entity.is_moving && (entity.order == sim::Order::Build || (entity.order == sim::Order::Gather && !entity.is_returning && entity.carried_resource));
		if (!is_working || (world.get_tick_count() + i * 7) % ticks_between_work_sounds != 0) continue;
		if (entity.order == sim::Order::Build) play(building_sound, gain);
		else if (*entity.carried_resource == sim::Resource::Wood) play(chopping_sound, gain);
		else play(*entity.carried_resource == sim::Resource::Food ? foraging_sound : mining_sound, gain);
	}
	if (is_attacked && world.get_tick_count() >= next_alarm_tick)
	{
		play(alarm_sound);
		next_alarm_tick = world.get_tick_count() + ticks_between_alarms;
	}
	const uint32_t epoch = world.get_players()[listener.player].epoch;
	if (is_epoch_known && epoch > known_epoch)
	{
		const auto fanfare = std::ranges::find(data.sounds, fanfare_path, &formats::SoundEntry::path);
		if (fanfare != data.sounds.end()) play(fanfare->number);
	}
	known_epoch = epoch;
	is_epoch_known = true;
	remember(world);
}

void GameSounds::skip_to(const sim::World& world)
{
	remember(world);
	next_alarm_tick = world.get_tick_count();
	is_epoch_known = false;
}

music::Mood GameSounds::get_mood() const
{
	if (fighting > battle_fighting) return music::Mood::Battle;
	return fighting > tense_fighting ? music::Mood::Tense : music::Mood::Calm;
}

void GameSounds::play_selection(const sim::Entity& entity)
{
	if (const formats::ObjectEntry* const object = find_object(entity)) play(object->selection_sounds[variant++ % object->selection_sounds.size()]);
}

void GameSounds::play_order(const sim::Entity& entity)
{
	if (const formats::ObjectEntry* const object = find_object(entity)) play(object->order_sounds[variant++ % object->order_sounds.size()]);
}

void GameSounds::play(std::optional<uint32_t> number, float gain)
{
	if (number) sounds.play(*number, gain);
}

const formats::ObjectEntry* GameSounds::find_object(const sim::Entity& entity) const
{
	return entity.type < data.objects.size() ? &data.objects[entity.type] : nullptr;
}
} // namespace app
