#include "app/mission_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>

#include <imgui.h>
#include <spdlog/spdlog.h>

namespace app
{
namespace
{
using formats::ScriptEffect;

constexpr float fade_seconds = 1.0f;
constexpr float flare_seconds = 12.0f;
constexpr std::size_t max_message_count = 5;
constexpr std::size_t max_objective_count = 40;
// how far the camera is away in cells, for 0 and 100 percent
constexpr float closest_distance = 4.0f;
constexpr float farthest_distance = 20.0f;
constexpr float game_distance = 17.0f;
constexpr ImU32 text_color = IM_COL32(248, 240, 222, 255);
constexpr ImU32 title_color = IM_COL32(255, 224, 150, 255);

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	return {to_float(value.x), to_float(value.y)};
}

std::string trim(std::string_view text)
{
	const std::size_t first = text.find_first_not_of(" \t\r\n");
	if (first == std::string_view::npos) return {};
	return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

float get_reading_seconds(const std::string& text)
{
	constexpr float letters_per_second = 15.0f;
	return std::clamp(float(text.size()) / letters_per_second, 3.0f, 20.0f);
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

MissionView::MissionView(Ui& ui, SoundPlayer& sound_player, formats::ScenarioScript new_script, std::optional<CampaignFiles> new_files, std::vector<std::string> new_player_names, sim::PlayerId player) : ui(ui), sound_player(sound_player), script(std::move(new_script)), files(std::move(new_files)), player_names(std::move(new_player_names)), player(player)
{}

MissionView::~MissionView()
{
	sound_player.stop_voice();
}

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
		if (const formats::SsaArchive::Entry* const entry = archive.find("sounds/" + name + extension)) return archive.read(*entry);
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
	if (messages.size() >= max_message_count) messages.erase(messages.begin());
	messages.push_back({.text = text, .seconds_left = std::max(get_reading_seconds(text), 8.0f)});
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
			last_shot.angle = RtsCamera::get_angle(facing);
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
	for (Message& message : messages) message.seconds_left -= seconds;
	std::erase_if(messages, [](const Message& message) { return message.seconds_left <= 0.0f; });
	for (Flare& flare : flares) flare.seconds_left -= seconds;
	std::erase_if(flares, [](const Flare& flare) { return flare.seconds_left <= 0.0f; });
}

// what is said now
void MissionView::draw_line(float top) const
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const Line& line = lines.front();
	ImFont* const font = ui.get_text_font();
	const float font_size = ImGui::GetFontSize() * (cinematic ? 1.15f : 1.0f);
	const float padding = 18.0f * scale;
	const float width = std::min((cinematic ? 1200.0f : 860.0f) * scale, screen.x - 4.0f * padding);
	const ImVec2 text_size = font->CalcTextSizeA(font_size, FLT_MAX, width, line.text.c_str());
	const float title_height = line.speaker.empty() ? 0.0f : font_size + 6.0f * scale;
	const float height = title_height + text_size.y;
	const float x = (screen.x - width) / 2.0f;
	const float y = cinematic ? screen.y - height - 28.0f * scale : top + padding + 8.0f * scale;
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	list->AddRectFilled(ImVec2(x - padding, y - padding * 0.7f), ImVec2(x + width + padding, y + height + padding * 0.7f), IM_COL32(20, 14, 8, cinematic ? 150 : 225), 8.0f * scale);
	if (!line.speaker.empty()) list->AddText(font, font_size, ImVec2(x, y), title_color, line.speaker.c_str());
	list->AddText(font, font_size, ImVec2(x, y + title_height), text_color, line.text.c_str(), nullptr, width);
}

void MissionView::draw_scene(const sim::World&, float top)
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	ImGui::PushFont(ui.get_text_font());
	if (darkness > 0.0f) list->AddRectFilled(ImVec2(0.0f, 0.0f), screen, IM_COL32(0, 0, 0, int(255.0f * darkness)));
	if (cinematic)
	{
		const float bar = screen.y * 0.09f;
		list->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(screen.x, bar), IM_COL32(0, 0, 0, 255));
		list->AddRectFilled(ImVec2(0.0f, screen.y - bar), screen, IM_COL32(0, 0, 0, 255));
		const std::string key = ui.get_keys().get_name(KeyAction::SkipCinematic);
		if (!key.empty())
		{
			const std::string text = key + " skips this";
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			list->AddText(ImVec2(screen.x - size.x - 24.0f * scale, (bar - size.y) / 2.0f), IM_COL32(190, 180, 160, 255), text.c_str());
		}
	}
	if (!lines.empty() && is_line_started) draw_line(top);
	// below what is said
	float y = cinematic ? screen.y * 0.09f + 14.0f * scale : top + 170.0f * scale;
	for (const Message& message : messages)
	{
		const float width = std::min(860.0f * scale, screen.x * 0.8f);
		const int alpha = int(255.0f * std::min(message.seconds_left / 0.6f, 1.0f));
		const ImVec2 size = ImGui::CalcTextSize(message.text.c_str(), nullptr, false, width);
		const ImVec2 position((screen.x - size.x) / 2.0f, y);
		list->AddRectFilled(ImVec2(position.x - 14.0f * scale, y - 5.0f * scale), ImVec2(position.x + size.x + 14.0f * scale, y + size.y + 5.0f * scale), IM_COL32(20, 14, 8, alpha * 190 / 255), 6.0f * scale);
		list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), position, IM_COL32(255, 230, 170, alpha), message.text.c_str(), nullptr, width);
		y += size.y + 16.0f * scale;
	}
	ImGui::PopFont();
}

bool MissionView::close_window()
{
	return std::exchange(window, Window::None) != Window::None;
}

void MissionView::draw_text(const char* title, const std::string& text)
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	bool is_open = true;
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.42f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(std::min(980.0f * scale, screen.x * 0.9f), screen.y * 0.55f), ImGuiCond_Appearing);
	if (ImGui::Begin(title, &is_open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse))
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(text.c_str());
		ImGui::PopTextWrapPos();
	}
	ImGui::End();
	if (!is_open) window = Window::None;
}

// how the others think of the player, and what they can be given
void MissionView::draw_diplomacy(const sim::World& world, std::vector<sim::Command>& commands)
{
	constexpr uint32_t amount = 100;
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	bool is_open = true;
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.42f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::Begin("Diplomacy", &is_open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("A click on a resource gives 100 of it.");
		const float icon_size = 34.0f * scale;
		for (std::size_t i = 1; i < world.get_players().size(); i++)
		{
			const sim::PlayerId other = sim::PlayerId(i);
			const bool has_anything = std::ranges::any_of(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == other && world.get_type(entity).hit_points > 0; });
			if (other == player || !has_anything) continue;
			ImGui::PushID(int(i));
			const bool attacks = world.are_enemies(other, player);
			const bool is_attacked = world.are_enemies(player, other);
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(attacks ? ImVec4(1.0f, 0.5f, 0.4f, 1.0f) : is_attacked ? ImVec4(1.0f, 0.85f, 0.5f, 1.0f) : ImVec4(0.6f, 1.0f, 0.6f, 1.0f), "%s: %s", get_player_name(i).c_str(), attacks ? "enemy" : is_attacked ? "neutral" : "ally");
			for (std::size_t resource = 0; resource < sim::resource_count; resource++)
			{
				ImGui::SameLine(resource == 0 ? 420.0f * scale : 0.0f);
				ImGui::PushID(int(resource));
				ImGui::BeginDisabled(world.get_players()[player].resources[resource] < amount);
				const std::optional<UiImage> icon = ui.find_resource_icon(resource);
				const bool is_pressed = icon ? ImGui::ImageButton("give", icon->texture, ImVec2(icon_size * 1.5f, icon_size), icon->first, icon->second) : ImGui::Button("100");
				if (is_pressed) commands.push_back(sim::TributeCommand{.player = player, .receiver = other, .resource = uint32_t(resource), .amount = amount});
				ImGui::EndDisabled();
				ImGui::PopID();
			}
			ImGui::PopID();
		}
	}
	ImGui::End();
	if (!is_open) window = Window::None;
}

void MissionView::draw_windows(const sim::World& world, float top, std::vector<sim::Command>& commands)
{
	if (cinematic) return;
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetNextWindowPos(ImVec2(12.0f * scale, top + 12.0f * scale));
	const float width = 400.0f * scale;
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, screen.y * 0.45f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(24, 17, 10, 205));
	ImGui::Begin("objectives", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
	const std::string key = ui.get_keys().get_name(KeyAction::Objectives);
	const std::string title = std::string("Objectives") + (key.empty() ? "" : " (" + key + ")");
	if (ImGui::Selectable(title.c_str(), are_objectives_shown)) toggle_objectives();
	if (are_objectives_shown)
	{
		has_new_objective = false;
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
		add_button("Diplomacy", Window::Diplomacy, true);
	}
	else if (has_new_objective) ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "There is a new one");
	ImGui::End();
	ImGui::PopStyleColor();
	switch (window)
	{
	case Window::None: break;
	case Window::Hints: draw_text("Hints", script.hints); break;
	case Window::History: draw_text("History", script.history); break;
	case Window::Diplomacy: draw_diplomacy(world, commands); break;
	}
	ImGui::PopFont();
}
} // namespace app
