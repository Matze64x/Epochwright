#include "app/chat_box.hpp"

#include <chrono>

#include "app/map_assets.hpp"

namespace app
{
namespace
{
constexpr std::chrono::seconds shown_time(12);
constexpr std::size_t max_new_lines = 8;
} // namespace

void ChatBox::open()
{
	is_writing = true;
	wants_focus = true;
	text = {};
}

void ChatBox::draw_line(const NetGame::ChatLine& line, std::span<const uint32_t> colors)
{
	ImVec4 color(1.0f, 0.88f, 0.6f, 1.0f);
	if (line.player != 0 && line.player < colors.size())
	{
		// dark ones couldn't be read
		const glm::vec3 own = glm::mix(get_player_color(ui.get_data(), colors, line.player), glm::vec3(1.0f), 0.55f);
		color = ImVec4(own.x, own.y, own.z, 1.0f);
	}
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::TextWrapped("%s", line.text.c_str());
	ImGui::PopStyleColor();
}

bool ChatBox::draw_field(NetGame& game, float width)
{
	if (wants_focus) ImGui::SetKeyboardFocusHere();
	ImGui::SetNextItemWidth(width);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	const bool is_sent = ImGui::InputTextWithHint("##chat", "Write to everybody", text.data(), text.size(), ImGuiInputTextFlags_EnterReturnsTrue);
	ImGui::PopStyleColor();
	const bool is_left = !wants_focus && ImGui::IsItemDeactivated();
	wants_focus = false;
	if (is_sent)
	{
		game.send_chat(text.data());
		text = {};
	}
	return is_sent || is_left;
}

void ChatBox::draw(NetGame& game, std::span<const uint32_t> colors, ImVec2 size)
{
	const float field_height = ImGui::GetFrameHeightWithSpacing();
	ImGui::BeginChild("lines", ImVec2(size.x, size.y - field_height));
	for (const NetGame::ChatLine& line : game.get_chat()) draw_line(line, colors);
	if (shown_lines != game.get_chat().size()) ImGui::SetScrollHereY(1.0f);
	shown_lines = game.get_chat().size();
	ImGui::EndChild();
	// the next message can be written at once
	if (draw_field(game, size.x) && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) wants_focus = true;
}

void ChatBox::draw_in_game(NetGame& game, std::span<const uint32_t> colors, float bottom)
{
	const std::vector<NetGame::ChatLine>& lines = game.get_chat();
	std::size_t first = lines.size() - std::min(lines.size(), max_new_lines);
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	while (!is_writing && first < lines.size() && now - lines[first].time > shown_time) first++;
	if (first == lines.size() && !is_writing) return;
	const float scale = Ui::get_scale();
	ImGui::SetNextWindowPos(ImVec2(16.0f * scale, bottom), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
	ImGui::SetNextWindowSize(ImVec2(620.0f * scale, 0.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(20, 15, 10, is_writing ? 220 : 130));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_AlwaysAutoResize;
	// orders can be given through it
	if (!is_writing) flags |= ImGuiWindowFlags_NoInputs;
	ImGui::Begin("chat", nullptr, flags);
	ImGui::PushFont(ui.get_text_font());
	for (std::size_t i = first; i < lines.size(); i++) draw_line(lines[i], colors);
	if (is_writing && draw_field(game, ImGui::GetContentRegionAvail().x)) is_writing = false;
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
}
} // namespace app
