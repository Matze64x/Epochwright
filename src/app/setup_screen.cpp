#include "app/setup_screen.hpp"

#include <algorithm>
#include <expected>
#include <utility>

#include <SDL3/SDL.h>

#include "app/installation.hpp"

namespace app
{
SetupScreen::SetupScreen(const UiFonts& fonts, Game game, std::optional<std::filesystem::path> current, std::string message) : fonts(fonts), game(game), current(std::move(current)), installations(find_installations(game)), message(std::move(message))
{
	if (this->current) set_directory(this->current->string());
	else if (!installations.empty()) set_directory(installations[0].string());
}

void SetupScreen::handle_input(const vkte::EventHandler& event_handler, float)
{
	take_answer();
	if (event_handler.was_key_pressed(vkte::Key::Escape)) is_closing = true;
}

void SetupScreen::set_directory(const std::string& new_directory)
{
	directory.fill('\0');
	std::copy_n(new_directory.begin(), std::min(new_directory.size(), directory.size() - 1), directory.begin());
}

void SetupScreen::open_dialog()
{
	const auto take = [](void* user_data, const char* const* directories, int)
	{
		const std::unique_ptr<std::shared_ptr<DialogAnswer>> answer(static_cast<std::shared_ptr<DialogAnswer>*>(user_data));
		const std::scoped_lock lock((*answer)->mutex);
		if (!directories) (*answer)->error = SDL_GetError();
		// none if it was canceled
		else if (directories[0]) (*answer)->directory = directories[0];
	};
	SDL_ShowOpenFolderDialog(take, new std::shared_ptr<DialogAnswer>(answer), SDL_GetKeyboardFocus(), directory[0] == '\0' ? nullptr : directory.data(), false);
}

void SetupScreen::take_answer()
{
	std::optional<std::string> new_directory;
	{
		const std::scoped_lock lock(answer->mutex);
		new_directory = std::exchange(answer->directory, std::nullopt);
		if (answer->error) message = "The folder can't be chosen (" + *std::exchange(answer->error, std::nullopt) + "). Type it instead.";
	}
	if (!new_directory) return;
	set_directory(*new_directory);
	const std::expected<std::filesystem::path, std::string> found = find_game_in(*new_directory, game);
	message = found ? "" : found.error();
}

void SetupScreen::accept()
{
	const std::expected<std::filesystem::path, std::string> found = find_game_in(directory.data(), game);
	if (found) result = *found;
	else message = found.error();
}

void SetupScreen::draw_overlay()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 size(std::min(1100.0f * scale, screen_size.x), std::min(720.0f * scale, screen_size.y));
	ImGui::SetNextWindowPos(ImVec2(screen_size.x / 2.0f, screen_size.y / 2.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(40.0f * scale, 34.0f * scale));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(16.0f * scale, 12.0f * scale));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(12.0f * scale, 16.0f * scale));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(32, 25, 17, 255));
	ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(145, 105, 52, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(90, 65, 32, 255));
	ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(120, 85, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(90, 65, 32, 255));
	ImGui::Begin("setup", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(fonts.get_title());
	ImGui::TextUnformatted(game == Game::First ? "Where is Empire Earth?" : game == Game::Second ? "Where is Empire Earth II?" : "Where is Empire Earth III?");
	ImGui::PopFont();
	ImGui::PushFont(fonts.get_text());
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextUnformatted("This program uses the files of your own copy of the game, and doesn't change them. Choose the folder in which the game is installed.");
	ImGui::PopTextWrapPos();

	const ImVec2 browse_size(190.0f * scale, 0.0f);
	ImGui::SetNextItemWidth(size.x - 80.0f * scale - browse_size.x - 12.0f * scale);
	const bool is_entered = ImGui::InputText("##directory", directory.data(), directory.size(), ImGuiInputTextFlags_EnterReturnsTrue);
	ImGui::SameLine();
	if (ImGui::Button("Browse...", browse_size)) open_dialog();

	if (!message.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 150, 120, 255));
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(message.c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	}
	ImGui::TextUnformatted(installations.empty() ? "It wasn't found in the usual places." : "Found on this computer:");
	for (const std::filesystem::path& installation : installations)
	{
		const std::string text = installation.string();
		if (!ImGui::Selectable(text.c_str(), text == directory.data())) continue;
		set_directory(text);
		message.clear();
	}

	const ImVec2 button(250.0f * scale, 60.0f * scale);
	ImGui::SetCursorPos(ImVec2(40.0f * scale, size.y - button.y - 34.0f * scale));
	if (ImGui::Button("Back", button)) is_closing = true;
	ImGui::SameLine(size.x - button.x - 40.0f * scale);
	ImGui::BeginDisabled(directory[0] == '\0');
	if (ImGui::Button("Continue", button) || (is_entered && directory[0] != '\0')) accept();
	ImGui::EndDisabled();
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleColor(8);
	ImGui::PopStyleVar(5);
}
} // namespace app
