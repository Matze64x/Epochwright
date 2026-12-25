#include "app/game_sounds.hpp"

#include <algorithm>
#include <map>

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
// by formats::SoundEntry::name
constexpr std::string_view second_fanfare = "ui_techtree_advanceEpoch";
constexpr std::string_view second_alarm = "feedback_under_attack";

constexpr uint64_t ticks_between_work_sounds = 24;
// how long an attack is shown after the last hit, and how far away another one counts as a new one, in cells
constexpr uint64_t ticks_of_attack = 8 * sim::ticks_per_second;
constexpr float attack_radius = 12.0f;
constexpr uint64_t ticks_between_alarms = 30 * sim::ticks_per_second;
// what is this many times as far away as the camera can't be heard
constexpr float hearing_range = 1.3f;
constexpr uint64_t ticks_between_movement_sounds = 40;
// it would drown out the rest
constexpr float movement_gain = 0.45f;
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

GameSounds::GameSounds(SoundPlayer& player, const GameData& data, const sim::World& world, std::string_view background) : sounds(player), data(data)
{
	remember(world);
	sounds.set_background(background.empty() ? day_sound : find_sound(background));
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

void GameSounds::add_attack(glm::vec2 position, uint64_t tick)
{
	const auto known_attack = std::ranges::find_if(attacks, [&](const Attack& attack) { return glm::distance(attack.position, position) < attack_radius; });
	if (known_attack != attacks.end())
	{
		known_attack->last_tick = tick;
		return;
	}
	attacks.push_back({.position = position, .last_tick = tick});
	last_attack = position;
}

void GameSounds::update(const sim::World& world, const Listener& listener, const std::vector<bool>& visible_entities)
{
	const std::span<const sim::Entity> entities = world.get_entities();
	bool is_attacked = false;
	fighting *= fighting_kept_per_tick;
	std::erase_if(attacks, [&](const Attack& attack) { return world.get_tick_count() > attack.last_tick + ticks_of_attack; });
	if (known_player != listener.player)
	{
		attacks.clear();
		last_attack.reset();
	}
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
			add_attack({to_float(entity.position.x), to_float(entity.position.y)}, world.get_tick_count());
		}
		if (is_own && entity.ticks_until_attack > known[i].ticks_until_attack) fighting += 1.0f;
		if (!visible_entities[i]) continue;
		const glm::vec2 position(to_float(entity.position.x), to_float(entity.position.y));
		const float gain = 1.0f - glm::length(position - listener.position) / (listener.distance * hearing_range);
		if (gain <= 0.0f) continue;
		if (known[i].is_alive && !entity.is_alive)
		{
			if (entity.player == 0) continue;
			const GameData::EpochChanges* const changes = find_changes(world, entity);
			play(changes && changes->death_sound ? changes->death_sound : object->death_sound, gain);
			continue;
		}
		if (!entity.is_on_map()) continue;
		if (entity.ticks_until_attack > known[i].ticks_until_attack)
		{
			if (const formats::GraphicsEntry* const graphics = find_graphics(world, entity)) play(graphics->attack_sound, gain);
			continue;
		}
		const bool is_working = !entity.is_moving && (entity.order == sim::Order::Build || (entity.order == sim::Order::Gather && !entity.is_returning && entity.carried_resource));
		if (!is_working || (world.get_tick_count() + i * 7) % ticks_between_work_sounds != 0) continue;
		using Action = formats::GraphicsEntry::Action;
		Action action = Action::Mine;
		uint32_t usual_sound = mining_sound;
		if (entity.order == sim::Order::Build)
		{
			action = Action::Build;
			usual_sound = building_sound;
		}
		else if (*entity.carried_resource == sim::Resource::Wood)
		{
			action = Action::Chop;
			usual_sound = chopping_sound;
		}
		else if (*entity.carried_resource == sim::Resource::Food)
		{
			action = world.get_type(entities[entity.target]).is_building ? Action::Farm : Action::Forage;
			usual_sound = foraging_sound;
		}
		const formats::GraphicsEntry* const graphics = find_graphics(world, entity);
		play(graphics ? graphics->animations[std::size_t(action)].sound.value_or(usual_sound) : usual_sound, gain);
	}
	if (is_attacked && world.get_tick_count() >= next_alarm_tick)
	{
		play(data.second_game ? find_sound(second_alarm) : alarm_sound);
		next_alarm_tick = world.get_tick_count() + ticks_between_alarms;
	}
	const uint32_t epoch = world.get_players()[listener.player].epoch;
	if (known_player == listener.player && epoch > known_epoch)
	{
		const auto fanfare = data.second_game ? std::ranges::find(data.sounds, second_fanfare, &formats::SoundEntry::name) : std::ranges::find(data.sounds, fanfare_path, &formats::SoundEntry::path);
		if (fanfare != data.sounds.end()) play(fanfare->number);
	}
	known_epoch = epoch;
	known_player = listener.player;
	play_movement(world, listener, visible_entities);
	remember(world);
}

void GameSounds::skip_to(const sim::World& world)
{
	remember(world);
	attacks.clear();
	next_alarm_tick = world.get_tick_count();
	known_player.reset();
}

music::Mood GameSounds::get_mood() const
{
	if (fighting > battle_fighting) return music::Mood::Battle;
	return fighting > tense_fighting ? music::Mood::Tense : music::Mood::Calm;
}

void GameSounds::play_selection(const sim::World& world, const sim::Entity& entity)
{
	const formats::ObjectEntry* const object = find_object(entity);
	if (!object) return;
	const std::size_t index = variant++ % object->selection_sounds.size();
	const GameData::EpochChanges* const changes = find_changes(world, entity);
	play(changes && changes->selection_sounds[index] ? changes->selection_sounds[index] : object->selection_sounds[index]);
}

void GameSounds::play_order(const sim::World& world, const sim::Entity& entity)
{
	const formats::ObjectEntry* const object = find_object(entity);
	if (!object) return;
	const std::size_t index = variant++ % object->order_sounds.size();
	const GameData::EpochChanges* const changes = find_changes(world, entity);
	play(changes && changes->order_sounds[index] ? changes->order_sounds[index] : object->order_sounds[index]);
}

void GameSounds::play_at(uint32_t number, glm::vec2 position, const Listener& listener)
{
	const float gain = 1.0f - glm::length(position - listener.position) / (listener.distance * hearing_range);
	if (gain > 0.0f) play(number, gain);
}

// Hooves, engines and oars: each kind only once at a time, from the closest one.
void GameSounds::play_movement(const sim::World& world, const Listener& listener, const std::vector<bool>& visible_entities)
{
	if (world.get_tick_count() % ticks_between_movement_sounds != 0) return;
	std::map<uint32_t, float> gains;
	const std::span<const sim::Entity> entities = world.get_entities();
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		if (!entity.is_on_map() || (!entity.is_moving && !world.get_type(entity).is_plane) || entity.player == 0 || !visible_entities[i]) continue;
		const formats::GraphicsEntry* const graphics = find_graphics(world, entity);
		if (!graphics || !graphics->walking_sound) continue;
		const float gain = 1.0f - glm::length(glm::vec2(to_float(entity.position.x), to_float(entity.position.y)) - listener.position) / (listener.distance * hearing_range);
		if (gain <= 0.0f) continue;
		float& loudest = gains[*graphics->walking_sound];
		loudest = std::max(loudest, gain);
	}
	for (const auto& [sound, gain] : gains) play(sound, gain * movement_gain);
}

const formats::GraphicsEntry* GameSounds::find_graphics(const sim::World& world, const sim::Entity& entity) const
{
	const formats::ObjectEntry* const object = find_object(entity);
	if (!object) return nullptr;
	const GameData::EpochChanges* const changes = find_changes(world, entity);
	const std::optional<uint32_t> index = changes && changes->graphics_index ? changes->graphics_index : object->graphics_index;
	return index && *index < data.graphics.size() ? &data.graphics[*index] : nullptr;
}

const GameData::EpochChanges* GameSounds::find_changes(const sim::World& world, const sim::Entity& entity) const
{
	const formats::ObjectEntry* const object = find_object(entity);
	return object && entity.player != 0 ? data.find_changes(*object, world.get_players()[entity.player].epoch) : nullptr;
}

void GameSounds::play(std::optional<uint32_t> number, std::optional<float> gain)
{
	if (number) sounds.play(*number, gain.value_or(1.0f), gain.has_value());
}

std::optional<uint32_t> GameSounds::find_sound(std::string_view name) const
{
	const auto sound = std::ranges::find(data.sounds, name, &formats::SoundEntry::name);
	return sound == data.sounds.end() ? std::nullopt : std::optional(sound->number);
}

const formats::ObjectEntry* GameSounds::find_object(const sim::Entity& entity) const
{
	return entity.type < data.objects.size() ? &data.objects[entity.type] : nullptr;
}
} // namespace app
