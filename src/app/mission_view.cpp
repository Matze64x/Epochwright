#include "app/mission_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>
#include <utility>

#include <imgui.h>
#include <spdlog/spdlog.h>

namespace app
{
namespace
{
using formats::ScriptEffect;

constexpr float fade_seconds = 1.0f;
constexpr float flare_seconds = 12.0f;
constexpr std::size_t max_objective_count = 40;
// how far the camera is away in cells, for 0 and 100 percent
constexpr float closest_distance = 4.0f;
constexpr float farthest_distance = 20.0f;
constexpr float game_distance = 17.0f;

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	return {to_float(value.x), to_float(value.y)};
}

float get_smooth(float part)
{
	return part * part * (3.0f - 2.0f * part);
}

// for a circle, the shorter way
float turn(float from, float to, float part)
{
	constexpr float full_turn = 2.0f * std::numbers::pi_v<float>;
	return from + std::remainder(to - from, full_turn) * part;
}
} // namespace

MissionView::MissionView(Ui& ui, SoundPlayer& sound_player, formats::ScenarioScript new_script, std::optional<CampaignFiles> new_files, sim::PlayerId player) : MissionScreen(ui, sound_player, player), script(std::move(new_script)), files(std::move(new_files))
{}

std::string MissionView::get_name(const sim::World& world, sim::EntityId id) const
{
	if (const auto name = names.find(id); name != names.end()) return name->second;
	const uint32_t type = world.get_entities()[id].type;
	const GameData& data = ui.get_data();
	return type < data.objects.size() ? data.get_name(data.objects[type]) : std::string();
}

std::optional<glm::vec2> MissionView::find_place(const sim::World& world, std::optional<uint32_t> area, std::optional<uint32_t> selector) const
{
	if (selector && *selector < world.get_script()->selectors.size())
	{
		const std::vector<sim::EntityId> found = world.find_selected(*selector);
		if (!found.empty()) return to_vec2(world.get_entities()[found[0]].position);
	}
	if (area && *area < world.get_script()->areas.size())
	{
		const sim::Script::Area& place = world.get_script()->areas[*area];
		return place.ground ? to_vec2(*place.ground) : (to_vec2(place.first) + to_vec2(place.last)) / 2.0f;
	}
	return std::nullopt;
}

std::optional<std::vector<std::byte>> MissionView::find_sound(const std::string& name) const
{
	if (name.empty()) return std::nullopt;
	if (files)
	{
		if (std::optional<std::vector<std::byte>> sound = files->find_sound(name)) return sound;
	}
	const formats::SsaArchive& archive = ui.get_data().archive;
	for (const char* const extension : {"", ".wav", ".mp3"})
	{
		const formats::SsaArchive::Entry* const entry = archive.find("sounds/" + name + extension);
		if (!entry) continue;
		try
		{
			return archive.read(*entry);
		}
		catch (const std::exception& e)
		{
			spdlog::warn("{}: {}", entry->name, e.what());
			return std::nullopt;
		}
	}
	return std::nullopt;
}

void MissionView::play_sound(const std::string& name)
{
	if (const std::optional<std::vector<std::byte>> sound = find_sound(name)) sound_player.play_file(*sound);
}

void MissionView::show_text(const ScriptEffect& effect, const sim::World& world, const std::vector<sim::EntityId>& subjects, bool is_watched)
{
	using Action = ScriptEffect::MediaAction;
	if (Action(effect.action) == Action::Sound)
	{
		if (is_watched) play_sound(effect.sound);
		return;
	}
	const std::string objective = trim(effect.objective);
	if (effect.clears_objectives) objectives.clear();
	// the empty ones only made some space
	if (!objective.empty() && !std::ranges::contains(objectives, objective))
	{
		if (objectives.size() >= max_objective_count) objectives.erase(objectives.begin());
		objectives.push_back(objective);
		has_new_objective = true;
	}
	const std::string text = trim(effect.text);
	if (!is_watched) return;
	if (Action(effect.action) == Action::Dialogue)
	{
		if (text.empty() && effect.sound.empty()) return;
		lines.push_back({.speaker = effect.speaker && !subjects.empty() ? get_name(world, subjects[0]) : std::string(), .text = text, .sound = effect.sound, .seconds = get_reading_seconds(text)});
		return;
	}
	if (text.empty()) return;
	add_message(text, std::max(get_reading_seconds(text), 8.0f));
}

void MissionView::move_camera(const ScriptEffect& effect, const sim::World& world, RtsCamera& camera, bool is_watched)
{
	std::optional<glm::vec2> place;
	followed.reset();
	if (effect.uses_shown_area) place = find_place(world, effect.shown_area, std::nullopt);
	else
	{
		place = find_place(world, effect.shown_area, effect.shown_object);
		if (effect.follows_object && effect.shown_object)
		{
			const std::vector<sim::EntityId> found = world.find_selected(*effect.shown_object);
			if (!found.empty()) followed = found[0];
		}
	}
	first_shot = {.target = camera.get_target(), .distance = camera.get_distance(), .angle = camera.get_angle()};
	last_shot = first_shot;
	if (place) last_shot.target = *place;
	if (effect.camera_distance > 0) last_shot.distance = glm::mix(closest_distance, farthest_distance, std::min(float(effect.camera_distance - 1) / 100.0f, 1.0f));
	if (cinematic && effect.direction_object)
	{
		const std::vector<sim::EntityId> found = world.find_selected(*effect.direction_object);
		if (!found.empty())
		{
			const glm::vec2 facing = to_vec2(world.get_entities()[found[0]].facing);
			last_shot.angle = camera.get_angle(facing);
		}
	}
	shot_age = 0.0f;
	shot_seconds = is_watched ? float(effect.camera_seconds) : 0.0f;
	is_camera_moving = true;
}

void MissionView::add_effect(const ScriptEffect& effect, const sim::World& world)
{
	const std::optional<glm::vec2> place = find_place(world, effect.place_area, effect.place_object);
	if (!place) return;
	// in dbgfxeffects; the weather isn't shown yet
	switch (effect.graphic.value_or(0))
	{
	case 43:
	case 118:
	case 122:
	case 126:
	case 143:
	case 203:
	case 207: effects.push_back({Effect::Kind::Explosion, *place}); break;
	case 64: effects.push_back({Effect::Kind::NuclearExplosion, *place}); break;
	case 49:
	case 175:
	case 219:
	case 227:
	case 231: effects.push_back({Effect::Kind::Fire, *place}); break;
	case 36:
	case 90:
	case 95:
	case 100:
	case 104:
	case 170:
	case 179: effects.push_back({Effect::Kind::Smoke, *place}); break;
	default: break;
	}
}

void MissionView::update(const sim::World& world, RtsCamera& camera, bool is_watched)
{
	const std::vector<sim::ScriptEvent>& events = world.get_script_state().events;
	for (; event_count < events.size(); event_count++)
	{
		const sim::ScriptEvent& event = events[event_count];
		if (event.effect >= script.effects.size()) continue;
		const ScriptEffect& effect = script.effects[event.effect];
		if (effect.type == ScriptEffect::Type::Media) show_text(effect, world, event.subjects, is_watched);
		else if (effect.type == ScriptEffect::Type::Object && ScriptEffect::ObjectAction(effect.action) == ScriptEffect::ObjectAction::SetName)
		{
			for (const sim::EntityId id : event.subjects) names[id] = trim(effect.new_name);
		}
		else if (effect.type == ScriptEffect::Type::Player)
		{
			switch (ScriptEffect::PlayerAction(effect.action))
			{
			case ScriptEffect::PlayerAction::Camera: move_camera(effect, world, camera, is_watched); break;
			case ScriptEffect::PlayerAction::FadeIn: darkness_goal = 0.0f; break;
			case ScriptEffect::PlayerAction::FadeOut: darkness_goal = 1.0f; break;
			case ScriptEffect::PlayerAction::ShowMap: map_shown = true; break;
			case ScriptEffect::PlayerAction::HideMap: map_shown = false; break;
			case ScriptEffect::PlayerAction::Flare:
				if (const std::optional<glm::vec2> place = find_place(world, effect.shown_area, effect.shown_object); place && is_watched) flares.push_back({.position = *place, .seconds_left = flare_seconds});
				break;
			default: break;
			}
		}
		else if (effect.type == ScriptEffect::Type::Game)
		{
			switch (ScriptEffect::GameAction(effect.action))
			{
			case ScriptEffect::GameAction::StartCinematic: cinematic = true; break;
			case ScriptEffect::GameAction::EndCinematic:
				has_ended |= cinematic;
				cinematic = false;
				// nobody could play in the dark
				darkness_goal = 0.0f;
				followed.reset();
				is_camera_moving = false;
				camera.set_angle(0.0f);
				camera.set_distance(game_distance);
				break;
			case ScriptEffect::GameAction::Graphic:
				if (is_watched) add_effect(effect, world);
				break;
			default: break;
			}
		}
	}
	if (is_watched) return;
	// what is over by now
	lines.clear();
	is_line_started = false;
	sound_player.stop_voice();
	darkness = darkness_goal;
	animate(world, camera, 0.0f, false);
}

void MissionView::animate(const sim::World& world, RtsCamera& camera, float seconds, bool is_paused)
{
	sound_player.pause_voice(is_paused);
	if (is_paused) return;
	if (is_camera_moving)
	{
		shot_age += seconds;
		const float part = shot_seconds > 0.0f ? std::min(shot_age / shot_seconds, 1.0f) : 1.0f;
		const float smooth = get_smooth(part);
		if (followed && world.get_entities()[*followed].is_alive) last_shot.target = to_vec2(world.get_entities()[*followed].position);
		camera.look_at(glm::mix(first_shot.target, last_shot.target, smooth));
		camera.set_distance(glm::mix(first_shot.distance, last_shot.distance, smooth));
		camera.set_angle(turn(first_shot.angle, last_shot.angle, smooth));
		// outside of a cinematic, the player moves it afterwards
		if (part >= 1.0f && (!followed || !cinematic)) is_camera_moving = false;
	}
	const float step = seconds / fade_seconds;
	darkness += std::clamp(darkness_goal - darkness, -step, step);

	if (!lines.empty())
	{
		if (!is_line_started)
		{
			is_line_started = true;
			line_seconds_left = lines.front().seconds;
			if (const std::optional<std::vector<std::byte>> voice = find_sound(lines.front().sound))
			{
				constexpr float pause = 0.4f;
				if (const float duration = sound_player.play_voice(*voice); duration > 0.0f) line_seconds_left = duration + pause;
			}
		}
		line_seconds_left -= seconds;
		if (line_seconds_left <= 0.0f)
		{
			lines.pop_front();
			is_line_started = false;
		}
	}
	let_pass(seconds);
}

void MissionView::draw_scene(const sim::World&, float top)
{
	ImGui::PushFont(ui.get_text_font());
	draw_frame();
	if (!lines.empty() && is_line_started) draw_line(lines.front().speaker, lines.front().text, top);
	draw_messages(top);
	ImGui::PopFont();
}

bool MissionView::close_window()
{
	return std::exchange(window, Window::None) != Window::None;
}

// how the others think of the player, and what they can be given
void MissionView::draw_windows(const sim::World&, RtsCamera&, float top)
{
	if (cinematic) return;
	ImGui::PushFont(ui.get_text_font());
	if (begin_objectives(top))
	{
		ImGui::PushTextWrapPos(0.0f);
		if (objectives.empty()) ImGui::TextDisabled("None yet");
		for (const std::string& objective : objectives) ImGui::TextUnformatted(objective.c_str());
		ImGui::PopTextWrapPos();
		const auto add_button = [&](const char* label, Window other, bool is_there)
		{
			if (!is_there) return;
			if (ImGui::Button(label)) window = window == other ? Window::None : other;
			ImGui::SameLine();
		};
		add_button("Hints", Window::Hints, !script.hints.empty());
		add_button("History", Window::History, !script.history.empty());
		if (ImGui::Button("Diplomacy")) wants_diplomacy = true;
	}
	end_objectives();
	bool is_open = true;
	switch (window)
	{
	case Window::None: break;
	case Window::Hints: is_open = draw_text("Hints", script.hints); break;
	case Window::History: is_open = draw_text("History", script.history); break;
	}
	if (!is_open) window = Window::None;
	ImGui::PopFont();
}
} // namespace app
