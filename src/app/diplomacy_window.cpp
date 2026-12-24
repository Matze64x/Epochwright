#include "app/diplomacy_window.hpp"

#include <algorithm>

#include <imgui.h>

#include "app/map_assets.hpp"

namespace app
{
void DiplomacyWindow::draw(const State& state, std::vector<sim::Command>& commands)
{
	if (!is_open) return;
	constexpr uint32_t amount = 100;
	constexpr uint32_t large_amount = 500;
	const sim::World& world = state.world;
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const uint32_t given = ImGui::GetIO().KeyShift ? large_amount : amount;
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 235));
	ImGui::PushFont(ui.get_text_font());
	const std::string key = ui.get_keys().get_name(KeyAction::Diplomacy);
	if (ImGui::Begin((key.empty() ? "Players###players" : "Players (" + key + ")###players").c_str(), &is_open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize))
	{
		const float icon_size = 34.0f * scale;
		bool gives_to_anyone = false;
		if (ImGui::BeginTable("players", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX))
		{
			for (std::size_t i = 1; i < world.get_players().size(); i++)
			{
				const sim::PlayerId other = sim::PlayerId(i);
				const bool has_anything = std::ranges::any_of(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == other && world.get_type(entity).hit_points > 0; });
				// missions have more players than take part
				if (!has_anything && state.is_mission) continue;
				ImGui::PushID(int(i));
				ImGui::TableNextRow(ImGuiTableRowFlags_None, icon_size + 16.0f * scale);
				ImGui::TableNextColumn();
				const glm::vec3 color = get_player_color(ui.get_data(), state.colors, other);
				ImGui::ColorButton("color", ImVec4(color.x, color.y, color.z, 1.0f), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(icon_size, icon_size));
				ImGui::TableNextColumn();
				ImGui::AlignTextToFramePadding();
				const std::string civilization = i < state.civilizations.size() && state.civilizations[i] ? "  (" + state.rules.civilizations[*state.civilizations[i]].name + ")" : "";
				ImGui::TextUnformatted((state.names[i] + civilization + "   ").c_str());
				for (std::size_t crown = 0; crown < state.rules.crowns.size() && crown < world.get_crowns().size(); crown++)
				{
					const std::optional<UiImage> icon = world.get_crowns()[crown].holder == other ? ui.find_image(state.rules.crowns[crown].icon) : std::nullopt;
					if (!icon) continue;
					ImGui::SameLine();
					ImGui::Image(icon->texture, ImVec2(icon_size, icon_size), icon->first, icon->second);
					if (ImGui::IsItemHovered()) ImGui::SetTooltip("The %s\n%s", state.rules.crowns[crown].name.c_str(), state.rules.crowns[crown].description.c_str());
				}
				ImGui::TableNextColumn();
				ImGui::AlignTextToFramePadding();
				const bool attacks = world.are_enemies(other, state.player);
				const bool is_attacked = world.are_enemies(state.player, other);
				if (other == state.player) ImGui::TextUnformatted("you");
				else if (!has_anything) ImGui::TextDisabled("defeated");
				else ImGui::TextColored(attacks ? ImVec4(1.0f, 0.5f, 0.4f, 1.0f) : is_attacked ? ImVec4(1.0f, 0.85f, 0.5f, 1.0f) : ImVec4(0.6f, 1.0f, 0.6f, 1.0f), "%s", attacks ? "enemy" : is_attacked ? "neutral" : "ally");
				ImGui::TableNextColumn();
				if (state.can_give && other != state.player && has_anything && (state.is_mission || (!attacks && !is_attacked)))
				{
					gives_to_anyone = true;
					for (std::size_t resource = 0; resource < sim::resource_count; resource++)
					{
						if (!world.get_rules().is_needed(resource, world.get_players()[other].epoch)) continue;
						if (resource > 0) ImGui::SameLine();
						ImGui::PushID(int(resource));
						ImGui::BeginDisabled(world.get_players()[state.player].resources[resource] < given);
						const std::optional<UiImage> icon = ui.find_resource_icon(resource);
						const bool is_pressed = icon ? ImGui::ImageButton("give", icon->texture, ImVec2(icon_size * 1.5f, icon_size), icon->first, icon->second) : ImGui::Button("give");
						ImGui::EndDisabled();
						if (is_pressed) commands.push_back(sim::TributeCommand{.player = state.player, .receiver = other, .resource = uint32_t(resource), .amount = given});
						ImGui::PopID();
					}
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (gives_to_anyone) ImGui::TextDisabled("A click on a resource gives %u of it, with Shift %u.", amount, large_amount);
	}
	ImGui::End();
	ImGui::PopFont();
	ImGui::PopStyleColor();
}
} // namespace app
