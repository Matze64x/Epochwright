#include "app/second_mission_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <span>
#include <utility>

#include <imgui.h>

#include "app/second_game.hpp"

namespace app
{
namespace
{
using Shot = formats::SecondMap::Shot;
using Objective = script::MissionObjective;

constexpr float flare_seconds = 12.0f;
constexpr float message_seconds = 8.0f;
// how far the camera is away in cells, for 0 and 1
constexpr float closest_distance = 10.0f;
constexpr float farthest_distance = 25.0f;
// as the missions count them, from 1
constexpr std::array<const char*, 9> resource_names{"food", "wood", "stone", "gold", "tin", "iron", "saltpeter", "oil", "uranium"};

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	return {to_float(value.x), to_float(value.y)};
}

glm::vec2 to_vec2(std::array<float, 2> value)
{
	return {value[0], value[1]};
}

glm::vec3 to_vec3(std::array<float, 3> value)
{
	return {value[0], value[1], value[2]};
}

// a smooth way through all of the points
glm::vec3 find_position(std::span<const Shot::Point> points, float progress)
{
	if (points.empty()) return {};
	std::size_t next = 1;
	while (next < points.size() && points[next].progress < progress) next++;
	if (next >= points.size()) return to_vec3(points.back().position);
	const auto get = [&](std::ptrdiff_t index) { return to_vec3(points[std::size_t(std::clamp<std::ptrdiff_t>(index, 0, std::ptrdiff_t(points.size()) - 1))].position); };
	const std::ptrdiff_t i = std::ptrdiff_t(next);
	const float length = points[next].progress - points[next - 1].progress;
	const float t = length > 0.0f ? std::clamp((progress - points[next - 1].progress) / length, 0.0f, 1.0f) : 1.0f;
	const glm::vec3 a = get(i - 2);
	const glm::vec3 b = get(i - 1);
	const glm::vec3 c = get(i);
	const glm::vec3 d = get(i + 1);
	return 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t * t + (3.0f * b - a - 3.0f * c + d) * t * t * t);
}

float find_progress(std::span<const Shot::Time> times, float seconds)
{
	if (times.empty()) return 1.0f;
	std::size_t next = 0;
	while (next < times.size() && times[next].seconds < seconds) next++;
	if (next == 0) return times.front().progress;
	if (next == times.size()) return times.back().progress;
	const float length = times[next].seconds - times[next - 1].seconds;
	return std::lerp(times[next - 1].progress, times[next].progress, length > 0.0f ? (seconds - times[next - 1].seconds) / length : 1.0f);
}
} // namespace

SecondMissionView::SecondMissionView(Ui& ui, SoundPlayer& sound_player, const GameRules& rules, std::string_view mission_name, const std::vector<std::string>& player_names, const std::vector<std::optional<uint32_t>>& civilizations, sim::PlayerId player) :
	MissionScreen(ui, sound_player, player), rules(rules), texts(ui.get_data().second_game->read_texts()), briefing(read_second_briefing(*ui.get_data().second_game, texts, mission_name)), player_names(player_names), civilizations(civilizations)
{}

std::string SecondMissionView::get_text(std::string_view key) const
{
	return trim(get_plain_text(texts, key));
}

std::string SecondMissionView::get_player_name(double number) const
{
	return number >= 0.0 && std::size_t(number) < player_names.size() ? player_names[std::size_t(number)] : std::string();
}

std::string SecondMissionView::get_text(const script::MissionText& text) const
{
	using Kind = script::MissionText::Argument::Kind;
	std::string result = get_text(text.key);
	for (const script::MissionText::Argument& argument : text.arguments)
	{
		std::string value;
		switch (argument.kind)
		{
		case Kind::Number: value = std::format("{:g}", std::round(argument.number * 10.0) / 10.0); break;
		case Kind::PlayerName: value = get_player_name(argument.number); break;
		case Kind::PlayerCivilization:
			if (const std::size_t index = std::size_t(std::max(argument.number, 0.0)); index < civilizations.size() && civilizations[index]) value = rules.civilizations[*civilizations[index]].name;
			break;
		case Kind::Resource:
			if (argument.number >= 1.0 && argument.number <= double(resource_names.size())) value = resource_names[std::size_t(argument.number) - 1];
			break;
		case Kind::Text: value = get_text(argument.text); break;
		}
		// some ask for another spelling with the mark
		for (const std::string& name : {std::format("%{}%", argument.name), std::format("%{}!%", argument.name)})
		{
			for (std::size_t place = result.find(name); place != std::string::npos; place = result.find(name, place + value.size())) result.replace(place, name.size(), value);
		}
	}
	return result;
}

void SecondMissionView::play_voice(const std::string& name)
{
	const std::optional<std::vector<std::byte>> sound = ui.get_data().second_game->load_sound(name);
	if (!sound) return;
	// wind and thunder don't interrupt anybody
	const std::string lower = script::to_lower(name);
	if (lower.starts_with("amb") || lower.starts_with("fx_")) sound_player.play_file(*sound);
	else sound_player.play_voice(*sound);
}

std::vector<glm::vec2> SecondMissionView::find_targets(const Objective& objective, const script::CampaignMission& mission, const sim::World& world) const
{
	std::vector<glm::vec2> targets;
	for (const std::string& name : objective.units)
	{
		const std::optional<sim::EntityId> id = mission.find_unit(name);
		if (id && world.get_entities()[*id].is_on_map()) targets.push_back(to_vec2(world.get_entities()[*id].position));
	}
	for (const std::string& name : objective.areas)
	{
		if (const formats::SecondMap::Area* const area = mission.find_area(name)) targets.push_back(to_vec2(area->center));
	}
	for (const std::string& name : objective.territories)
	{
		if (const std::optional<sim::Vec2> center = mission.find_territory_center(name)) targets.push_back(to_vec2(*center));
	}
	for (const std::array<float, 2>& place : objective.places) targets.push_back(to_vec2(place));
	return targets;
}

void SecondMissionView::show_targets(const Objective& objective, const script::CampaignMission& mission, const sim::World& world, RtsCamera* camera)
{
	const std::vector<glm::vec2> targets = find_targets(objective, mission, world);
	for (const glm::vec2 target : targets) flares.push_back({.position = target, .seconds_left = flare_seconds});
	if (camera && !targets.empty()) camera->look_at(targets.front());
}

void SecondMissionView::show(const script::MissionEvent& event, const script::CampaignMission& mission, RtsCamera& camera, bool is_watched)
{
	using Kind = script::MissionEvent::Kind;
	const glm::vec2 place(event.numbers[0], event.numbers[1]);
	const auto find_objective = [&](const std::string& id)
	{
		const std::vector<Objective>& all = mission.get_objectives();
		return std::ranges::find_if(all, [&](const Objective& objective) { return script::to_lower(objective.id) == script::to_lower(id); });
	};
	switch (event.kind)
	{
	case Kind::Dialog:
		if (const std::string text = get_text(event.text); is_watched && !text.empty()) dialogs.push_back({.title = get_text(event.name), .text = text, .is_pausing = event.numbers[0] != 0.0});
		break;
	case Kind::Message:
	{
		const std::string speaker = get_player_name(event.numbers[0]);
		const std::string text = get_text(event.text);
		if (is_watched && !text.empty()) add_message(speaker.empty() || event.numbers[0] == 0.0 ? text : speaker + ": " + text, std::max(get_reading_seconds(text), message_seconds));
		break;
	}
	case Kind::ClearMessages: clear_messages(); break;
	case Kind::Subtitle:
		subtitle = get_text(event.text);
		// usually, the next one comes earlier
		subtitle_seconds = get_reading_seconds(subtitle) + message_seconds;
		break;
	case Kind::ClearSubtitle: subtitle.clear(); break;
	case Kind::Objective:
	{
		const auto objective = find_objective(event.name);
		if (objective == mission.get_objectives().end() || objective->state == Objective::State::Hidden || !is_watched) break;
		has_new_objective = true;
		const std::string name = get_text(objective->name);
		const char* const state = objective->state == Objective::State::Completed ? "Completed" : objective->state == Objective::State::Failed ? "Failed" : "New objective";
		if (!name.empty()) add_message(std::format("{}: {}", state, name), message_seconds);
		break;
	}
	case Kind::ShowObjective:
	{
		const auto objective = find_objective(event.name);
		if (objective != mission.get_objectives().end() && is_watched) dialogs.push_back({.title = get_text(objective->name), .text = get_text(objective->description), .is_pausing = event.numbers[0] != 0.0});
		break;
	}
	case Kind::Voice:
		if (is_watched) play_voice(event.name);
		break;
	case Kind::Sound:
		if (const std::optional<std::vector<std::byte>> sound = is_watched ? ui.get_data().second_game->load_sound(event.name) : std::nullopt) sound_player.play_file(*sound);
		break;
	case Kind::StopSounds: sound_player.stop_voice(); break;
	case Kind::Cinematic: cinematic_seconds = 0.0f; break;
	case Kind::LookAt: camera.look_at(place); break;
	// to the north is how it always is
	case Kind::Heading: camera.set_angle(float(event.numbers[0] - 90.0) * std::numbers::pi_v<float> / 180.0f); break;
	case Kind::Distance: camera.set_distance(std::lerp(closest_distance, farthest_distance, std::clamp(float(event.numbers[0]), 0.0f, 1.0f))); break;
	case Kind::Flare: flares.push_back({.position = place, .seconds_left = std::clamp(float(event.numbers[2]), 1.0f, 120.0f)}); break;
	case Kind::Reveal: discoveries.push_back({.position = place, .radius = float(event.numbers[2])}); break;
	case Kind::RevealArea:
		if (const formats::SecondMap::Area* const area = mission.find_area(event.name)) discoveries.push_back({.position = to_vec2(area->center), .radius = std::max(area->size[0], area->size[1])});
		break;
	case Kind::RevealTerritory:
	{
		// about as large as most of them
		constexpr float territory_radius = 24.0f;
		if (const std::optional<sim::Vec2> center = mission.find_territory_center(event.name)) discoveries.push_back({.position = to_vec2(*center), .radius = territory_radius});
		break;
	}
	case Kind::RevealAll:
	{
		const formats::SecondMap& map = *mission.get_data().map;
		discoveries.push_back({.position = {float(map.width) / 2.0f, float(map.height) / 2.0f}, .radius = std::hypot(float(map.width), float(map.height)) / 2.0f});
		break;
	}
	case Kind::Fog: is_all_shown = event.numbers[0] == 0.0; break;
	case Kind::UnitTitle: names[sim::EntityId(event.numbers[0])] = get_text(event.text); break;
	case Kind::Alliance:
		if (!is_watched) break;
		if (event.numbers[2] != 0.0) add_message(std::format("{} has surrendered", get_player_name(event.numbers[0])), message_seconds);
		else if (event.numbers[0] == double(player) || event.numbers[1] == double(player)) add_message(std::format("{} is your ally now", get_player_name(event.numbers[0] == double(player) ? event.numbers[1] : event.numbers[0])), message_seconds);
		break;
	// What an alert is about has a flare as well. Films, the time of the day and the seasons are left out, and people choose their groups themselves.
	case Kind::Alert:
	case Kind::Music:
	case Kind::Movie:
	case Kind::ControlGroup:
	case Kind::TimeOfDay:
	case Kind::Month: break;
	}
}

void SecondMissionView::update(const sim::World& world, RtsCamera& camera, bool is_watched)
{
	const script::CampaignMission& mission = static_cast<const script::CampaignMission&>(*world.get_mission());
	const std::vector<script::MissionEvent>& events = mission.get_events();
	for (; event_count < events.size(); event_count++) show(events[event_count], mission, camera, is_watched);
	const std::optional<script::CampaignMission::Showing> showing = mission.get_cinematic(world.get_tick_count());
	const bool was_cinematic = std::exchange(cinematic, showing.has_value());
	if (showing) cinematic_seconds = float(world.get_tick_count() - showing->first_tick) / float(sim::ticks_per_second);
	if (was_cinematic && !cinematic)
	{
		camera.leave_view();
		has_ended = true;
	}
	if (is_watched) return;
	subtitle.clear();
	sound_player.stop_voice();
}

void SecondMissionView::animate(const sim::World& world, RtsCamera& camera, float seconds, bool is_paused)
{
	sound_player.pause_voice(is_paused);
	if (!is_paused)
	{
		let_pass(seconds);
		subtitle_seconds -= seconds;
		if (subtitle_seconds <= 0.0f) subtitle.clear();
		// between the ticks
		cinematic_seconds += seconds;
	}
	if (cinematic) fly(static_cast<const script::CampaignMission&>(*world.get_mission()), world, camera);
}

void SecondMissionView::fly(const script::CampaignMission& mission, const sim::World& world, RtsCamera& camera) const
{
	const std::optional<script::CampaignMission::Showing> showing = mission.get_cinematic(world.get_tick_count());
	if (!showing) return;
	const formats::SecondMap& map = *mission.get_data().map;
	const auto shown = std::ranges::find(map.cinematics, showing->name, &formats::SecondMap::Cinematic::name);
	if (shown == map.cinematics.end()) return;
	// which of its shots it is
	const Shot* shot = nullptr;
	float time = cinematic_seconds;
	for (const std::string& name : shown->shots)
	{
		const auto found = std::ranges::find(map.shots, name, &Shot::name);
		if (found == map.shots.end() || found->times.empty() || found->points.empty()) continue;
		if (shot) time -= shot->times.back().seconds;
		shot = &*found;
		if (time < shot->times.back().seconds) break;
	}
	if (!shot) return;
	const float progress = find_progress(shot->times, time);
	const auto get_height = [&](glm::vec2 position)
	{
		const uint32_t x = uint32_t(std::clamp(position.x, 0.0f, float(map.width)));
		const uint32_t y = uint32_t(std::clamp(position.y, 0.0f, float(map.height)));
		return std::max(map.heights[map.get_corner(x, y)], 0.0f);
	};
	const auto find_unit = [&](const std::string& name) -> std::optional<glm::vec3>
	{
		const std::optional<sim::EntityId> id = mission.find_unit(name);
		if (!id) return std::nullopt;
		const sim::Entity& entity = world.get_entities()[*id];
		// where it was if it has died
		const glm::vec2 position = to_vec2(entity.is_on_map() || !entity.carrier ? entity.position : world.get_entities()[*entity.carrier].position);
		constexpr float flying_height = 4.0f;
		return glm::vec3(position, get_height(position) + (world.get_type(entity).is_plane ? flying_height * to_float(entity.altitude) : 0.0f));
	};
	glm::vec3 eye = find_position(shot->points, progress);
	// Some fly with a unit, but others only have it in the middle of a longer way.
	constexpr std::size_t longer_way = 3;
	if (const std::optional<glm::vec3> followed = shot->followed_unit.empty() || shot->points.size() >= longer_way ? std::nullopt : find_unit(shot->followed_unit)) eye = *followed + to_vec3(shot->offset);

	const auto find_direction = [&](const Shot::Target& target)
	{
		glm::vec3 direction = to_vec3(target.position);
		switch (target.kind)
		{
		case Shot::TargetKind::Direction: break;
		case Shot::TargetKind::Point: direction -= eye; break;
		case Shot::TargetKind::Unit:
			if (const std::optional<glm::vec3> unit = find_unit(target.name)) direction += *unit - eye;
			break;
		case Shot::TargetKind::Area:
			if (const formats::SecondMap::Area* const area = mission.find_area(target.name)) direction += glm::vec3(to_vec2(area->center), get_height(to_vec2(area->center))) - eye;
			break;
		}
		const float length = glm::length(direction);
		return length > 0.0f ? direction / length : glm::vec3(0.0f, 1.0f, -1.0f);
	};
	glm::vec3 direction(0.0f);
	if (shot->targets.empty())
	{
		// where it goes
		constexpr float step = 0.05f;
		const float first = std::min(progress, 1.0f - step);
		direction = find_position(shot->points, first + step) - find_position(shot->points, first);
	}
	else
	{
		std::size_t next = 1;
		while (next < shot->targets.size() && shot->targets[next].progress <= progress) next++;
		direction = find_direction(shot->targets[next - 1]);
		if (next < shot->targets.size())
		{
			const float first = shot->targets[next - 1].progress;
			const float length = shot->targets[next].progress - first;
			const float part = length > 0.0f ? std::clamp((progress - first) / length, 0.0f, 1.0f) : 1.0f;
			direction = glm::mix(direction, find_direction(shot->targets[next]), part);
		}
	}
	// not into the ground
	constexpr float min_height = 0.6f;
	eye.z = std::max(eye.z, get_height(glm::vec2(eye)) + min_height);
	camera.set_view(eye, direction);
}

void SecondMissionView::draw_scene(const sim::World& world, float top)
{
	ImGui::PushFont(ui.get_text_font());
	draw_frame();
	if (!subtitle.empty()) draw_line({}, subtitle, top);
	draw_messages(top);
	if (!cinematic)
	{
		// how long there still is for something, and how much is done
		const script::CampaignMission& mission = static_cast<const script::CampaignMission&>(*world.get_mission());
		std::vector<std::string> lines;
		for (const script::CampaignMission::Timer& timer : mission.get_timers())
		{
			if (!timer.is_shown) continue;
			const uint32_t seconds = uint32_t(std::ceil(std::max(timer.seconds, 0.0f)));
			const std::string name = get_text(timer.text);
			const std::string time = std::format("{}:{:02}", seconds / 60, seconds % 60);
			lines.push_back(name.empty() ? time : name + (name.ends_with(':') ? " " : ": ") + time);
		}
		for (const script::CampaignMission::Status& status : mission.get_statuses())
		{
			if (std::string text = status.is_shown ? get_text(status.text) : std::string(); !text.empty()) lines.push_back(std::move(text));
		}
		const float scale = Ui::get_scale();
		ImDrawList* const list = ImGui::GetBackgroundDrawList();
		float y = top + 12.0f * scale;
		for (const std::string& line : lines)
		{
			const ImVec2 size = ImGui::CalcTextSize(line.c_str());
			const float x = ImGui::GetIO().DisplaySize.x - size.x - 24.0f * scale;
			list->AddRectFilled(ImVec2(x - 12.0f * scale, y - 4.0f * scale), ImVec2(x + size.x + 12.0f * scale, y + size.y + 4.0f * scale), IM_COL32(24, 17, 10, 205), 6.0f * scale);
			list->AddText(ImVec2(x, y), IM_COL32(255, 230, 170, 255), line.c_str());
			y += size.y + 12.0f * scale;
		}
	}
	ImGui::PopFont();
}

bool SecondMissionView::close_window()
{
	if (!dialogs.empty() && !cinematic)
	{
		dialogs.pop_front();
		return true;
	}
	return std::exchange(window, Window::None) != Window::None;
}

void SecondMissionView::draw_dialog()
{
	const Dialog& dialog = dialogs.front();
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const float width = std::min(860.0f * scale, screen.x * 0.9f);
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.38f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, screen.y * 0.7f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 240));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.0f * scale, 22.0f * scale));
	ImGui::Begin("dialog", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
	ImGui::PushTextWrapPos(width - 28.0f * scale);
	if (!dialog.title.empty())
	{
		ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", dialog.title.c_str());
		ImGui::Spacing();
	}
	ImGui::TextUnformatted(dialog.text.c_str());
	ImGui::PopTextWrapPos();
	ImGui::Dummy(ImVec2(1.0f, 10.0f * scale));
	const ImVec2 button(240.0f * scale, 64.0f * scale);
	ImGui::SetCursorPosX((width - button.x) / 2.0f);
	const bool is_done = ui.draw_button("Continue", button);
	ImGui::End();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
	if (is_done) dialogs.pop_front();
}

void SecondMissionView::draw_windows(const sim::World& world, RtsCamera& camera, float top)
{
	if (cinematic) return;
	const script::CampaignMission& mission = static_cast<const script::CampaignMission&>(*world.get_mission());
	ImGui::PushFont(ui.get_text_font());
	if (begin_objectives(top))
	{
		bool is_any = false;
		const auto draw = [&](Objective::Kind kind, const char* title)
		{
			bool has_title = false;
			for (const Objective& objective : mission.get_objectives())
			{
				const std::string name = objective.kind != kind || objective.state == Objective::State::Hidden ? std::string() : get_text(objective.name);
				if (name.empty()) continue;
				if (!std::exchange(has_title, true)) ImGui::TextDisabled("%s", title);
				is_any = true;
				const bool is_done = objective.state == Objective::State::Completed;
				const bool is_failed = objective.state == Objective::State::Failed;
				const ImVec4 color = is_done ? ImVec4(0.6f, 0.92f, 0.5f, 1.0f) : is_failed ? ImVec4(0.95f, 0.45f, 0.35f, 1.0f) : ImVec4(0.97f, 0.94f, 0.87f, 1.0f);
				ImGui::PushStyleColor(ImGuiCol_Text, color);
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextUnformatted(std::format("{}{}", name, is_done ? " (done)" : is_failed ? " (failed)" : "").c_str());
				ImGui::PopTextWrapPos();
				ImGui::PopStyleColor();
				if (ImGui::IsItemHovered())
				{
					const std::string description = get_text(objective.description);
					if (!description.empty() && ImGui::BeginTooltip())
					{
						ImGui::PushTextWrapPos(500.0f * Ui::get_scale());
						ImGui::TextUnformatted(description.c_str());
						ImGui::PopTextWrapPos();
						ImGui::EndTooltip();
					}
				}
				if (ImGui::IsItemClicked()) show_targets(objective, mission, world, &camera);
			}
		};
		draw(Objective::Kind::Primary, "To win");
		draw(Objective::Kind::Secondary, "If you like");
		draw(Objective::Kind::Lose, "To avoid");
		if (!is_any) ImGui::TextDisabled("None yet");
		const auto add_button = [&](const char* label, Window other, bool is_there)
		{
			if (!is_there) return;
			if (ImGui::Button(label)) window = window == other ? Window::None : other;
			ImGui::SameLine();
		};
		add_button("Hints", Window::Hints, !briefing.hints.empty());
		add_button("History", Window::History, !briefing.history.empty());
		if (ImGui::Button("Diplomacy")) wants_diplomacy = true;
	}
	end_objectives();
	bool is_open = true;
	switch (window)
	{
	case Window::None: break;
	case Window::Hints: is_open = draw_text("Hints", briefing.hints); break;
	case Window::History: is_open = draw_text("History", briefing.history); break;
	}
	if (!is_open) window = Window::None;
	if (!dialogs.empty()) draw_dialog();
	ImGui::PopFont();
}
} // namespace app
