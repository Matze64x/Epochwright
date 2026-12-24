#include "app/start_menu.hpp"

#include <algorithm>
#include <utility>

#include "app/product.hpp"

namespace app
{
namespace
{
constexpr float card_height = 132.0f;
constexpr float card_padding = 22.0f;
constexpr ImU32 title_color = IM_COL32(255, 230, 170, 255);
constexpr ImU32 text_color = IM_COL32(248, 240, 222, 255);
constexpr ImU32 disabled_color = IM_COL32(178, 165, 142, 255);

void draw_card(ImVec2 position, ImVec2 end, bool is_available, bool is_hovered)
{
	const float rounding = 10.0f * Ui::get_scale();
	ImDrawList* const list = ImGui::GetWindowDrawList();
	list->AddRectFilled(position, end, is_hovered ? IM_COL32(120, 87, 44, 255) : is_available ? IM_COL32(80, 59, 33, 255) : IM_COL32(45, 36, 25, 255), rounding);
	list->AddRect(position, end, is_hovered ? IM_COL32(255, 220, 140, 255) : IM_COL32(120, 95, 60, 255), rounding);
}
} // namespace

StartMenu::StartMenu(const UiFonts& fonts, OptionsWindow& options, Updates* updates, Installations installations, std::string message) : fonts(fonts), options(options), updates(updates), installations(std::move(installations)), message(std::move(message))
{}

void StartMenu::handle_input(const vkte::EventHandler& event_handler, float)
{
	if (event_handler.was_key_pressed(vkte::Key::Escape) && options.is_open()) options.go_back();
}

void StartMenu::draw_game(Game game, const char* title, const char* description, const std::optional<std::filesystem::path>& directory, float width)
{
	const float scale = Ui::get_scale();
	const float padding = card_padding * scale;
	const ImVec2 position = ImGui::GetCursorScreenPos();
	const ImVec2 size(width, card_height * scale);
	const ImVec2 end(position.x + size.x, position.y + size.y);
	const ImVec2 next = ImGui::GetCursorPos();
	const ImVec2 button(190.0f * scale, 50.0f * scale);
	ImGui::PushID(title);
	// the button is on top of it
	ImGui::SetNextItemAllowOverlap();
	if (ImGui::InvisibleButton("play", size)) result = Choice{.game = game, .changes_folder = !directory};
	const bool is_hovered = ImGui::IsItemHovered();
	draw_card(position, end, true, is_hovered);
	ImDrawList* const list = ImGui::GetWindowDrawList();
	ImGui::PushFont(fonts.get_title());
	const float title_height = ImGui::GetTextLineHeight();
	list->AddText(ImVec2(position.x + padding, position.y + padding * 0.7f), title_color, title);
	ImGui::PopFont();
	const float line_height = ImGui::GetTextLineHeight();
	const float text_y = position.y + padding * 0.7f + title_height + 8.0f * scale;
	const float text_end = end.x - 2.0f * padding - button.x;
	const std::string place = directory ? directory->string() : "Click here to choose its folder.";
	list->PushClipRect(position, ImVec2(text_end, end.y), true);
	list->AddText(ImVec2(position.x + padding, text_y), text_color, directory ? description : "Not found on this computer");
	list->AddText(ImVec2(position.x + padding, text_y + line_height + 4.0f * scale), disabled_color, place.c_str());
	list->PopClipRect();
	if (directory)
	{
		ImGui::SetCursorScreenPos(ImVec2(end.x - padding - button.x, position.y + (size.y - button.y) / 2.0f));
		if (ImGui::Button("Change folder", button)) result = Choice{.game = game, .changes_folder = true};
	}
	ImGui::PopID();
	ImGui::SetCursorPos(ImVec2(next.x, next.y + size.y + ImGui::GetStyle().ItemSpacing.y));
}

void StartMenu::draw_later_game(const char* title, float width) const
{
	const float scale = Ui::get_scale();
	const float padding = card_padding * scale;
	const ImVec2 position = ImGui::GetCursorScreenPos();
	const ImVec2 size(width, 104.0f * scale);
	draw_card(position, ImVec2(position.x + size.x, position.y + size.y), false, false);
	ImDrawList* const list = ImGui::GetWindowDrawList();
	ImGui::PushFont(fonts.get_title());
	const float title_height = ImGui::GetTextLineHeight();
	list->AddText(ImVec2(position.x + padding, position.y + padding * 0.7f), disabled_color, title);
	ImGui::PopFont();
	list->AddText(ImVec2(position.x + padding, position.y + padding * 0.7f + title_height + 8.0f * scale), disabled_color, "Not supported yet");
	ImGui::Dummy(size);
}

void StartMenu::draw_updates()
{
	const float scale = Ui::get_scale();
	const Updates::Status status = updates->get_status();
	bool is_automatic = updates->is_automatic();
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f * scale, 6.0f * scale));
	if (ImGui::Checkbox("Update automatically", &is_automatic)) updates->set_automatic(is_automatic);
	if (!status.text.empty())
	{
		ImGui::SameLine(0.0f, 20.0f * scale);
		ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", status.text.c_str());
	}
	if (status.can_install)
	{
		ImGui::SameLine(0.0f, 20.0f * scale);
		if (ImGui::Button("Restart now"))
		{
			updates->install_and_restart();
			is_closing = true;
		}
	}
	ImGui::PopStyleVar();
}

void StartMenu::draw_overlay()
{
	if (options.is_open())
	{
		options.draw();
		return;
	}
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 padding(40.0f * scale, 34.0f * scale);
	const ImVec2 size(std::min(1100.0f * scale, screen_size.x), std::min(790.0f * scale, screen_size.y));
	ImGui::SetNextWindowPos(ImVec2(screen_size.x / 2.0f, screen_size.y / 2.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(12.0f * scale, 14.0f * scale));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(32, 25, 17, 255));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(145, 105, 52, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(90, 65, 32, 255));
	ImGui::Begin("start", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(fonts.get_title());
	ImGui::TextUnformatted(product_name);
	const float title_height = ImGui::GetTextLineHeight();
	ImGui::PopFont();
	ImGui::PushFont(fonts.get_text());
	const std::string version = std::string("Version ") + product_version;
	ImGui::SameLine(size.x - padding.x - ImGui::CalcTextSize(version.c_str()).x);
	ImGui::SetCursorPosY(ImGui::GetCursorPosY() + title_height - ImGui::GetTextLineHeight());
	ImGui::TextDisabled("%s", version.c_str());
	const float width = size.x - 2.0f * padding.x;
	draw_game(Game::First, "Empire Earth", installations.has_expansion ? "With The Art of Conquest" : "The original game, as The Art of Conquest isn't installed next to it", installations.first, width);
	draw_game(Game::Second, "Empire Earth II", "In development: skirmishes on its maps, without its campaigns and roads yet", installations.second, width);
	draw_later_game("Empire Earth III", width);
	if (updates) draw_updates();
	if (!message.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 150, 120, 255));
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(message.c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	}
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	const float y = size.y - button.y - padding.y;
	ImGui::PushFont(fonts.get_title());
	ImGui::SetCursorPos(ImVec2(padding.x, y));
	if (Ui::draw_framed_button("Options", button, true, std::nullopt)) options.open();
	ImGui::SetCursorPos(ImVec2(size.x - button.x - padding.x, y));
	if (Ui::draw_framed_button("Quit", button, true, std::nullopt)) is_closing = true;
	ImGui::PopFont();
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleColor(5);
	ImGui::PopStyleVar(4);
}
} // namespace app
