#include "app/mission_screen.hpp"

#include <algorithm>
#include <cfloat>
#include <string_view>

#include <imgui.h>

namespace app
{
namespace
{
constexpr std::size_t max_message_count = 5;
constexpr ImU32 text_color = IM_COL32(248, 240, 222, 255);
constexpr ImU32 title_color = IM_COL32(255, 224, 150, 255);
} // namespace

MissionScreen::~MissionScreen()
{
	sound_player.stop_voice();
}

std::string MissionScreen::trim(std::string_view text)
{
	const std::size_t first = text.find_first_not_of(" \t\r\n");
	if (first == std::string_view::npos) return {};
	return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

float MissionScreen::get_reading_seconds(const std::string& text)
{
	constexpr float letters_per_second = 15.0f;
	return std::clamp(float(text.size()) / letters_per_second, 3.0f, 20.0f);
}

void MissionScreen::add_message(std::string text, float seconds)
{
	if (messages.size() >= max_message_count) messages.erase(messages.begin());
	messages.push_back({std::move(text), seconds});
}

void MissionScreen::let_pass(float seconds)
{
	for (Message& message : messages) message.seconds_left -= seconds;
	std::erase_if(messages, [](const Message& message) { return message.seconds_left <= 0.0f; });
	for (Flare& flare : flares) flare.seconds_left -= seconds;
	std::erase_if(flares, [](const Flare& flare) { return flare.seconds_left <= 0.0f; });
}

// what is said now
void MissionScreen::draw_line(const std::string& speaker, const std::string& text, float top) const
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	ImFont* const font = ui.get_text_font();
	const float font_size = ImGui::GetFontSize() * (cinematic ? 1.15f : 1.0f);
	const float padding = 18.0f * scale;
	const float width = std::min((cinematic ? 1200.0f : 860.0f) * scale, screen.x - 4.0f * padding);
	const ImVec2 text_size = font->CalcTextSizeA(font_size, FLT_MAX, width, text.c_str());
	const float title_height = speaker.empty() ? 0.0f : font_size + 6.0f * scale;
	const float height = title_height + text_size.y;
	const float x = (screen.x - width) / 2.0f;
	const float y = cinematic ? screen.y - height - 28.0f * scale : top + padding + 8.0f * scale;
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	list->AddRectFilled(ImVec2(x - padding, y - padding * 0.7f), ImVec2(x + width + padding, y + height + padding * 0.7f), IM_COL32(20, 14, 8, cinematic ? 150 : 225), 8.0f * scale);
	if (!speaker.empty()) list->AddText(font, font_size, ImVec2(x, y), title_color, speaker.c_str());
	list->AddText(font, font_size, ImVec2(x, y + title_height), text_color, text.c_str(), nullptr, width);
}

// what a cinematic looks like
void MissionScreen::draw_frame() const
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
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
}

void MissionScreen::draw_messages(float top) const
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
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
}

bool MissionScreen::begin_objectives(float top)
{
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	ImGui::SetNextWindowPos(ImVec2(12.0f * scale, top + 12.0f * scale));
	const float width = 400.0f * scale;
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, screen.y * 0.45f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(24, 17, 10, 205));
	ImGui::Begin("objectives", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
	const std::string key = ui.get_keys().get_name(KeyAction::Objectives);
	const std::string title = std::string("Objectives") + (key.empty() ? "" : " (" + key + ")");
	if (ImGui::Selectable(title.c_str(), are_objectives_shown)) toggle_objectives();
	if (are_objectives_shown) has_new_objective = false;
	else if (has_new_objective) ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "There is a new one");
	return are_objectives_shown;
}

void MissionScreen::end_objectives()
{
	ImGui::End();
	ImGui::PopStyleColor();
}

bool MissionScreen::draw_text(const char* title, const std::string& text) const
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
	return is_open;
}

} // namespace app
