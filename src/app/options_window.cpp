#include "app/options_window.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <vector>

namespace app
{
namespace
{
constexpr double trial_seconds = 12.0;
constexpr float margin = 40.0f;

std::string to_string(ScreenSize size)
{
	return std::format("{} x {}", size.width, size.height);
}

void draw_label(const char* text, float field_x, float field_width)
{
	ImGui::SetCursorPosX(margin * Ui::get_scale());
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(text);
	ImGui::SameLine(field_x);
	ImGui::SetNextItemWidth(field_width);
}

// returns whether another one was chosen
bool draw_choice(const char* label, std::size_t& value, const std::vector<std::string>& names, float field_x, float field_width)
{
	draw_label(label, field_x, field_width);
	if (!ImGui::BeginCombo((std::string("##") + label).c_str(), names[value].c_str())) return false;
	bool has_changed = false;
	for (std::size_t i = 0; i < names.size(); i++)
	{
		// such as two graphics cards of the same kind
		ImGui::PushID(int(i));
		const bool is_chosen = ImGui::Selectable(names[i].c_str(), i == value);
		ImGui::PopID();
		if (!is_chosen || i == value) continue;
		value = i;
		has_changed = true;
	}
	ImGui::EndCombo();
	return has_changed;
}
} // namespace

void OptionsWindow::close()
{
	if (trial) display.apply(trial->old_settings);
	trial.reset();
	is_shown = false;
	shows_keys = false;
	stop_choosing_key();
}

void OptionsWindow::go_back()
{
	if (!shows_keys) close();
	stop_choosing_key();
	shows_keys = false;
}

void OptionsWindow::draw()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 size(860.0f * scale, (has_expansion ? 910.0f : 845.0f) * scale);
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y / 2.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(25, 18, 10, 240));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(120, 85, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(40, 30, 18, 250));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f * scale, 11.0f * scale));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * scale, 16.0f * scale));
	ImGui::Begin("options", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(fonts.get_title());
	ImGui::SetCursorPos(ImVec2(margin * scale, 26.0f * scale));
	ImGui::TextUnformatted(shows_keys ? "Keys" : "Options");
	ImGui::PopFont();
	if (shows_keys) draw_keys(size);
	else draw_main_page(size);
	ImGui::End();
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(5);
}

void OptionsWindow::draw_main_page(ImVec2 size)
{
	const float scale = Ui::get_scale();

	const float field_x = 330.0f * scale;
	const float field_width = size.x - field_x - margin * scale;
	ImGui::PushFont(fonts.get_text());
	ImGui::SetCursorPosY(100.0f * scale);
	ImGui::BeginDisabled(trial.has_value());
	draw_graphics(field_x, field_width);
	draw_sound(field_x, field_width);
	draw_mouse(field_x, field_width);
	ImGui::EndDisabled();
	ImGui::PopFont();
	if (trial) draw_trial(size);
	else
	{
		const ImVec2 button(360.0f * scale, 84.0f * scale);
		ImGui::PushFont(fonts.get_title());
		ImGui::SetCursorPos(ImVec2(margin * scale, size.y - button.y - 30.0f * scale));
		if (Ui::draw_framed_button("Keys", button, true, button_frame))
		{
			shows_keys = true;
			key_message.clear();
		}
		ImGui::SetCursorPos(ImVec2(size.x - button.x - margin * scale, size.y - button.y - 30.0f * scale));
		if (Ui::draw_framed_button("Done", button, true, button_frame)) close();
		ImGui::PopFont();
	}
}

void OptionsWindow::stop_choosing_key()
{
	keys.stop_choosing();
	key_choice.reset();
}

void OptionsWindow::bind(KeyAction action, std::size_t index, KeyCode key)
{
	key_message.clear();
	if (!keys.can_bind(action, index, key))
	{
		key_message = "The menu always needs a key. Give it another one first.";
		return;
	}
	const std::optional<KeyAction> old_action = keys.bind(action, index, key);
	if (!old_action) return;
	const std::string left = keys.get_name(*old_action);
	key_message = std::format("{} was \"{}\" before, which {}.", get_key_name(key), key_actions[std::size_t(*old_action)].name, left.empty() ? "has no key now" : "still has " + left);
}

void OptionsWindow::draw_keys(ImVec2 size)
{
	const float scale = Ui::get_scale();
	if (const std::optional<KeyCode> key = keys.take_chosen_key(); key && key_choice)
	{
		bind(key_choice->action, key_choice->index, *key);
		key_choice.reset();
	}
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	const float bottom = size.y - button.y - 30.0f * scale;
	const float key_width = 200.0f * scale;
	ImGui::PushFont(fonts.get_text());
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f * scale, 6.0f * scale));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f * scale, 6.0f * scale));
	ImGui::SetCursorPos(ImVec2(margin * scale, 90.0f * scale));
	ImGui::BeginChild("keys", ImVec2(size.x - margin * 1.5f * scale, bottom - 144.0f * scale));
	const float key_x = ImGui::GetContentRegionAvail().x - 2.0f * key_width - 12.0f * scale;
	bool has_clicked = false;
	for (std::size_t i = 0; i < key_action_count; i++)
	{
		const KeyActionInfo& info = key_actions[i];
		if (info.group)
		{
			if (i > 0) ImGui::Dummy(ImVec2(0.0f, 8.0f * scale));
			ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.5f, 1.0f), "%s", info.group);
		}
		ImGui::PushID(int(i));
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(info.name);
		for (std::size_t j = 0; j < 2; j++)
		{
			ImGui::SameLine(key_x + float(j) * (key_width + 8.0f * scale));
			const bool is_chosen = key_choice && key_choice->action == KeyAction(i) && key_choice->index == j;
			const std::string text = is_chosen ? "Press a key" : get_key_name(keys.get_map()[i][j]);
			if (is_chosen) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(190, 130, 40, 255));
			if (ImGui::Button(std::format("{}###{}", text, j).c_str(), ImVec2(key_width, 0.0f)))
			{
				has_clicked = true;
				stop_choosing_key();
				key_message.clear();
				if (!is_chosen)
				{
					key_choice = KeyChoice{.action = KeyAction(i), .index = j};
					keys.start_choosing();
				}
			}
			else if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
			{
				stop_choosing_key();
				bind(KeyAction(i), j, 0);
			}
			if (is_chosen) ImGui::PopStyleColor();
		}
		ImGui::PopID();
	}
	ImGui::EndChild();
	ImGui::PopStyleVar(2);
	// somewhere else
	if (!has_clicked && key_choice && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) stop_choosing_key();
	ImGui::SetCursorPos(ImVec2(margin * scale, bottom - 42.0f * scale));
	if (key_message.empty()) ImGui::TextDisabled("Click on a key to change it, right-click to remove it.");
	else ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", key_message.c_str());
	ImGui::PopFont();
	ImGui::PushFont(fonts.get_title());
	// not where the button for this page was, so that a double click doesn't lose anything
	ImGui::SetCursorPos(ImVec2(size.x - button.x - margin * scale, bottom));
	if (Ui::draw_framed_button("Usual keys", button, true, button_frame))
	{
		stop_choosing_key();
		key_message.clear();
		keys.reset();
	}
	ImGui::SetCursorPos(ImVec2(margin * scale, bottom));
	if (Ui::draw_framed_button("Back", button, true, button_frame)) go_back();
	ImGui::PopFont();
}

void OptionsWindow::draw_graphics(float field_x, float field_width)
{
	const GraphicsSettings settings = display.get_settings();
	GraphicsSettings new_settings = settings;
	bool has_changed = false;

	std::size_t mode = settings.is_fullscreen ? 1 : 0;
	has_changed |= draw_choice("Display", mode, {"Window", "Full screen"}, field_x, field_width);
	new_settings.is_fullscreen = mode == 1;

	const std::vector<ScreenSize> sizes = display.find_sizes(settings.is_fullscreen);
	std::vector<std::string> names;
	if (settings.is_fullscreen) names.push_back("Same as the display");
	const std::size_t first_size = names.size();
	for (const ScreenSize size : sizes) names.push_back(to_string(size));
	const std::optional<ScreenSize> current = settings.is_fullscreen ? settings.fullscreen_size : settings.window_size;
	const auto found = current ? std::ranges::find(sizes, *current) : sizes.end();
	std::size_t resolution = found == sizes.end() ? 0 : first_size + std::size_t(found - sizes.begin());
	if (!names.empty() && draw_choice("Resolution", resolution, names, field_x, field_width))
	{
		has_changed = true;
		if (!settings.is_fullscreen) new_settings.window_size = sizes[resolution];
		else
		{
			new_settings.fullscreen_size = resolution < first_size ? std::nullopt : std::optional(sizes[resolution - first_size]);
			// not every display shows everything that it claims to
			if (new_settings.fullscreen_size) trial = Trial{.old_settings = settings, .end = ImGui::GetTime() + trial_seconds};
		}
	}

	std::size_t shadows = std::size_t(settings.shadows);
	has_changed |= draw_choice("Shadows", shadows, {"Off", "Low", "High"}, field_x, field_width);
	new_settings.shadows = ShadowQuality(shadows);

	std::vector<std::string> sample_names{"Off"};
	std::size_t samples = 0;
	for (uint32_t count = 2; count <= display.get_max_sample_count(); count *= 2)
	{
		if (count <= settings.sample_count) samples = sample_names.size();
		sample_names.push_back(std::format("{}x", count));
	}
	if (draw_choice("Antialiasing", samples, sample_names, field_x, field_width))
	{
		has_changed = true;
		new_settings.sample_count = 1u << samples;
	}

	std::size_t frame_rate = std::size_t(settings.frame_rate);
	has_changed |= draw_choice("Frame rate", frame_rate, {"VSync", "Same as the display", "Unlimited"}, field_x, field_width);
	new_settings.frame_rate = render::FrameRate(frame_rate);
	if (has_changed) display.apply(new_settings);
}

void OptionsWindow::draw_sound(float field_x, float field_width)
{
	const auto draw_volume = [&](const char* label, float& volume)
	{
		draw_label(label, field_x, field_width);
		float percentage = volume * 100.0f;
		if (ImGui::SliderFloat((std::string("##") + label).c_str(), &percentage, 0.0f, 100.0f, "%.0f %%", ImGuiSliderFlags_AlwaysClamp)) volume = percentage / 100.0f;
	};
	draw_volume("Sound", preferences.sound_volume);
	draw_volume("Music", preferences.music_volume);
	if (!has_expansion) return;
	std::size_t title = preferences.shows_expansion_title ? 1 : 0;
	if (draw_choice("Main menu", title, {"Empire Earth", "The Art of Conquest"}, field_x, field_width)) preferences.shows_expansion_title = title == 1;
}

void OptionsWindow::draw_mouse(float field_x, float field_width)
{
	std::size_t choice = preferences.moves_at_edges ? 1 : 0;
	if (draw_choice("Mouse at the edge", choice, {"Does nothing", "Moves the view"}, field_x, field_width)) preferences.moves_at_edges = choice == 1;
}

void OptionsWindow::draw_trial(ImVec2 size)
{
	const float scale = Ui::get_scale();
	const double seconds = trial->end - ImGui::GetTime();
	const std::string text = std::format("Keep this resolution? Otherwise, the old one comes back in {} seconds.", std::max(int(std::ceil(seconds)), 0));
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	const float y = size.y - button.y - 30.0f * scale;
	ImGui::PushFont(fonts.get_text());
	ImGui::SetCursorPos(ImVec2(margin * scale, y - 44.0f * scale));
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", text.c_str());
	ImGui::PopFont();
	ImGui::PushFont(fonts.get_title());
	ImGui::SetCursorPos(ImVec2(margin * scale, y));
	const bool is_rejected = Ui::draw_framed_button("Go back", button, true, button_frame) || seconds <= 0.0;
	ImGui::SetCursorPos(ImVec2(size.x - button.x - margin * scale, y));
	const bool is_accepted = Ui::draw_framed_button("Keep it", button, true, button_frame);
	ImGui::PopFont();
	if (is_rejected) display.apply(trial->old_settings);
	if (is_rejected || is_accepted) trial.reset();
}
} // namespace app
