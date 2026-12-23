#include "app/cheat_window.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <optional>

namespace app
{
namespace
{
constexpr uint32_t added_resources = 10000;

std::string to_lower(std::string text)
{
	std::ranges::transform(text, text.begin(), [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); });
	return text;
}
} // namespace

CheatWindow::CheatWindow(Ui& ui, const GameRules& rules) : ui(ui)
{
	for (const sim::Tech& tech : rules.rules.techs)
	{
		if (!tech.type || *tech.type >= ui.get_data().objects.size()) continue;
		// some have the same name in different epochs
		types.emplace_back(std::format("{} ({})", ui.get_data().get_name(ui.get_data().objects[*tech.type]), ui.get_data().get_epoch_name(tech.first_epoch)), *tech.type);
	}
	std::ranges::sort(types);
	const auto rest = std::ranges::unique(types);
	types.erase(rest.begin(), rest.end());
	if (!types.empty()) chosen_type = types[0].second;
}

std::optional<CheatWindow::Creation> CheatWindow::get_creation() const
{
	return is_open && is_creating ? std::optional(Creation{.type = chosen_type, .owner = owner}) : std::nullopt;
}

CheatWindow::Actions CheatWindow::draw(const sim::World& world, sim::PlayerId player, bool has_fog)
{
	Actions actions;
	if (!is_open) return actions;
	if (owner == 0 || owner >= world.get_players().size()) owner = player;
	const float scale = Ui::get_scale();
	const ImVec2 button(300.0f * scale, 0.0f);
	const auto give = [&](sim::Cheat cheat, uint32_t value = 0) { actions.commands.push_back(sim::CheatCommand{.player = player, .cheat = cheat, .target = owner, .value = value}); };
	ImGui::SetNextWindowPos(ImVec2(20.0f * scale, 60.0f * scale), ImGuiCond_Appearing);
	ImGui::SetNextWindowSize(ImVec2(340.0f * scale, 0.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 235));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(145, 105, 52, 255));
	ImGui::PushFont(ui.get_text_font());
	const std::string key = ui.get_keys().get_name(KeyAction::Cheats);
	if (ImGui::Begin((key.empty() ? "Cheats###cheats" : "Cheats (" + key + ")###cheats").c_str(), &is_open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse))
	{
		ImGui::TextUnformatted("For");
		ImGui::SameLine(60.0f * scale);
		ImGui::SetNextItemWidth(260.0f * scale);
		const auto get_player_name = [&](std::size_t i) { return i == player ? std::string("me") : std::format("player {}", i); };
		if (ImGui::BeginCombo("##owner", get_player_name(owner).c_str()))
		{
			for (std::size_t i = 1; i < world.get_players().size(); i++)
			{
				if (ImGui::Selectable(get_player_name(i).c_str(), i == owner)) owner = sim::PlayerId(i);
			}
			ImGui::EndCombo();
		}
		if (ImGui::Button("10000 of every resource", button)) give(sim::Cheat::Resources, added_resources);
		if (ImGui::Button("Next epoch", button)) give(sim::Cheat::NextEpoch);
		bool works_fast = world.get_players()[owner].works_fast;
		if (ImGui::Checkbox("Build and train at once", &works_fast)) give(sim::Cheat::FastWork, works_fast ? 1 : 0);
		if (ImGui::Button("Defeat", button)) give(sim::Cheat::Defeat);
		ImGui::Separator();
		ImGui::BeginDisabled(!has_fog);
		if (ImGui::Button("Reveal the map", button)) actions.reveals_map = true;
		ImGui::EndDisabled();
		ImGui::Separator();
		ImGui::TextUnformatted("Create a unit or building");
		std::array<char, 64> text{};
		std::ranges::copy(filter, text.begin());
		ImGui::SetNextItemWidth(button.x);
		if (ImGui::InputTextWithHint("##filter", "search", text.data(), text.size())) filter = text.data();
		if (ImGui::BeginListBox("##types", ImVec2(button.x, 220.0f * scale)))
		{
			const std::string wanted = to_lower(filter);
			for (const auto& [name, type] : types)
			{
				if (!to_lower(name).contains(wanted)) continue;
				ImGui::PushID(int(type));
				if (ImGui::Selectable(name.c_str(), is_creating && type == chosen_type))
				{
					chosen_type = type;
					is_creating = true;
				}
				ImGui::PopID();
			}
			ImGui::EndListBox();
		}
		if (is_creating) ImGui::TextWrapped("Click on the map to place it, right click to stop.");
	}
	ImGui::End();
	ImGui::PopFont();
	ImGui::PopStyleColor(3);
	return actions;
}
} // namespace app
