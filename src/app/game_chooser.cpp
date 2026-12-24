#include "app/game_chooser.hpp"

#include <algorithm>
#include <utility>

namespace app
{
GameChooser::GameChooser(const UiFonts& fonts, bool has_first, bool has_expansion, bool has_second, std::string message) : fonts(fonts), has_first(has_first), has_expansion(has_expansion), has_second(has_second), message(std::move(message))
{}

void GameChooser::handle_input(const vkte::EventHandler& event_handler, float)
{
	if (event_handler.was_key_pressed(vkte::Key::Escape)) is_closing = true;
}

bool GameChooser::draw_game(const char* title, const char* description, bool is_available, float width) const
{
	const float scale = Ui::get_scale();
	const float padding = 22.0f * scale;
	const ImVec2 position = ImGui::GetCursorScreenPos();
	const ImVec2 size(width, 128.0f * scale);
	ImGui::BeginDisabled(!is_available);
	const bool is_chosen = ImGui::InvisibleButton(title, size);
	const bool is_hovered = is_available && ImGui::IsItemHovered();
	ImGui::EndDisabled();
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const ImVec2 end(position.x + size.x, position.y + size.y);
	list->AddRectFilled(position, end, is_hovered ? IM_COL32(120, 87, 44, 255) : is_available ? IM_COL32(80, 59, 33, 255) : IM_COL32(45, 36, 25, 255), 10.0f * scale);
	list->AddRect(position, end, is_hovered ? IM_COL32(255, 220, 140, 255) : IM_COL32(120, 95, 60, 255), 10.0f * scale);
	const ImU32 title_color = is_available ? IM_COL32(255, 230, 170, 255) : IM_COL32(178, 165, 142, 255);
	const ImU32 text_color = is_available ? IM_COL32(248, 240, 222, 255) : IM_COL32(178, 165, 142, 255);
	ImGui::PushFont(fonts.get_title());
	const float title_height = ImGui::GetTextLineHeight();
	list->AddText(ImVec2(position.x + padding, position.y + padding), title_color, title);
	ImGui::PopFont();
	list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(position.x + padding, position.y + padding + title_height + 12.0f * scale), text_color, description, nullptr, size.x - 2.0f * padding);
	return is_chosen;
}

void GameChooser::draw_overlay()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 padding(40.0f * scale, 34.0f * scale);
	const ImVec2 size(std::min(1100.0f * scale, screen_size.x), std::min(690.0f * scale, screen_size.y));
	ImGui::SetNextWindowPos(ImVec2(screen_size.x / 2.0f, screen_size.y / 2.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(12.0f * scale, 16.0f * scale));
	ImGui::Begin("games", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(fonts.get_title());
	ImGui::TextUnformatted("Which game do you want to play?");
	ImGui::PopFont();
	ImGui::PushFont(fonts.get_text());
	const float width = size.x - 2.0f * padding.x;
	const char* const not_found = "Not found on this computer. Click here to choose its folder.";
	if (draw_game("Empire Earth", !has_first ? not_found : has_expansion ? "With The Art of Conquest" : "The original game, as The Art of Conquest isn't installed next to it", true, width)) result = Game::First;
	if (draw_game("Empire Earth II", has_second ? "In development: skirmishes on its maps, without its campaigns and civilizations yet" : not_found, true, width)) result = Game::Second;
	draw_game("Empire Earth III", "Not supported yet", false, width);
	if (!message.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 150, 120, 255));
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(message.c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	}
	const ImVec2 button(250.0f * scale, 60.0f * scale);
	ImGui::SetCursorPos(ImVec2(padding.x, size.y - button.y - padding.y));
	if (ImGui::Button("Quit", button)) is_closing = true;
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleVar(4);
}
} // namespace app
