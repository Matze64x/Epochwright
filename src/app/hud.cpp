#include "app/hud.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <format>
#include <map>
#include <ranges>
#include <span>
#include <utility>
#include <string_view>

#include "app/map_assets.hpp"
#include "app/second_game.hpp"
#include "app/unit_stats.hpp"
#include "formats/sst.hpp"

namespace app
{
namespace
{
float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

// what the game's authors used where an icon was missing
constexpr std::string_view placeholder_icon = "smileyface";
constexpr ImU32 text_color = IM_COL32(245, 235, 210, 255);
constexpr ImU32 dim_text_color = IM_COL32(230, 220, 195, 255);
constexpr ImU32 disabled_text_color = IM_COL32(190, 178, 155, 255);

constexpr float improvement_icon_size = 66.0f;
constexpr float stance_icon_size = 50.0f;
constexpr ImU32 bonus_color = IM_COL32(130, 225, 110, 255);
constexpr ImU32 missing_color = IM_COL32(255, 95, 75, 255);

// where the pictures of the stats are in "unit improvements", as left, top, width and height
struct PictureArea
{
	int page;
	float x;
	float y;
	float width;
	float height;
};
constexpr std::array<PictureArea, std::size_t(sim::Stat::Training)> stat_areas{{
	{1, 2.0f, 1.0f, 78.0f, 62.0f}, {2, 3.0f, 87.0f, 50.0f, 48.0f}, {1, 82.0f, 3.0f, 76.0f, 56.0f}, {1, 166.0f, 2.0f, 70.0f, 58.0f},
	{1, 14.0f, 80.0f, 52.0f, 60.0f}, {1, 90.0f, 80.0f, 62.0f, 62.0f}, {1, 162.0f, 79.0f, 78.0f, 62.0f}, {1, 16.0f, 159.0f, 54.0f, 64.0f}, {1, 97.0f, 160.0f, 48.0f, 64.0f}, {1, 160.0f, 166.0f, 80.0f, 52.0f}
}};
constexpr PictureArea vehicle_speed_area{2, 2.0f, 143.0f, 58.0f, 62.0f};

uint32_t get_epoch(const Hud::State& state, const sim::Entity& entity)
{
	return state.world.get_players()[entity.player].epoch;
}

ImU32 to_color(glm::vec3 color)
{
	return ImGui::ColorConvertFloat4ToU32(ImVec4(color.r, color.g, color.b, 1.0f));
}

glm::vec2 to_vec2(sim::Vec2 value)
{
	constexpr double unit = double(int64_t(1) << sim::Fixed::fraction_bits);
	return {float(double(value.x.get_raw()) / unit), float(double(value.y.get_raw()) / unit)};
}

void begin_window(const char* name, ImVec2 position, ImVec2 size)
{
	ImGui::SetNextWindowPos(position);
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
	ImGui::PopStyleVar();
}

void draw_bar(ImDrawList* list, ImVec2 position, ImVec2 size, float part, ImU32 color)
{
	list->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y), IM_COL32(20, 20, 20, 230));
	list->AddRectFilled(ImVec2(position.x + 1.0f, position.y + 1.0f), ImVec2(position.x + 1.0f + (size.x - 2.0f) * std::clamp(part, 0.0f, 1.0f), position.y + size.y - 1.0f), color);
}

// The colors of the ground and the water, with a pixel per cell.
formats::PixelImage make_map_image(const formats::TerrainMap& map, std::span<const glm::vec3> ground_colors)
{
	formats::PixelImage image{.width = map.size, .height = map.size, .has_alpha = false, .pixels = {}};
	image.pixels.reserve(std::size_t(map.size) * map.size * 4);
	const bool is_space = is_in_space(map);
	for (uint32_t y = 0; y < map.size; y++)
	{
		for (uint32_t x = 0; x < map.size; x++)
		{
			const float height = (map.get_corner_height(x, y) + map.get_corner_height(x + 1, y + 1)) / 2.0f;
			glm::vec3 color(0.36f, 0.45f, 0.22f);
			if (!ground_colors.empty()) color = map.get_terrain_index(x, y) < ground_colors.size() ? ground_colors[map.get_terrain_index(x, y)] : glm::vec3(0.0f);
			else switch (map.get_terrain_index(x, y))
			{
			// the ones that differ most from grass, by their index in dbterrain
			case 18: case 65: case 67: color = glm::vec3(0.6f, 0.6f, 0.58f); break;
			case 19: case 31: case 39: case 57: color = glm::vec3(0.66f, 0.58f, 0.42f); break;
			case 52: color = glm::vec3(0.52f, 0.38f, 0.24f); break;
			case 56: color = glm::vec3(0.27f, 0.31f, 0.16f); break;
			case 70: color = glm::vec3(0.7f, 0.66f, 0.56f); break;
			// planets
			case 80: case 81: case 90: color = glm::vec3(0.75f, 0.74f, 0.74f); break;
			case 83: color = glm::vec3(0.68f, 0.58f, 0.38f); break;
			case 82: case 84: case 91: color = glm::vec3(0.56f, 0.33f, 0.27f); break;
			case 85: case 86: case 87: case 88: case 89: color = glm::vec3(0.45f, 0.25f, 0.2f); break;
			default: break;
			}
			// lit from the west, so that hills can be seen
			const float slope = map.get_corner_height(x, y + 1) - map.get_corner_height(x + 1, y);
			color *= std::clamp(1.0f - slope * 0.25f, 0.6f, 1.4f);
			if (is_space && (height < 0.0f || map.get_terrain_index(x, y) == space_terrain)) color = glm::vec3(0.04f, 0.05f, 0.09f);
			else if (height < 0.0f) color = glm::mix(glm::vec3(0.32f, 0.5f, 0.62f), glm::vec3(0.12f, 0.27f, 0.45f), std::min(-height / 2.0f, 1.0f));
			for (int i = 0; i < 3; i++) image.pixels.push_back(std::byte(std::lround(std::clamp(color[i], 0.0f, 1.0f) * 255.0f)));
			image.pixels.push_back(std::byte(255));
		}
	}
	return image;
}
} // namespace

std::string describe_costs(const sim::Resources& costs)
{
	std::string text;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		if (costs[i] > 0) text += std::format("{}{} {}", text.empty() ? "" : ", ", costs[i], resource_names[i]);
	}
	return text;
}

std::string describe_missing(const sim::Resources& available, const sim::Resources& costs)
{
	std::string text;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		if (costs[i] > available[i]) text += std::format("{}{} more {}", text.empty() ? "" : ", ", costs[i] - available[i], resource_names[i]);
	}
	return "You need " + text;
}

Hud::Hud(Ui& ui, const GameRules& rules, const formats::TerrainMap& map, std::span<const glm::vec3> ground_colors, render::Renderer& renderer) :
	ui(ui), rules(rules), map_extent(map.width, map.height), map_size(map.size), is_map_upright(map.is_upright), map_image{.texture = renderer.add_ui_texture(make_map_image(map, ground_colors))}
{}

Hud::Actions Hud::draw(const State& state)
{
	Actions actions;
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const float height = 230.0f * scale;
	top = screen.y - height;
	ImGui::PushFont(ui.get_text_font());
	draw_resources(state, actions);
	draw_groups(state, actions);
	draw_wonders(state);

	begin_window("hud", ImVec2(0.0f, top), ImVec2(screen.x, height));
	ui.draw_panel(ImGui::GetWindowDrawList(), ImVec2(0.0f, top), screen);
	const float margin = 14.0f * scale;
	const float inner_height = height - 2.0f * margin;
	const float map_width = std::min(inner_height * map_extent.x / map_extent.y, inner_height * 1.6f);
	const float command_width = 560.0f * scale;
	draw_map(state, ImVec2(margin, top + margin), ImVec2(map_width, inner_height), actions);
	const float selection_x = map_width + 3.0f * margin;
	draw_selection(state, ImVec2(selection_x, top + margin + 6.0f * scale), ImVec2(screen.x - command_width - selection_x - margin, inner_height), actions);
	draw_commands(state, ImVec2(screen.x - command_width + margin / 2.0f, top + margin + 6.0f * scale), ImVec2(command_width - 2.0f * margin, inner_height), actions);
	ImGui::End();
	draw_production(state, actions);
	ImGui::PopFont();
	return actions;
}

void Hud::draw_resources(const State& state, Actions& actions)
{
	const float scale = Ui::get_scale();
	const sim::Player& player = state.world.get_players()[state.player];
	const float height = 40.0f * scale;
	const float width = ImGui::GetIO().DisplaySize.x;
	begin_window("resources", ImVec2(0.0f, 0.0f), ImVec2(width, height));
	ImDrawList* const list = ImGui::GetWindowDrawList();
	ui.draw_panel(list, ImVec2(0.0f, 0.0f), ImVec2(width, height));
	const float text_y = (height - ImGui::GetTextLineHeight()) / 2.0f + 2.0f * scale;
	float x = 16.0f * scale;
	const uint64_t seconds = state.world.get_tick_count() / uint64_t(sim::ticks_per_second);
	const std::optional<uint32_t> civilization = state.player < state.civilizations.size() ? state.civilizations[state.player] : std::nullopt;
	const std::string game_text = std::format("{}{}   {}:{:02}{}", civilization ? rules.civilizations[*civilization].name + "   " : "", ui.get_data().get_epoch_name(player.epoch), seconds / 60, seconds % 60, state.is_paused ? "   paused" : state.speed > 1 ? std::format("   {}x", state.speed) : "");
	const float game_text_width = ImGui::CalcTextSize(game_text.c_str()).x;
	// they move closer together if there are too many for the screen
	const char* const players_label = "Players";
	const float idle_width = 122.0f * scale;
	const int item_count = 1 + int(std::ranges::count_if(std::views::iota(std::size_t(0), sim::resource_count), [&](std::size_t resource) { return state.world.get_rules().is_needed(resource, player.epoch); }));
	const float room = width - x - idle_width - ImGui::CalcTextSize(players_label).x - 24.0f * scale - game_text_width - 48.0f * scale;
	const float item_width = std::clamp(room / float(item_count), 116.0f * scale, 158.0f * scale);
	const std::array<uint32_t, sim::resource_count> gatherers = state.world.count_gatherers(state.player);
	for (std::size_t i = 0; i <= sim::resource_count; i++)
	{
		// the last one is the population
		if (i < sim::resource_count && !state.world.get_rules().is_needed(i, player.epoch)) continue;
		if (const std::optional<UiImage> icon = ui.find_resource_icon(i)) list->AddImage(icon->texture, ImVec2(x, 5.0f * scale), ImVec2(x + 48.0f * scale, height - 4.0f * scale), icon->first, icon->second);
		const std::string text = i < sim::resource_count ? std::format("{}", player.resources[i]) : std::format("{} / {}", player.population, state.world.get_max_population(state.player));
		const ImVec2 corner(x + 52.0f * scale, 8.0f * scale);
		const ImVec2 end(x + item_width - 6.0f * scale, height - 6.0f * scale);
		list->AddRectFilled(corner, end, IM_COL32(18, 14, 10, 225), 4.0f);
		list->AddText(ImVec2(x + 60.0f * scale, text_y), text_color, text.c_str());
		if (i < sim::resource_count)
		{
			// how many work on it
			const std::string count = std::format("{}", gatherers[i]);
			const ImVec2 count_size = ImGui::CalcTextSize(count.c_str());
			const float count_x = end.x - 6.0f * scale - count_size.x;
			if (count_x > x + 66.0f * scale + ImGui::CalcTextSize(text.c_str()).x)
			{
				list->AddRectFilled(ImVec2(count_x - 6.0f * scale, corner.y), end, IM_COL32(92, 64, 26, 255), 4.0f);
				list->AddText(ImVec2(count_x, text_y), gatherers[i] > 0 ? bonus_color : dim_text_color, count.c_str());
			}
			ImGui::SetCursorScreenPos(ImVec2(x, 0.0f));
			ImGui::PushID(int(i));
			constexpr uint32_t many = 5;
			if (ImGui::InvisibleButton("resource", ImVec2(end.x - x, height))) actions.wanted_resource.emplace(sim::Resource(i), ui.get_keys().is_down(KeyAction::Add) ? many : 1);
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("%u %s\n%u %s on it\nClick to send another one (%s: %u), idle ones first", player.resources[i], resource_names[i], gatherers[i], gatherers[i] == 1 ? "citizen works" : "citizens work", ui.get_keys().get_name(KeyAction::Add).c_str(), many);
			ImGui::PopID();
		}
		x += item_width;
	}
	const std::span<const sim::Entity> entities = state.world.get_entities();
	const auto idle_count = std::ranges::count_if(entities, [&](const sim::Entity& entity) { return entity.is_on_map() && entity.player == state.player && entity.order == sim::Order::Idle && state.world.get_type(entity).is_worker; });
	if (idle_count > 0)
	{
		const std::string text = std::format("{} idle", idle_count);
		const ImVec2 size(110.0f * scale, height - 14.0f * scale);
		ImGui::SetCursorScreenPos(ImVec2(x, 8.0f * scale));
		if (ImGui::InvisibleButton("idle", size)) actions.wants_idle_worker = true;
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select an idle citizen%s", describe_key(KeyAction::IdleCitizen).c_str());
		list->AddRectFilled(ImVec2(x, 8.0f * scale), ImVec2(x + size.x, 8.0f * scale + size.y), ImGui::IsItemHovered() ? IM_COL32(140, 88, 22, 255) : IM_COL32(115, 68, 14, 245), 4.0f);
		list->AddText(ImVec2(x + 12.0f * scale, text_y), text_color, text.c_str());
	}
	if (state.world.get_players().size() > 2)
	{
		x += idle_width;
		const char* const label = players_label;
		const ImVec2 size(ImGui::CalcTextSize(label).x + 24.0f * scale, height - 14.0f * scale);
		ImGui::SetCursorScreenPos(ImVec2(x, 8.0f * scale));
		if (ImGui::InvisibleButton("players", size)) actions.wants_diplomacy = true;
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Who plays, and giving resources to allies%s", describe_key(KeyAction::Diplomacy).c_str());
		list->AddRectFilled(ImVec2(x, 8.0f * scale), ImVec2(x + size.x, 8.0f * scale + size.y), ImGui::IsItemHovered() ? IM_COL32(140, 88, 22, 255) : IM_COL32(70, 48, 22, 245), 4.0f);
		list->AddText(ImVec2(x + 12.0f * scale, text_y), text_color, label);
		x += size.x + 8.0f * scale;
	}
	// the own ones
	for (std::size_t i = 0; i < rules.crowns.size() && i < state.world.get_crowns().size(); i++)
	{
		const GameRules::Crown& crown = rules.crowns[i];
		const float crown_size = height - 8.0f * scale;
		if (state.world.get_crowns()[i].holder != state.player || x + crown_size > width - game_text_width - 40.0f * scale) continue;
		const std::optional<UiImage> icon = ui.find_image(crown.icon);
		if (!icon) continue;
		list->AddImage(icon->texture, ImVec2(x, 4.0f * scale), ImVec2(x + crown_size, 4.0f * scale + crown_size), icon->first, icon->second);
		if (ImGui::IsMouseHoveringRect(ImVec2(x, 0.0f), ImVec2(x + crown_size, height))) ImGui::SetTooltip("You have the %s\n%s\nSomebody else gets it by doing all research of its kind in a newer epoch first", crown.name.c_str(), crown.description.c_str());
		x += crown_size + 4.0f * scale;
	}
	list->AddRectFilled(ImVec2(width - game_text_width - 36.0f * scale, 8.0f * scale), ImVec2(width - 12.0f * scale, height - 6.0f * scale), IM_COL32(18, 14, 10, 225), 4.0f);
	list->AddText(ImVec2(width - game_text_width - 24.0f * scale, text_y), text_color, game_text.c_str());
	if (civilization && ImGui::IsMouseHoveringRect(ImVec2(width - game_text_width - 36.0f * scale, 0.0f), ImVec2(width, height))) draw_civilizations(state);
	ImGui::End();
}

// what the player's own one is good at, and which ones the others have
void Hud::draw_civilizations(const State& state) const
{
	std::string text;
	for (const std::string& description : rules.civilizations[*state.civilizations[state.player]].descriptions) text += description + '\n';
	for (std::size_t i = 1; i < state.civilizations.size(); i++)
	{
		if (i != state.player && state.civilizations[i]) text += std::format("\nPlayer {}: {}", i, rules.civilizations[*state.civilizations[i]].name);
	}
	ImGui::BeginTooltip();
	ImGui::PushTextWrapPos(620.0f * Ui::get_scale());
	ImGui::TextUnformatted(text.c_str());
	ImGui::PopTextWrapPos();
	ImGui::EndTooltip();
}

void Hud::draw_groups(const State& state, Actions& actions)
{
	const float scale = Ui::get_scale();
	const float icon = 40.0f * scale;
	const float gap = 6.0f * scale;
	const auto is_shown = [](const std::vector<sim::EntityId>& group) { return !group.empty(); };
	const std::ptrdiff_t count = std::ranges::count_if(state.groups, is_shown);
	if (count == 0) return;
	const float width = icon + 46.0f * scale;
	// missions have their objectives in the corner
	const ImVec2 start((state.names ? 430.0f : 16.0f) * scale, 48.0f * scale);
	begin_window("groups", start, ImVec2(float(count) * (width + gap), icon + 4.0f * scale));
	ImDrawList* const list = ImGui::GetWindowDrawList();
	float x = start.x;
	// in the order of the keys
	for (std::size_t j = 0; j < state.groups.size(); j++)
	{
		const std::size_t i = (j + 1) % state.groups.size();
		const std::vector<sim::EntityId>& group = state.groups[i];
		if (!is_shown(group)) continue;
		std::map<uint32_t, std::size_t> types;
		uint64_t hit_points = 0;
		uint64_t max_hit_points = 0;
		for (const sim::EntityId id : group)
		{
			const sim::Entity& entity = state.world.get_entities()[id];
			types[entity.type]++;
			hit_points += entity.hit_points;
			max_hit_points += state.world.get_type(entity).hit_points;
		}
		const uint32_t type = std::ranges::max_element(types, {}, [](const auto& entry) { return entry.second; })->first;
		const bool is_selected = std::ranges::is_permutation(group, state.selection);
		const ImVec2 corner(x, start.y);
		const ImVec2 end(x + width, start.y + icon);
		ImGui::SetCursorScreenPos(corner);
		if (ImGui::InvisibleButton(std::format("group{}", i).c_str(), ImVec2(width, icon))) actions.group = i;
		const bool is_hovered = ImGui::IsItemHovered();
		list->AddRectFilled(corner, end, is_selected ? IM_COL32(115, 68, 14, 245) : IM_COL32(20, 15, 10, 215), 5.0f * scale);
		if (const std::optional<UiImage> image = find_type_icon(type, get_epoch(state, state.world.get_entities()[group[0]]))) list->AddImage(image->texture, ImVec2(x + 2.0f, corner.y + 2.0f), ImVec2(x + icon - 2.0f, end.y - 2.0f), image->first, image->second);
		draw_key(KeyAction(std::size_t(KeyAction::Group0) + i), corner, icon);
		list->AddText(ImVec2(x + icon + 8.0f * scale, corner.y + 5.0f * scale), text_color, std::format("{}", group.size()).c_str());
		draw_bar(list, ImVec2(x + icon + 6.0f * scale, end.y - 11.0f * scale), ImVec2(width - icon - 12.0f * scale, 6.0f * scale), float(hit_points) / float(std::max<uint64_t>(max_hit_points, 1)), IM_COL32(70, 200, 60, 255));
		list->AddRect(corner, end, is_hovered || is_selected ? IM_COL32(255, 220, 130, 255) : IM_COL32(120, 95, 60, 255), 5.0f * scale, 0, 1.5f);
		if (is_hovered)
		{
			std::string text = std::format("Group {}", i);
			for (const auto& [member, number] : types) text += std::format("\n{} {}", number, get_type_name(member));
			ImGui::SetTooltip("%s\nClick to select it, twice to go there", text.c_str());
		}
		x += width + gap;
	}
	ImGui::End();
}

// how long it takes until somebody wins with a wonder
void Hud::draw_wonders(const State& state)
{
	const uint32_t goal = state.world.get_rules().ticks_to_wonder_victory;
	float y = 52.0f * Ui::get_scale();
	for (std::size_t i = 1; i < state.world.get_players().size(); i++)
	{
		const sim::Player& player = state.world.get_players()[i];
		if (player.wonder_ticks == 0 || player.wonder_ticks >= goal) continue;
		const uint32_t seconds = (goal - player.wonder_ticks) / uint32_t(sim::ticks_per_second);
		const std::string text = std::format("{} with a wonder in {}:{:02}", i == state.player ? std::string("You win") : std::format("Player {} wins", i), seconds / 60, seconds % 60);
		const float x = (ImGui::GetIO().DisplaySize.x - ImGui::CalcTextSize(text.c_str()).x) / 2.0f;
		ImDrawList* const list = ImGui::GetForegroundDrawList();
		const ImVec2 margin(12.0f * Ui::get_scale(), 4.0f * Ui::get_scale());
		const ImVec2 text_size = ImGui::CalcTextSize(text.c_str());
		list->AddRectFilled(ImVec2(x - margin.x, y - margin.y), ImVec2(x + text_size.x + margin.x, y + text_size.y + margin.y), IM_COL32(18, 14, 10, 225), 5.0f);
		list->AddText(ImVec2(x, y), to_color(glm::mix(get_player_color(ui.get_data(), state.colors, uint32_t(i)), glm::vec3(1.0f), 0.72f)), text.c_str());
		y += text_size.y + 3.0f * margin.y;
	}
}

glm::vec2 Hud::to_map(glm::vec2 cell) const
{
	if (is_map_upright) return cell / map_extent;
	const glm::vec2 offset = cell - glm::vec2(map_extent.y, 0.0f);
	return glm::vec2(offset.x + offset.y, offset.y - offset.x) / 2.0f / map_extent;
}

glm::vec2 Hud::from_map(glm::vec2 position) const
{
	const glm::vec2 along = position * map_extent;
	if (is_map_upright) return along;
	return glm::vec2(map_extent.y, 0.0f) + along.x * glm::vec2(1.0f, 1.0f) + along.y * glm::vec2(-1.0f, 1.0f);
}

void Hud::draw_map(const State& state, ImVec2 position, ImVec2 size, Actions& actions)
{
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const ImVec2 end(position.x + size.x, position.y + size.y);
	const auto to_screen = [&](glm::vec2 cell)
	{
		const glm::vec2 part = to_map(cell);
		return ImVec2(position.x + part.x * size.x, end.y - part.y * size.y);
	};
	const auto to_uv = [&](glm::vec2 corner)
	{
		const glm::vec2 cell = from_map(corner) / float(map_size);
		return ImVec2(cell.x, cell.y);
	};
	list->AddRectFilled(ImVec2(position.x - 3.0f, position.y - 3.0f), ImVec2(end.x + 3.0f, end.y + 3.0f), IM_COL32(20, 14, 8, 255));
	list->AddImageQuad(map_image.texture, ImVec2(position.x, end.y), end, ImVec2(end.x, position.y), position, to_uv({0.0f, 0.0f}), to_uv({1.0f, 0.0f}), to_uv({1.0f, 1.0f}), to_uv({0.0f, 1.0f}));
	if (state.world.has_territories()) draw_territories(list, state, position, size);
	if (state.fog.is_enabled()) draw_fog(list, state, position, size);
	const std::optional<sim::Resource> resource = draw_resources(list, state, position, size);
	const float dot = std::max(size.y / map_extent.y * 0.8f, 1.5f);
	for (sim::EntityId id = 0; id < state.world.get_entities().size(); id++)
	{
		const sim::Entity& entity = state.world.get_entities()[id];
		if (!entity.is_on_map() || entity.player == 0 || !state.fog.is_visible(id)) continue;
		const ImVec2 center = to_screen(to_vec2(entity.position));
		const float radius = state.world.get_type(entity).is_building ? dot * 1.5f : dot;
		list->AddRectFilled(ImVec2(center.x - radius, center.y - radius), ImVec2(center.x + radius, center.y + radius), to_color(get_player_color(ui.get_data(), state.colors, entity.player)));
	}
	list->PushClipRect(position, end, true);
	for (const glm::vec2 mark : state.marks)
	{
		const float part = state.seconds - std::floor(state.seconds);
		list->AddCircle(to_screen(mark), (4.0f + 14.0f * part) * Ui::get_scale(), IM_COL32(255, 230, 90, int(255.0f * (1.0f - part))), 0, 2.5f * Ui::get_scale());
	}
	for (const glm::vec2 attack : state.attacks)
	{
		const float scale = Ui::get_scale();
		const float part = state.seconds - std::floor(state.seconds);
		const float radius = 7.0f * scale;
		// all of it stays on the map
		ImVec2 center = to_screen(attack);
		center = ImVec2(std::clamp(center.x, position.x + radius, end.x - radius), std::clamp(center.y, position.y + radius, end.y - radius));
		list->AddCircle(center, radius + 12.0f * part * scale, IM_COL32(255, 60, 40, int(255.0f * (1.0f - part))), 0, 2.5f * scale);
		list->AddCircleFilled(center, radius, IM_COL32(200, 20, 15, 255));
		list->AddCircle(center, radius, IM_COL32(255, 255, 255, 255), 0, 1.5f * scale);
		// an exclamation mark
		list->AddRectFilled(ImVec2(center.x - scale, center.y - 4.5f * scale), ImVec2(center.x + scale, center.y + 1.0f * scale), IM_COL32(255, 255, 255, 255));
		list->AddRectFilled(ImVec2(center.x - scale, center.y + 2.5f * scale), ImVec2(center.x + scale, center.y + 4.5f * scale), IM_COL32(255, 255, 255, 255));
	}
	std::array<ImVec2, 4> corners;
	for (std::size_t i = 0; i < corners.size(); i++) corners[i] = to_screen(state.visible_ground[i]);
	list->AddPolyline(corners.data(), int(corners.size()), IM_COL32(255, 255, 255, 230), ImDrawFlags_Closed, 1.5f);
	list->PopClipRect();

	ImGui::SetCursorScreenPos(position);
	ImGui::InvisibleButton("map", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const glm::vec2 cell = from_map(glm::clamp(glm::vec2((mouse.x - position.x) / size.x, (end.y - mouse.y) / size.y), 0.0f, 1.0f));
	if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) actions.camera_target = cell;
	if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) actions.order_target = cell;
	if (ImGui::IsItemHovered() && !ImGui::IsItemActive() && resource)
	{
		std::string name = resource_names[std::size_t(*resource)];
		name[0] = char(std::toupper(static_cast<unsigned char>(name[0])));
		ImGui::SetTooltip("%s", name.c_str());
	}
}

// Forests as areas, and everything else as icons, which are pale so that units and buildings stand out.
std::optional<sim::Resource> Hud::draw_resources(ImDrawList* list, const State& state, ImVec2 position, ImVec2 size) const
{
	constexpr std::array<ImU32, sim::resource_count> colors{IM_COL32(255, 120, 170, 255), IM_COL32(20, 85, 25, 255), IM_COL32(215, 215, 210, 255), IM_COL32(255, 205, 30, 255), IM_COL32(205, 105, 45, 255), IM_COL32(150, 190, 205, 255), IM_COL32(245, 245, 170, 255), IM_COL32(45, 40, 60, 255), IM_COL32(130, 255, 60, 255)};
	const auto to_screen = [&](glm::vec2 cell)
	{
		const glm::vec2 part = to_map(cell);
		return ImVec2(position.x + part.x * size.x, position.y + (1.0f - part.y) * size.y);
	};
	std::vector<bool> forests(std::size_t(map_size) * map_size);
	std::vector<std::pair<ImVec2, sim::Resource>> places;
	const std::span<const sim::Entity> entities = state.world.get_entities();
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		const sim::Entity& entity = entities[id];
		if (entity.player != 0 || !entity.is_on_map() || !state.fog.is_visible(id)) continue;
		const std::optional<sim::Resource> resource = state.world.get_type(entity).resource;
		if (!resource || rules.rules.is_unused[std::size_t(*resource)]) continue;
		const glm::vec2 cell = to_vec2(entity.position);
		if (*resource != sim::Resource::Wood) places.emplace_back(to_screen(cell), *resource);
		else if (cell.x >= 0.0f && cell.y >= 0.0f && uint32_t(cell.x) < map_size && uint32_t(cell.y) < map_size) forests[std::size_t(cell.y) * map_size + std::size_t(cell.x)] = true;
	}
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	std::optional<sim::Resource> hovered;
	const ImDrawListFlags flags = list->Flags;
	list->PushClipRect(position, ImVec2(position.x + size.x, position.y + size.y), true);
	// smooth edges would show as lines between the strips
	list->Flags &= ~ImDrawListFlags_AntiAliasedFill;
	for (uint32_t y = 0; y < map_size; y++)
	{
		for (uint32_t x = 0; x < map_size; x++)
		{
			const uint32_t start = x;
			while (x < map_size && forests[std::size_t(y) * map_size + x]) x++;
			if (x > start) list->AddQuadFilled(to_screen({start, y}), to_screen({x, y}), to_screen({x, y + 1}), to_screen({start, y + 1}), colors[std::size_t(sim::Resource::Wood)]);
		}
	}
	list->Flags = flags;
	const float radius = 3.5f * Ui::get_scale();
	const ImVec2 icon_size(16.0f * Ui::get_scale(), 10.5f * Ui::get_scale());
	// what is next to each other gets one icon, or they would hide each other
	std::vector<std::pair<ImVec2, sim::Resource>> icons;
	for (const auto& [center, resource] : places)
	{
		if (std::ranges::any_of(icons, [&](const auto& other) { return other.second == resource && std::abs(other.first.x - center.x) < icon_size.x && std::abs(other.first.y - center.y) < icon_size.y; })) continue;
		icons.emplace_back(center, resource);
	}
	for (const auto& [center, resource] : icons)
	{
		if (std::abs(mouse.x - center.x) <= icon_size.x / 2.0f && std::abs(mouse.y - center.y) <= icon_size.y / 2.0f) hovered = resource;
		if (const std::optional<UiImage> icon = ui.find_resource_icon(std::size_t(resource)))
		{
			list->AddImage(icon->texture, ImVec2(center.x - icon_size.x / 2.0f, center.y - icon_size.y / 2.0f), ImVec2(center.x + icon_size.x / 2.0f, center.y + icon_size.y / 2.0f), icon->first, icon->second, IM_COL32(255, 255, 255, 190));
			continue;
		}
		const auto add_diamond = [&](float r, ImU32 color) { list->AddQuadFilled(ImVec2(center.x, center.y - r), ImVec2(center.x + r, center.y), ImVec2(center.x, center.y + r), ImVec2(center.x - r, center.y), color); };
		add_diamond(radius + 1.5f * Ui::get_scale(), IM_COL32(0, 0, 0, 200));
		add_diamond(radius, colors[std::size_t(resource)]);
	}
	list->PopClipRect();
	return hovered;
}

// In the color of their owners, whom everybody knows.
void Hud::draw_territories(ImDrawList* list, const State& state, ImVec2 position, ImVec2 size) const
{
	const auto to_screen = [&](float x, float y)
	{
		const glm::vec2 part = to_map({x, y});
		return ImVec2(position.x + part.x * size.x, position.y + (1.0f - part.y) * size.y);
	};
	constexpr uint32_t none = UINT32_MAX;
	const auto get_territory = [&](uint32_t x, uint32_t y)
	{
		return x < map_size && y < map_size ? state.world.get_territory({sim::Fixed::from_int(x) + sim::Fixed::from_ratio(1, 2), sim::Fixed::from_int(y) + sim::Fixed::from_ratio(1, 2)}).value_or(none) : none;
	};
	list->PushClipRect(position, ImVec2(position.x + size.x, position.y + size.y), true);
	const ImDrawListFlags flags = list->Flags;
	list->Flags &= ~ImDrawListFlags_AntiAliasedFill;
	for (uint32_t y = 0; y < map_size; y++)
	{
		uint32_t start = 0;
		uint32_t territory = get_territory(0, y);
		for (uint32_t x = 0; x < map_size; x++)
		{
			const uint32_t next = get_territory(x + 1, y);
			// also those of nobody
			if (territory != none && next != none && next != territory) list->AddLine(to_screen(float(x + 1), float(y)), to_screen(float(x + 1), float(y + 1)), IM_COL32(255, 255, 255, 110));
			if (const uint32_t above = get_territory(x, y + 1); territory != none && above != none && above != territory) list->AddLine(to_screen(float(x), float(y + 1)), to_screen(float(x + 1), float(y + 1)), IM_COL32(255, 255, 255, 110));
			if (next == territory && x + 1 < map_size) continue;
			if (const sim::PlayerId owner = territory == none ? sim::PlayerId(0) : state.world.get_territory_owners()[territory]; owner != 0)
			{
				const glm::vec3 color = get_player_color(ui.get_data(), state.colors, owner);
				list->AddQuadFilled(to_screen(float(start), float(y)), to_screen(float(x + 1), float(y)), to_screen(float(x + 1), float(y + 1)), to_screen(float(start), float(y + 1)), ImGui::ColorConvertFloat4ToU32(ImVec4(color.r, color.g, color.b, 0.3f)));
			}
			start = x + 1;
			territory = next;
		}
	}
	list->Flags = flags;
	list->PopClipRect();
}

// Each row of cells as a few strips of the same darkness.
void Hud::draw_fog(ImDrawList* list, const State& state, ImVec2 position, ImVec2 size) const
{
	const auto to_screen = [&](float x, float y)
	{
		const glm::vec2 part = to_map({x, y});
		return ImVec2(position.x + part.x * size.x, position.y + (1.0f - part.y) * size.y);
	};
	const auto get_color = [&](uint32_t x, uint32_t y) { return state.fog.is_cell_visible(x, y) ? 0 : state.fog.is_explored(x, y) ? IM_COL32(0, 0, 0, 110) : IM_COL32(0, 0, 0, 255); };
	list->PushClipRect(position, ImVec2(position.x + size.x, position.y + size.y), true);
	const ImDrawListFlags flags = list->Flags;
	// smooth edges would show as lines between the strips
	list->Flags &= ~ImDrawListFlags_AntiAliasedFill;
	for (uint32_t y = 0; y < map_size; y++)
	{
		uint32_t start = 0;
		for (uint32_t x = 1; x <= map_size; x++)
		{
			const ImU32 color = get_color(start, y);
			if (x < map_size && get_color(x, y) == color) continue;
			if (color != 0) list->AddQuadFilled(to_screen(float(start), float(y)), to_screen(float(x), float(y)), to_screen(float(x), float(y + 1)), to_screen(float(start), float(y + 1)), color);
			start = x;
		}
	}
	list->Flags = flags;
	list->PopClipRect();
}

void Hud::draw_selection(const State& state, ImVec2 position, ImVec2 size, Actions& actions)
{
	if (state.selection.empty()) return;
	const float scale = Ui::get_scale();
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const std::span<const sim::Entity> entities = state.world.get_entities();
	const float icon_size = 60.0f * scale;
	// the stone is too light for text
	const float inset = 9.0f * scale;
	list->AddRectFilled(ImVec2(position.x - inset, position.y - inset), ImVec2(position.x + size.x, position.y + size.y), IM_COL32(20, 15, 10, 215), 6.0f * scale);
	if (state.selection.size() > 1)
	{
		const int columns = std::max(int(size.x / (icon_size + 8.0f * scale)), 1);
		const int max_count = columns * 3;
		// what is equal is shown once, always in the same order
		std::map<uint32_t, std::vector<sim::EntityId>> types;
		for (const sim::EntityId id : state.selection) types[entities[id].type].push_back(id);
		int i = 0;
		for (const auto& [type_index, members] : types)
		{
			if (i == max_count) break;
			const sim::Entity& entity = entities[members[0]];
			uint64_t hit_points = 0;
			for (const sim::EntityId id : members) hit_points += entities[id].hit_points;
			const uint64_t max_hit_points = std::max<uint64_t>(uint64_t(state.world.get_type(entity).hit_points) * members.size(), 1);
			ImGui::SetCursorScreenPos(ImVec2(position.x + float(i % columns) * (icon_size + 8.0f * scale), position.y + float(i / columns) * (icon_size + 8.0f * scale)));
			const ImVec2 corner = ImGui::GetCursorScreenPos();
			if (draw_icon_button(std::format("type{}", type_index).c_str(), find_type_icon(type_index, get_epoch(state, entity)), std::format("{} {}{}", members.size(), get_type_name(type_index), types.size() > 1 ? "\nClick to select only these" : ""), icon_size, true)) actions.selected_entities = members;
			const std::string count = std::format("{}", members.size());
			const ImVec2 count_size = ImGui::CalcTextSize(count.c_str());
			const ImVec2 count_end(corner.x + icon_size - 2.0f, corner.y + 3.0f * scale + count_size.y);
			list->AddRectFilled(ImVec2(count_end.x - count_size.x - 8.0f * scale, corner.y + 2.0f), count_end, IM_COL32(18, 14, 10, 225), 4.0f * scale);
			list->AddText(ImVec2(count_end.x - count_size.x - 4.0f * scale, corner.y + 2.0f), text_color, count.c_str());
			draw_bar(list, ImVec2(corner.x + 2.0f, corner.y + icon_size - 7.0f * scale), ImVec2(icon_size - 4.0f, 5.0f * scale), float(hit_points) / float(max_hit_points), IM_COL32(70, 200, 60, 255));
			i++;
		}
		return;
	}

	const sim::Entity& entity = entities[state.selection[0]];
	const sim::EntityType& type = state.world.get_type(entity);
	const float big_icon = 96.0f * scale;
	if (const std::optional<UiImage> icon = find_type_icon(entity.type, get_epoch(state, entity))) list->AddImage(icon->texture, position, ImVec2(position.x + big_icon, position.y + big_icon), icon->first, icon->second);
	float x = position.x + big_icon + 18.0f * scale;
	float y = position.y;
	const auto add_line = [&](const std::string& text, ImU32 color)
	{
		list->AddText(ImVec2(x + 1.0f, y + 1.0f), IM_COL32(0, 0, 0, 220), text.c_str());
		list->AddText(ImVec2(x, y), color, text.c_str());
		y += ImGui::GetTextLineHeight() + 5.0f * scale;
	};
	std::string name = get_type_name(entity.type);
	if (state.names)
	{
		if (const auto own_name = state.names->find(state.selection[0]); own_name != state.names->end()) name = own_name->second;
	}
	add_line(name + (entity.is_carcass ? " (killed)" : ""), text_color);
	// how it is doing isn't known
	if (!state.fog.is_seen_now(entity)) return;
	if (type.hit_points > 0 && !entity.is_carcass)
	{
		draw_bar(list, ImVec2(x, y), ImVec2(220.0f * scale, 14.0f * scale), float(entity.hit_points) / float(type.hit_points), IM_COL32(70, 200, 60, 255));
		y += 18.0f * scale;
		add_line(std::format("{} / {}", entity.hit_points, type.hit_points), dim_text_color);
		// the rows would be where what is inside or in the queue is
		draw_stats(state, entity, ImVec2(x, y), position.x + size.x - x, !entity.queue.empty() || !entity.passengers.empty());
	}
	// the rest is beside it
	x += 250.0f * scale;
	y = position.y;
	if (const uint32_t morale = type.speed > sim::Fixed() ? state.world.get_morale(entity) : 0; morale > 0) add_line(std::format("Morale +{}", morale), dim_text_color);
	if (type.ticks_per_food > 0) add_line(std::format("{} food per minute, without workers", 60 * uint32_t(sim::ticks_per_second) / type.ticks_per_food), dim_text_color);
	if (entity.is_hidden) add_line("Hidden from enemies", dim_text_color);
	if (type.max_energy > 0) add_line(std::format("Energy {} / {}", entity.energy / sim::energy_unit, type.max_energy), dim_text_color);
	const auto add_effect = [&](uint32_t ticks, const char* text)
	{
		if (ticks > 0) add_line(std::format("{} for {} seconds", text, ticks / uint32_t(sim::ticks_per_second) + 1), dim_text_color);
	};
	add_effect(entity.disease_ticks, "Ill");
	add_effect(entity.fear_ticks, "Afraid");
	add_effect(entity.shield_ticks, "Shielded");
	add_effect(entity.warp_ticks, "Out of time");
	if (entity.disabled_ticks > 0) add_line("Disabled by a cyber ninja", dim_text_color);
	if (entity.effect_ticks > 0) add_line(std::format("{} for {} seconds", type.skills.ability == sim::Ability::Cloak ? "Cloaks the buildings around" : "Fanatic", entity.effect_ticks / uint32_t(sim::ticks_per_second) + 1), dim_text_color);
	if (type.skills.ability == sim::Ability::DropTroops) add_line(std::format("{} of {} paratroopers aboard", entity.attacks_left, type.ammunition), dim_text_color);
	else if (type.ammunition > 0) add_line(std::format("Bombs {} / {}{}", entity.attacks_left, type.ammunition, entity.is_going_home ? ", going home" : ""), dim_text_color);
	if (type.is_plane && entity.player == state.player)
	{
		if (state.world.is_in_hangar(entity)) add_line("In the hangar. Right-click on the map to send it there.", dim_text_color);
		else if (entity.flight_ticks_left == 0) add_line("Out of fuel, returns on its reserve", dim_text_color);
		else add_line(std::format("Fuel for {} seconds", entity.flight_ticks_left / uint32_t(sim::ticks_per_second)), dim_text_color);
	}
	if (type.max_workers > 0 && entity.ticks_to_build == 0) add_line(std::format("Workers {} / {}", state.world.count_workers(state.selection[0]), type.max_workers), dim_text_color);
	if (entity.carried_amount > 0 && entity.carried_resource) add_line(std::format("Carries {} {}", entity.carried_amount, resource_names[std::size_t(*entity.carried_resource)]), dim_text_color);
	if (type.resource && type.resource_amount > 0) add_line(std::format("{} {}", entity.resource_left, resource_names[std::size_t(*type.resource)]), dim_text_color);
	if (entity.ticks_to_build > 0) add_line(std::format("Under construction, {} %", 100 - 100 * uint64_t(entity.ticks_to_build) / entity.total_ticks_to_build), dim_text_color);
	if ((type.capacity > 0 || type.hangar_capacity > 0) && entity.player == state.player)
	{
		if (type.capacity > 0) add_line(std::format("{} of {} aboard", entity.passengers.size(), type.capacity), dim_text_color);
		if (type.hangar_capacity > 0) add_line(std::format("{} of {} planes in the hangar", entity.passengers.size(), type.hangar_capacity), dim_text_color);
		if (type.hangar_capacity > 0 && !entity.passengers.empty() && draw_text_button("All planes", ImVec2(position.x + size.x - 170.0f * scale, position.y), "Selects all planes in this hangar")) actions.selected_entities = entity.passengers;
		const float passenger_icon = 44.0f * scale;
		for (std::size_t i = 0; i < entity.passengers.size(); i++)
		{
			const sim::Entity& passenger = entities[entity.passengers[i]];
			ImGui::SetCursorScreenPos(ImVec2(position.x + float(i) * (passenger_icon + 5.0f * scale), position.y + big_icon + 18.0f * scale));
			const bool is_plane = state.world.is_in_hangar(passenger);
			const std::string description = get_type_name(passenger.type) + (is_plane ? "\nClick to select it" : "");
			if (draw_icon_button(std::format("passenger{}", i).c_str(), find_type_icon(passenger.type, get_epoch(state, passenger)), description, passenger_icon, true) && is_plane) actions.selected_entities = {entity.passengers[i]};
		}
	}
	if (entity.queue.empty()) return;
	const float queue_y = position.y + big_icon + (entity.passengers.empty() ? 18.0f : 70.0f) * scale;
	const float queue_icon = 48.0f * scale;
	for (std::size_t i = 0; i < entity.queue.size(); i++)
	{
		ImGui::SetCursorScreenPos(ImVec2(position.x + float(i) * (queue_icon + 5.0f * scale), queue_y));
		if (draw_icon_button(std::format("queue{}", i).c_str(), find_icon(entity.queue[i], get_epoch(state, entity)), get_tech_name(entity.queue[i]) + (is_upgrade(entity.queue[i]) ? " (upgrade)" : "") + "\nClick to cancel it", queue_icon, true) && entity.player == state.player) actions.commands.push_back(sim::CancelCommand{.player = state.player, .building = state.selection[0], .index = uint32_t(i), .tech = entity.queue[i]});
		if (is_upgrade(entity.queue[i])) draw_upgrade_arrow(ImVec2(position.x + float(i) * (queue_icon + 5.0f * scale), queue_y), queue_icon);
	}
	draw_bar(list, ImVec2(position.x, queue_y + queue_icon + 6.0f * scale), ImVec2(size.x * 0.7f, 10.0f * scale), float(entity.queue_ticks) / float(std::max(state.world.get_ticks(entity.player, rules.rules.techs[entity.queue[0]], entity.type), 1u)), IM_COL32(230, 180, 60, 255));
}

void Hud::draw_commands(const State& state, ImVec2 position, ImVec2 size, Actions& actions)
{
	if (state.selection.empty()) return;
	const float scale = Ui::get_scale();
	const sim::Entity& first = state.world.get_entities()[state.selection[0]];
	if (first.player != state.player) return;
	const float inset = 9.0f * scale;
	ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(position.x - inset, position.y - inset), ImVec2(position.x + size.x + inset, position.y + size.y), IM_COL32(20, 15, 10, 215), 6.0f * scale);
	if (first.ticks_to_build > 0)
	{
		if (draw_text_button("Cancel", position, "Stops the construction and pays back what isn't built yet")) actions.commands.push_back(sim::CancelCommand{.player = state.player, .building = state.selection[0]});
		return;
	}
	const sim::EntityType& type = state.world.get_type(first);
	const float right = position.x + size.x;
	const float row = stance_icon_size * scale + 6.0f * scale;
	float improvements_y = position.y + row;
	if (type.speed > sim::Fixed())
	{
		// what they do, and below it how they do it
		const float x = draw_orders(state, position, actions);
		draw_powers(state, ImVec2(x, position.y), actions);
		draw_ability(state, ImVec2(x, position.y), actions);
		const bool has_stances = has_stance(state, state.selection[0]);
		if (has_stances) draw_stances(state, ImVec2(position.x, improvements_y), actions);
		if (state.selection.size() > 1 && !type.is_plane) draw_formations(state, right, improvements_y, actions);
		if (has_stances || state.selection.size() > 1) improvements_y += row;
	}
	else
	{
		if (type.is_gate)
		{
			ImGui::SetCursorScreenPos(ImVec2(right - stance_icon_size * scale, position.y));
			const char* const picture = first.is_locked ? "textures/act_locked" : "textures/act_unlocked";
			const char* const description = first.is_locked ? "Locked, nobody gets through\nClick to open it for friends" : "Opens for friends\nClick to keep it closed for everybody";
			if (draw_icon_button("lock", ui.find_image(picture), description, stance_icon_size * scale, true)) actions.commands.push_back(sim::LockCommand{.player = state.player, .entities = {state.selection.begin(), state.selection.end()}, .is_locked = !first.is_locked});
		}
		else if (type.is_market) draw_market(state, right, position.y, actions);
		draw_ability(state, position, actions);
		draw_powers(state, position, actions);
	}
	draw_improvements(state, ImVec2(position.x, improvements_y), ImVec2(size.x, position.y + size.y - improvements_y - inset), actions);
}

float Hud::draw_orders(const State& state, ImVec2 position, Actions& actions)
{
	const sim::Entity& first = state.world.get_entities()[state.selection[0]];
	const float size = stance_icon_size * Ui::get_scale();
	const float step = size + 4.0f * Ui::get_scale();
	const std::vector<sim::EntityId> selected(state.selection.begin(), state.selection.end());
	const auto can_any = [&](const auto& condition) { return std::ranges::any_of(state.selection, [&](sim::EntityId id) { return condition(state.world.get_entities()[id]); }); };
	const auto draw_order = [&](const char* picture, KeyAction key, const char* description, bool is_active)
	{
		ImGui::SetCursorScreenPos(position);
		const bool is_pressed = draw_icon_button(picture, ui.find_image(picture), std::string(description).insert(std::string_view(description).find('\n'), describe_key(key)), size, true);
		draw_key(key, position, size);
		if (is_active) ImGui::GetWindowDrawList()->AddRect(position, ImVec2(position.x + size, position.y + size), IM_COL32(255, 220, 130, 255), 4.0f, 0, 3.0f);
		position.x += step;
		return is_pressed;
	};
	const auto draw_target_order = [&](const char* picture, KeyAction key, const char* description, TargetOrder order)
	{
		if (draw_order(picture, key, description, state.target_order == order)) actions.target_order = order;
	};
	const bool can_fight = can_any([&](const sim::Entity& entity) { const sim::EntityType& type = state.world.get_type(entity); return type.damage > 0 && !type.is_worker; });
	draw_target_order("textures/act_rallypoint", KeyAction::Move, "Move\nThen click on the place, with Shift to add it after what they do.\nThe right button does the same without this.", TargetOrder::Move);
	if (can_fight) draw_target_order("textures/act_attackground", KeyAction::AttackMove, "Attack on the way\nThen click on the place. They attack every enemy that they see until they are there.", TargetOrder::AttackMove);
	if (draw_order("textures/act_stop", KeyAction::Stop, "Stop\nForgets all orders", false)) actions.commands.push_back(sim::StopCommand{.player = state.player, .entities = selected});
	if (has_stance(state, state.selection[0]))
	{
		if (draw_order("textures/ub_stand ground_up", KeyAction::HoldPosition, "Hold position\nStops, only attacks who is in range, and never moves on its own", first.stance == sim::Stance::Hold))
		{
			actions.commands.push_back(sim::StopCommand{.player = state.player, .entities = selected});
			actions.commands.push_back(sim::StanceCommand{.player = state.player, .entities = selected, .stance = sim::Stance::Hold});
		}
	}
	if (!state.world.get_type(first).is_worker) draw_target_order("textures/act_patrol", KeyAction::Patrol, "Patrol\nThen click on the place. They go back and forth between there and here.\nMore places can be added with Shift.", TargetOrder::Patrol);
	if (can_any([&](const sim::Entity& entity) { return state.world.can_guard(entity); })) draw_target_order("textures/act_sentry", KeyAction::GuardTarget, "Guard\nThen click on a unit or building. They stay with it and attack who comes close.", TargetOrder::Guard);
	if (can_fight && !state.world.get_type(first).is_plane && draw_order("textures/act_explore", KeyAction::Scout, "Scout\nExplores the map on its own", first.order == sim::Order::Scout)) actions.commands.push_back(sim::ScoutCommand{.player = state.player, .entities = selected});
	if (!first.passengers.empty() && state.world.get_type(first).hangar_capacity == 0)
	{
		if (draw_order("textures/act_unloadtransport", KeyAction::Unload, "Unload\nHere, or with the key where the mouse is. Ships also do it after a right-click on land.", false)) actions.commands.push_back(sim::UnloadCommand{.player = state.player, .entities = {state.selection[0]}, .target = first.position});
	}
	return position.x;
}

// Dots that show how they would stand.
void Hud::draw_formations(const State& state, float right, float y, Actions& actions)
{
	using Spacing = sim::Formation::Spacing;
	using Shape = sim::Formation::Shape;
	const float scale = Ui::get_scale();
	// smaller, so that they fit next to the behaviors
	const float size = 40.0f * scale;
	y += (stance_icon_size * scale - size) / 2.0f;
	const float gap = 4.0f * scale;
	ImDrawList* const list = ImGui::GetWindowDrawList();
	float x = right - 8.0f * size - 7.0f * gap - 10.0f * scale;
	const auto draw = [&](const char* id, const char* description, bool is_active, const auto& change, std::span<const glm::vec2> dots)
	{
		const ImVec2 corner(x, y);
		ImGui::SetCursorScreenPos(corner);
		if (draw_icon_button(id, UiImage(), description, size, true))
		{
			sim::Formation formation = state.formation;
			change(formation);
			actions.formation = formation;
		}
		const ImVec2 middle(x + size / 2.0f, y + size / 2.0f);
		list->AddNgonFilled(middle, size * 0.46f, is_active ? IM_COL32(186, 146, 48, 255) : IM_COL32(84, 68, 36, 255), 8);
		for (const glm::vec2 dot : dots) list->AddCircleFilled(ImVec2(middle.x + dot.x * size, middle.y + dot.y * size), size * 0.05f, is_active ? IM_COL32(255, 250, 225, 255) : IM_COL32(205, 190, 150, 255));
		if (is_active) list->AddRect(corner, ImVec2(x + size, y + size), IM_COL32(255, 220, 130, 255), 4.0f, 0, 3.0f);
		x += size + gap;
	};
	const auto make_grid = [](int columns, int rows, float distance)
	{
		std::vector<glm::vec2> dots;
		for (int i = 0; i < columns * rows; i++) dots.emplace_back((float(i % columns) - float(columns - 1) / 2.0f) * distance, (float(i / columns) - float(rows - 1) / 2.0f) * distance);
		return dots;
	};
	const auto set_spacing = [](Spacing spacing) { return [spacing](sim::Formation& formation) { formation.spacing = spacing; }; };
	const auto set_shape = [](Shape shape) { return [shape](sim::Formation& formation) { formation.shape = shape; }; };
	draw("tight", "Close together", state.formation.spacing == Spacing::Tight, set_spacing(Spacing::Tight), make_grid(3, 3, 0.115f));
	draw("normal", "With some room between them", state.formation.spacing == Spacing::Normal, set_spacing(Spacing::Normal), make_grid(3, 3, 0.17f));
	draw("loose", "Far apart\nA shot with splash damage or a calamity hits fewer of them", state.formation.spacing == Spacing::Loose, set_spacing(Spacing::Loose), make_grid(2, 2, 0.36f));
	x += 5.0f * scale;
	draw("box", "Box\nTwice as wide as deep", state.formation.shape == Shape::Box, set_shape(Shape::Box), make_grid(4, 2, 0.16f));
	draw("line", "Line\nWide, so that all of them can shoot", state.formation.shape == Shape::Line, set_shape(Shape::Line), make_grid(5, 1, 0.15f));
	draw("column", "Column\nNarrow, to get through gaps", state.formation.shape == Shape::Column, set_shape(Shape::Column), make_grid(1, 5, 0.15f));
	constexpr std::array<glm::vec2, 6> wedge{glm::vec2(0.0f, -0.24f), glm::vec2(-0.11f, -0.08f), glm::vec2(0.11f, -0.08f), glm::vec2(-0.22f, 0.1f), glm::vec2(0.0f, 0.1f), glm::vec2(0.22f, 0.1f)};
	draw("wedge", "Wedge\nNarrow at its front, to break through", state.formation.shape == Shape::Wedge, set_shape(Shape::Wedge), wedge);
	x += 5.0f * scale;
	draw("pace", state.formation.keeps_pace ? "They stay together, as fast as the slowest one\nClick to let everybody go as fast as they can" : "Everybody goes as fast as they can\nClick to keep them together", state.formation.keeps_pace, [](sim::Formation& formation) { formation.keeps_pace = !formation.keeps_pace; }, {});
	// two arrows, of the same length if they stay together
	const float left = x - size - gap + size * 0.24f;
	for (const float side : {-1.0f, 1.0f})
	{
		const float end = left + size * (side > 0.0f && !state.formation.keeps_pace ? 0.28f : 0.52f);
		const float arrow_y = y + size * (0.5f + 0.12f * side);
		const ImU32 color = state.formation.keeps_pace ? IM_COL32(255, 250, 225, 255) : IM_COL32(205, 190, 150, 255);
		list->AddLine(ImVec2(left, arrow_y), ImVec2(end, arrow_y), color, size * 0.05f);
		list->AddTriangleFilled(ImVec2(end - size * 0.03f, arrow_y - size * 0.075f), ImVec2(end + size * 0.09f, arrow_y), ImVec2(end - size * 0.03f, arrow_y + size * 0.075f), color);
	}
}

void Hud::draw_ability(const State& state, ImVec2 position, Actions& actions)
{
	struct Info
	{
		const char* picture;
		const char* description;
	};
	// by sim::Ability
	constexpr std::array<Info, 9> infos{{
		{nullptr, nullptr},
		{"textures/but_fanaticism_15t", "Fanaticism\n50 % more damage for 20 seconds, for a quarter of the hit points"},
		{"textures/but_bundeswer_10t", "Bundeswehr\nThis citizen becomes a partisan"},
		{"textures/but_sasplant_11t", "Plant a bomb\nIt explodes here after 10 seconds, but doesn't hurt friends"},
		{"textures/but_icbm_15t", "Launch a nuclear missile\nThen click on its target, anywhere on the map"},
		{"textures/but_cloak", "Cloak the buildings around\nEnemies can't see them for a minute, unless they come close"},
		{"textures/but_jit_on_10t", "Just in time\nCompletes the first unit in the queue at once, for half of its price"},
		{"textures/act_paratroopdrop_11t", "Drop the paratroopers\nThen click on the place. Each of them costs as much as a soldier usually does."},
		{"textures/mp_teleport", "Teleport\nSends up to 15 units that stand around it to the place where you click then"}
	}};
	const sim::Entity& first = state.world.get_entities()[state.selection[0]];
	const sim::Skills& skills = state.world.get_type(first).skills;
	const uint32_t epoch = state.world.get_players()[state.player].epoch;
	if (skills.ability == sim::Ability::None || epoch < skills.first_ability_epoch || epoch > skills.last_ability_epoch) return;
	const float size = stance_icon_size * Ui::get_scale();
	const Info& info = infos[std::size_t(skills.ability)];
	std::string description = info.description + describe_key(KeyAction::Ability);
	const sim::Resources costs = state.world.get_ability_costs(first);
	if (std::ranges::any_of(costs, [](uint32_t cost) { return cost > 0; })) description += "\nCosts " + describe_costs(costs);
	if (first.ability_ticks > 0) description += std::format("\nReady in {} seconds", first.ability_ticks / uint32_t(sim::ticks_per_second) + 1);
	ImGui::SetCursorScreenPos(position);
	const bool can_use = std::ranges::any_of(state.selection, [&](sim::EntityId id) { return state.world.can_use_ability(state.world.get_entities()[id]); });
	const bool is_pressed = draw_icon_button("ability", ui.find_image(info.picture), description, size, can_use);
	draw_key(KeyAction::Ability, position, size);
	if (!is_pressed) return;
	if (sim::has_target(skills.ability)) actions.wants_ability_target = true;
	else actions.commands.push_back(sim::AbilityCommand{.player = state.player, .entities = {state.selection.begin(), state.selection.end()}, .target = first.position});
}

// what prophets, heroes and cybers can do with their energy
void Hud::draw_powers(const State& state, ImVec2 position, Actions& actions)
{
	// by sim::Power::Kind
	constexpr std::array<const char*, 18> descriptions{
		"Makes people ill, who give it to others that come close",
		"Damages machines, which give it to others that come close",
		"A swarm that hurts everybody who stays there",
		"Sets buildings on fire",
		"Damages all buildings there",
		"A storm that goes over the water to ships and docks",
		"A storm that goes to units on land",
		"Throws rocks at units and buildings around it",
		"Meteors hit units and buildings",
		"For a while, the enemies around do less damage and take more",
		"For a while, the units around take only half of the damage",
		"For a while, the units there can't do anything, but can't be hurt either",
		"Sends the units around to another place",
		"Heals the units around by a fifth of their hit points",
		"Your buildings around are nearly finished at once, except wonders and city centers",
		"Your buildings around finish the unit that they train at once",
		"The building doesn't work for 30 seconds and is damaged",
		"Takes a tenth of its owner's resources, but not more than 300 of each"
	};
	const sim::Entity& first = state.world.get_entities()[state.selection[0]];
	const sim::EntityType& type = state.world.get_type(first);
	const float size = stance_icon_size * Ui::get_scale();
	float x = position.x;
	for (const uint32_t power : type.powers)
	{
		if (state.world.get_players()[state.player].forbidden_powers.contains(power)) continue;
		const sim::Power& rule = rules.rules.powers[power];
		const formats::TechEntry& entry = *rules.powers[power];
		std::string description = std::format("{}\n{}\nNeeds {} energy", ui.get_data().get_text(entry.description_string_id, entry.name), descriptions[std::size_t(rule.kind)], rule.energy);
		const bool can_use = std::ranges::any_of(state.selection, [&](sim::EntityId id) { return state.world.can_use_power(state.world.get_entities()[id], power); });
		if (!can_use && type.energy_per_tick > 0 && first.energy < rule.energy * sim::energy_unit) description += std::format("\nReady in {} seconds", (rule.energy * sim::energy_unit - first.energy) / (type.energy_per_tick * uint32_t(sim::ticks_per_second)) + 1);
		else if (sim::needs_building(rule.kind)) description += "\nThen click on a building of an enemy";
		else if (sim::has_target(rule.kind)) description += "\nThen click on the place";
		const auto button = std::ranges::find(ui.get_data().buttons, entry.button_id, &formats::ButtonEntry::id);
		ImGui::SetCursorScreenPos(ImVec2(x, position.y));
		x += size + 4.0f * Ui::get_scale();
		if (!draw_icon_button(std::format("power{}", power).c_str(), button == ui.get_data().buttons.end() ? std::nullopt : ui.find_image(button->texture_path), description, size, can_use)) continue;
		if (sim::has_target(rule.kind)) actions.wanted_power = power;
		else actions.commands.push_back(sim::PowerCommand{.player = state.player, .entities = {state.selection.begin(), state.selection.end()}, .power = power, .target = first.position});
	}
}

void Hud::draw_market(const State& state, float right, float y, Actions& actions)
{
	std::vector<sim::Resource> resources;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		if (sim::Resource(i) != sim::Resource::Gold && state.world.get_rules().is_needed(i, state.world.get_players()[state.player].epoch)) resources.push_back(sim::Resource(i));
	}
	// with more of them, those to buy are below the others
	constexpr std::size_t max_resources_in_row = 4;
	const bool has_rows = resources.size() > max_resources_in_row;
	const float size = stance_icon_size * Ui::get_scale();
	const float gap = 4.0f * Ui::get_scale();
	const sim::Resources& available = state.world.get_players()[state.player].resources;
	const float row_width = float(resources.size()) * (size + gap);
	float x = right - row_width * (has_rows ? 1.0f : 2.0f) - (has_rows ? 0.0f : gap);
	for (const bool is_sale : {true, false})
	{
		for (const sim::Resource resource : resources)
		{
			const char* const name = resource_names[std::size_t(resource)];
			const std::string description = is_sale ? std::format("Sell {} {} for {} gold", sim::exchanged_amount, name, sim::gold_per_sale) : std::format("Buy {} {} for {} gold", sim::exchanged_amount, name, sim::gold_per_purchase);
			const bool is_affordable = is_sale ? available[std::size_t(resource)] >= sim::exchanged_amount : available[std::size_t(sim::Resource::Gold)] >= sim::gold_per_purchase;
			ImGui::SetCursorScreenPos(ImVec2(x, y));
			const std::string id = std::format("{}{}", is_sale ? "sell" : "buy", name);
			if (draw_icon_button(id.c_str(), ui.find_image("textures/but_" + id), description, size, is_affordable)) actions.commands.push_back(sim::ExchangeCommand{.player = state.player, .market = state.selection[0], .resource = uint32_t(resource), .is_sale = is_sale});
			const char* const sign = is_sale ? "-" : "+";
			if (has_rows) ImGui::GetWindowDrawList()->AddText(ImVec2(x + size - ImGui::CalcTextSize(sign).x - 5.0f, y + 1.0f), is_sale ? missing_color : bonus_color, sign);
			x += size + gap;
		}
		x += gap;
		if (!has_rows) continue;
		x = right - row_width;
		y += size + gap;
	}
}

bool Hud::is_own_upgrade(const State& state, uint32_t tech) const
{
	return is_upgrade(tech) && std::ranges::contains(rules.rules.techs[tech].upgrades, state.world.get_entities()[state.selection[0]].type, &sim::Upgrade::old_type);
}

namespace
{
// what stands together in the menu of buildings; the first ones are in the upper row
enum class BuildingGroup
{
	Town,
	Knowledge,
	Wonders,
	Army,
	Fleet,
	Defense,
	Special
};
constexpr BuildingGroup first_military_group = BuildingGroup::Army;

BuildingGroup find_building_group(const sim::Rules& rules, uint32_t type_index)
{
	const sim::EntityType& type = rules.types[type_index];
	const auto trains = [&](const auto& condition) { return std::ranges::any_of(rules.techs, [&](const sim::Tech& tech) { return tech.type && std::ranges::contains(tech.producers, type_index) && condition(rules.types[*tech.type]); }); };
	if (type.is_wonder) return BuildingGroup::Wonders;
	if (type.skills.ability != sim::Ability::None && !std::ranges::contains(type.accepts, true)) return BuildingGroup::Special;
	if (type.medium == sim::Medium::Water || type.hangar_capacity > 0) return BuildingGroup::Fleet;
	if (type.is_house || type.is_market || type.is_road || type.is_bridge || type.resource || type.ticks_per_food > 0 || std::ranges::contains(type.accepts, true)) return BuildingGroup::Town;
	if (type.damage > 0 || type.converts || type.is_wall || type.is_gate) return BuildingGroup::Defense;
	if (trains([](const sim::EntityType& unit) { return unit.medium != sim::Medium::Land; })) return BuildingGroup::Fleet;
	if (trains([](const sim::EntityType& unit) { return unit.damage > 0 && !unit.converts && !unit.is_worker; })) return BuildingGroup::Army;
	return BuildingGroup::Knowledge;
}
} // namespace

void Hud::draw_production(const State& state, Actions& actions)
{
	if (state.selection.empty()) return;
	const sim::Entity& first = state.world.get_entities()[state.selection[0]];
	if (first.player != state.player || first.ticks_to_build > 0) return;
	const sim::Rules& world_rules = state.world.get_rules();
	struct Column
	{
		uint32_t tech;
		std::optional<uint32_t> upgrade;
		BuildingGroup group = BuildingGroup::Army;
	};
	std::vector<Column> columns;
	std::vector<uint32_t> others;
	bool has_buildings = false;
	for (uint32_t i = 0; i < rules.rules.techs.size(); i++)
	{
		const sim::Tech& tech = rules.rules.techs[i];
		if (!state.world.is_available(state.player, i, first.type) || is_own_upgrade(state, i)) continue;
		if (!tech.type)
		{
			others.push_back(i);
			continue;
		}
		const bool is_building = world_rules.types[*tech.type].is_building;
		has_buildings = has_buildings || is_building;
		columns.push_back({.tech = i, .upgrade = std::nullopt, .group = is_building ? find_building_group(world_rules, *tech.type) : BuildingGroup::Army});
	}
	std::ranges::stable_sort(columns, {}, [&](const Column& column) { return std::pair(column.group, rules.get_place(column.tech)); });
	// what upgrades one of the units is above it, and everything else at the right of the screen
	std::erase_if(others, [&](uint32_t tech)
	{
		const auto column = std::ranges::find_if(columns, [&](const Column& c) { return !c.upgrade && std::ranges::contains(rules.rules.techs[tech].upgrades, *rules.rules.techs[c.tech].type, &sim::Upgrade::old_type); });
		if (column == columns.end() || has_buildings) return false;
		column->upgrade = tech;
		return true;
	});
	if (columns.empty() && others.empty()) return;

	// Citizens choose a group with the first key and a building with the second one; buildings have a key for each button.
	const KeyBindings& keys = ui.get_keys();
	if (!has_buildings || group_builder != state.selection[0]) open_group.reset();
	const auto get_group_key = [](BuildingGroup group) { return KeyAction(std::size_t(KeyAction::BuildTown) + std::size_t(group)); };
	bool has_just_opened = false;
	if (has_buildings && !open_group && !state.ignores_keys)
	{
		for (const Column& column : columns)
		{
			if (!keys.was_pressed(get_group_key(column.group))) continue;
			open_group = uint32_t(column.group);
			group_builder = state.selection[0];
			has_just_opened = true;
		}
	}
	std::map<uint32_t, KeyAction> tech_keys;
	const bool has_ability = state.world.get_type(first).skills.ability != sim::Ability::None;
	std::size_t next_key = 0;
	const auto add_key = [&](uint32_t tech)
	{
		// that one uses the ability
		const auto is_taken = [&](KeyAction key) { return has_ability && !has_buildings && keys.get_name(key) == keys.get_name(KeyAction::Ability); };
		while (next_key < button_key_count && is_taken(KeyAction(std::size_t(KeyAction::Button1) + next_key))) next_key++;
		if (next_key < button_key_count) tech_keys.emplace(tech, KeyAction(std::size_t(KeyAction::Button1) + next_key++));
	};
	for (const Column& column : columns)
	{
		if (!has_buildings || open_group == uint32_t(column.group)) add_key(column.tech);
	}
	if (!has_buildings) std::ranges::for_each(others, add_key);
	const auto draw_tech = [&](uint32_t tech, ImVec2 corner, float size, bool is_dimmed)
	{
		const auto key = tech_keys.find(tech);
		State button_state = state;
		// the key that has opened the group isn't for a building
		button_state.ignores_keys = state.ignores_keys || has_just_opened;
		draw_tech_button(button_state, tech, corner, size, actions, key == tech_keys.end() ? std::nullopt : std::optional(key->second), is_dimmed);
	};

	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const float margin = 14.0f * scale;
	const float gap = 6.0f * scale;
	const float bottom = top - 8.0f * scale;
	const ImU32 background = IM_COL32(20, 15, 10, 170);
	float right_width = 0.0f;
	if (!others.empty())
	{
		constexpr std::size_t max_per_line = 7;
		const float icon = 54.0f * scale;
		const std::size_t line_count = (others.size() + max_per_line - 1) / max_per_line;
		const std::size_t line_length = (others.size() + line_count - 1) / line_count;
		const ImVec2 size(float(line_length) * (icon + gap) + gap, float(line_count) * (icon + gap) + gap);
		const ImVec2 start(screen.x - margin - size.x, bottom - size.y);
		right_width = size.x + margin;
		top = std::min(top, start.y);
		begin_window("research", start, size);
		ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2(start.x + size.x, start.y + size.y), background, 6.0f * scale);
		for (std::size_t i = 0; i < others.size(); i++) draw_tech(others[i], ImVec2(start.x + gap + float(i % line_length) * (icon + gap), start.y + gap + float(i / line_length) * (icon + gap)), icon, false);
		ImGui::End();
	}
	if (columns.empty()) return;

	// Buildings have a line for the town and one for the army. Units have more than one only if they don't fit.
	const float max_width = screen.x - 2.0f * margin - right_width;
	const auto split = [&](float icon)
	{
		std::vector<std::span<const Column>> lines;
		const std::size_t line_length = std::size_t(std::max((max_width - gap) / (icon + gap), 1.0f));
		std::span<const Column> rest = columns;
		while (!rest.empty())
		{
			std::size_t count = std::min(line_length, rest.size());
			if (has_buildings && rest[0].group < first_military_group) count = std::size_t(std::ranges::find_if(rest, [](const Column& column) { return column.group >= first_military_group; }) - rest.begin());
			else if (has_buildings) count = rest.size();
			lines.push_back(rest.first(count));
			rest = rest.subspan(count);
		}
		return lines;
	};
	// with some room between the groups
	const float group_gap = 16.0f * scale;
	const auto get_width = [&](std::span<const Column> line, float icon)
	{
		float width = gap;
		for (std::size_t i = 0; i < line.size(); i++) width += icon + gap + (i > 0 && line[i].group != line[i - 1].group ? group_gap : 0.0f);
		return width;
	};
	const auto get_widest = [&](float icon) { return std::ranges::max(split(icon) | std::views::transform([&](std::span<const Column> line) { return get_width(line, icon); })); };
	float icon = 58.0f * scale;
	const float smallest_icon = (has_buildings ? 34.0f : 46.0f) * scale;
	while (icon > smallest_icon && (get_widest(icon) > max_width || (!has_buildings && split(icon).size() > 1))) icon -= scale;
	if (!has_buildings && split(icon).size() > 1) icon = 54.0f * scale;
	const std::vector<std::span<const Column>> lines = split(icon);
	const float upgrade_icon = std::round(icon * 0.8f);
	const auto has_upgrades = [](std::span<const Column> line) { return std::ranges::any_of(line, [](const Column& column) { return column.upgrade.has_value(); }); };
	float height = gap;
	for (const std::span<const Column> line : lines) height += icon + gap + (has_upgrades(line) ? upgrade_icon + gap : 0.0f);
	const ImVec2 size(get_widest(icon), height);
	const ImVec2 start(margin, bottom - height);
	top = std::min(top, start.y);
	begin_window("production", start, size);
	ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2(start.x + size.x, start.y + size.y), background, 6.0f * scale);
	float y = start.y + gap;
	for (const std::span<const Column> line : lines)
	{
		const float icon_y = y + (has_upgrades(line) ? upgrade_icon + gap : 0.0f);
		float x = start.x + gap;
		for (std::size_t i = 0; i < line.size(); i++)
		{
			if (i > 0 && line[i].group != line[i - 1].group)
			{
				const float middle = x + (group_gap - gap) / 2.0f;
				ImGui::GetWindowDrawList()->AddLine(ImVec2(middle, icon_y + icon * 0.15f), ImVec2(middle, icon_y + icon * 0.85f), IM_COL32(170, 140, 90, 150), 2.0f * scale);
				x += group_gap;
			}
			if (line[i].upgrade) draw_tech_button(state, *line[i].upgrade, ImVec2(x + (icon - upgrade_icon) / 2.0f, y), upgrade_icon, actions);
			draw_tech(line[i].tech, ImVec2(x, icon_y), icon, has_buildings && open_group && open_group != uint32_t(line[i].group));
			// at the first one of a group
			if (has_buildings && !open_group && (i == 0 || line[i].group != line[i - 1].group)) draw_key(get_group_key(line[i].group), ImVec2(x, icon_y), icon);
			x += icon + gap;
		}
		y = icon_y + icon + gap;
	}
	ImGui::End();
	if (actions.building_tech) open_group.reset();
}

void Hud::draw_upgrade_arrow(ImVec2 corner, float size) const
{
	// in the corner
	const float arrow = size * 0.17f;
	const ImVec2 center(corner.x + size - arrow * 1.6f, corner.y + arrow * 1.7f);
	ImDrawList* const list = ImGui::GetWindowDrawList();
	list->AddCircleFilled(center, arrow * 1.35f, IM_COL32(20, 15, 10, 220));
	list->AddTriangleFilled(ImVec2(center.x - arrow * 0.85f, center.y + arrow * 0.05f), ImVec2(center.x, center.y - arrow), ImVec2(center.x + arrow * 0.85f, center.y + arrow * 0.05f), bonus_color);
	list->AddRectFilled(ImVec2(center.x - arrow * 0.35f, center.y), ImVec2(center.x + arrow * 0.35f, center.y + arrow * 0.85f), bonus_color);
}

void Hud::draw_key(KeyAction action, ImVec2 corner, float size) const
{
	const std::string name = ui.get_keys().get_name(action);
	// there is no room for long ones
	if (name.empty() || name.size() > 3) return;
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const float font_size = std::max(ImGui::GetFontSize() * 0.8f, 11.0f);
	const ImVec2 text_size = ImGui::GetFont()->CalcTextSizeA(font_size, size * 2.0f, 0.0f, name.c_str());
	const ImVec2 end(corner.x + text_size.x + 7.0f, corner.y + text_size.y + 2.0f);
	list->AddRectFilled(ImVec2(corner.x + 1.0f, corner.y + 1.0f), end, IM_COL32(20, 15, 10, 215), 3.0f);
	list->AddText(ImGui::GetFont(), font_size, ImVec2(corner.x + 4.0f, corner.y + 1.0f), IM_COL32(255, 226, 150, 255), name.c_str());
}

void Hud::draw_costs(const State& state, const sim::Resources& costs) const
{
	const sim::Resources& available = state.world.get_players()[state.player].resources;
	// gold and iron can replace each other for some
	const bool can_pay = state.world.can_afford(state.player, costs);
	bool is_first = true;
	for (std::size_t i = 0; i < sim::resource_count; i++)
	{
		if (costs[i] == 0) continue;
		if (!std::exchange(is_first, false))
		{
			ImGui::SameLine(0.0f, 0.0f);
			ImGui::TextUnformatted(", ");
			ImGui::SameLine(0.0f, 0.0f);
		}
		const std::string text = std::format("{} {}", costs[i], resource_names[i]);
		ImGui::PushStyleColor(ImGuiCol_Text, !can_pay && costs[i] > available[i] ? missing_color : text_color);
		ImGui::TextUnformatted(text.c_str());
		ImGui::PopStyleColor();
	}
}

bool Hud::is_in_progress(const State& state, uint32_t tech_index) const
{
	if (rules.rules.techs[tech_index].type) return false;
	return std::ranges::any_of(state.world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == state.player && std::ranges::contains(entity.queue, tech_index); });
}

void Hud::draw_tech_tooltip(const State& state, uint32_t tech_index) const
{
	const sim::Tech& tech = rules.rules.techs[tech_index];
	const std::optional<uint32_t> created_type = state.world.get_created_type(state.player, tech);
	ImGui::BeginTooltip();
	ImGui::TextUnformatted((created_type != tech.type ? get_type_name(*created_type) : get_tech_name(tech_index)).c_str());
	const sim::Resources costs = state.world.get_costs(state.player, tech);
	draw_costs(state, costs);
	if (std::ranges::any_of(costs, [](uint32_t cost) { return cost > 0; }))
	{
		ImGui::SameLine(0.0f, 0.0f);
		ImGui::TextUnformatted(", ");
		ImGui::SameLine(0.0f, 0.0f);
	}
	ImGui::Text("%u seconds", state.world.get_ticks(state.player, tech, state.world.get_entities()[state.selection[0]].type) / uint32_t(sim::ticks_per_second));
	if (const uint32_t population = tech.type ? rules.rules.types[*tech.type].population : 0; population > 0)
	{
		const sim::Player& player = state.world.get_players()[state.player];
		const uint32_t max_population = state.world.get_max_population(state.player);
		const bool has_room = player.population + population <= max_population;
		ImGui::PushStyleColor(ImGuiCol_Text, has_room ? text_color : missing_color);
		ImGui::TextUnformatted(has_room ? std::format("{} population", population).c_str() : std::format("{} population, but the limit of {} is reached", population, max_population).c_str());
		ImGui::PopStyleColor();
	}
	if (const std::string text = describe_tech(state, tech_index); !text.empty()) ImGui::TextUnformatted(text.c_str());
	if (is_in_progress(state, tech_index)) ImGui::TextUnformatted("Already in progress");
	ImGui::EndTooltip();
}

void Hud::draw_tech_button(const State& state, uint32_t tech_index, ImVec2 corner, float size, Actions& actions, std::optional<KeyAction> key, bool is_dimmed)
{
	const sim::Tech& tech = rules.rules.techs[tech_index];
	const sim::Entity& first = state.world.get_entities()[state.selection[0]];
	const uint32_t epoch = get_epoch(state, first);
	const sim::Resources costs = state.world.get_costs(state.player, tech);
	const bool is_affordable = state.world.can_afford(state.player, costs);
	ImGui::SetCursorScreenPos(corner);
	const std::optional<UiImage> icon = find_icon(tech_index, epoch);
	bool is_pressed = draw_icon_button(std::format("tech{}", tech_index).c_str(), icon, icon ? "" : get_tech_name(tech_index), size, is_affordable);
	const bool is_hovered = ImGui::IsItemHovered();
	bool is_clicked = ImGui::IsItemClicked();
	if (is_upgrade(tech_index)) draw_upgrade_arrow(corner, size);
	// what can only be done once can't be ordered again
	const bool is_ordered = is_in_progress(state, tech_index);
	if (is_dimmed || is_ordered) ImGui::GetWindowDrawList()->AddRectFilled(corner, ImVec2(corner.x + size, corner.y + size), IM_COL32(20, 15, 10, 170), 4.0f);
	if (key) draw_key(*key, corner, size);
	if (key && !state.ignores_keys && ui.get_keys().was_pressed(*key))
	{
		is_clicked = true;
		is_pressed = is_affordable;
	}
	if (is_hovered) draw_tech_tooltip(state, tech_index);
	if (is_clicked && is_ordered)
	{
		actions.message = "It is already in progress";
		return;
	}
	if (is_clicked && !is_affordable) actions.message = describe_missing(state.world.get_players()[state.player].resources, costs);
	if (!is_pressed) return;
	if (tech.type && rules.rules.types[*tech.type].is_building)
	{
		actions.building_tech = tech_index;
		return;
	}
	const std::span<const sim::Entity> entities = state.world.get_entities();
	if (is_ordered) return;
	// shared among the selected buildings of this kind, the shortest queue first
	std::map<sim::EntityId, std::size_t> queue_lengths;
	for (const sim::EntityId id : state.selection)
	{
		if (entities[id].type == first.type && entities[id].ticks_to_build == 0) queue_lengths[id] = entities[id].queue.size();
	}
	constexpr int added_with_shift = 5;
	const int count = tech.type && !rules.rules.types[*tech.type].is_unique && ui.get_keys().is_down(KeyAction::Add) ? added_with_shift : 1;
	sim::Resources total{};
	for (int i = 0; i < count && !queue_lengths.empty(); i++)
	{
		for (std::size_t j = 0; j < sim::resource_count; j++) total[j] += costs[j];
		if (!state.world.can_afford(state.player, total)) break;
		const auto best = std::ranges::min_element(queue_lengths, {}, [](const auto& entry) { return entry.second; });
		if (best->second >= sim::max_queue_length)
		{
			actions.message = "The queue is full";
			break;
		}
		best->second++;
		actions.commands.push_back(sim::TrainCommand{.player = state.player, .building = best->first, .tech = tech_index});
	}
	const uint32_t population = tech.type ? rules.rules.types[*tech.type].population : 0;
	if (population > 0 && state.world.get_players()[state.player].population + population > state.world.get_max_population(state.player)) actions.message = "The population limit is reached";
}

bool Hud::has_stance(const State& state, sim::EntityId id)
{
	const sim::Entity& entity = state.world.get_entities()[id];
	const sim::EntityType& type = state.world.get_type(entity);
	return entity.player == state.player && type.speed > sim::Fixed() && !type.is_plane && !type.is_worker && type.damage > 0;
}

float Hud::draw_stances(const State& state, ImVec2 position, Actions& actions)
{
	struct Choice
	{
		sim::Stance stance;
		const char* picture;
		KeyAction key;
		const char* name;
		const char* description;
	};
	// the one that holds its position is among the orders
	constexpr std::array<Choice, sim::stance_count - 1> choices{{
		{sim::Stance::Aggressive, "textures/ub_aggressive", KeyAction::Aggressive, "Aggressive", "Goes after every enemy that it sees"},
		{sim::Stance::Guard, "textures/ub_defend", KeyAction::Guard, "Defensive", "Fights around its place and returns to it"},
		{sim::Stance::Peaceful, "textures/ub_scout", KeyAction::Peaceful, "Peaceful", "Only attacks when it is ordered to"}
	}};
	const float scale = Ui::get_scale();
	const float size = stance_icon_size * scale;
	for (const Choice& choice : choices)
	{
		const bool is_active = std::ranges::any_of(state.selection, [&](sim::EntityId id) { return has_stance(state, id) && state.world.get_entities()[id].stance == choice.stance; });
		ImGui::SetCursorScreenPos(position);
		if (draw_icon_button(choice.picture, ui.find_image(std::string(choice.picture) + (is_active ? "_down" : "_up")), std::format("{}{}\n{}", choice.name, describe_key(choice.key), choice.description), size, true)) actions.commands.push_back(sim::StanceCommand{.player = state.player, .entities = {state.selection.begin(), state.selection.end()}, .stance = choice.stance});
		if (is_active) ImGui::GetWindowDrawList()->AddRect(position, ImVec2(position.x + size, position.y + size), IM_COL32(255, 220, 130, 255), 4.0f, 0, 3.0f);
		position.x += size + 4.0f * scale;
	}
	return position.x;
}

void Hud::draw_improvements(const State& state, ImVec2 position, ImVec2 size, Actions& actions)
{
	const uint32_t type = state.world.get_entities()[state.selection[0]].type;
	const std::optional<uint32_t>& improvement = rules.rules.types[type].improvement;
	std::vector<uint32_t> upgrades;
	for (uint32_t i = 0; i < rules.rules.techs.size(); i++)
	{
		if (is_own_upgrade(state, i) && state.world.is_available(state.player, i, type)) upgrades.push_back(i);
	}
	const int count = int(upgrades.size()) + (improvement ? int(std::ranges::count_if(rules.rules.improvements[*improvement].gains, [](uint32_t gain) { return gain > 0; })) : 0);
	if (count == 0) return;
	const float scale = Ui::get_scale();
	const float gap = 6.0f * scale;
	// as large as they fit
	float icon_size = improvement_icon_size * scale;
	const auto get_columns = [&](float icon) { return std::max(int((size.x + gap) / (icon + gap)), 1); };
	const auto get_row_count = [&](float icon) { return (count + get_columns(icon) - 1) / get_columns(icon); };
	while (icon_size > 30.0f * scale && float(get_row_count(icon_size)) * (icon_size + gap) - gap > size.y) icon_size -= scale;
	const float step = icon_size + gap;
	const int columns = get_columns(icon_size);
	position.y += size.y - float(get_row_count(icon_size)) * step + gap;
	int index = 0;
	for (const uint32_t upgrade : upgrades)
	{
		draw_tech_button(state, upgrade, ImVec2(position.x + float(index % columns) * step, position.y + float(index / columns) * step), icon_size, actions);
		index++;
	}
	if (!improvement) return;
	const std::map<uint32_t, std::array<uint8_t, sim::stat_count>>& all_levels = state.world.get_players()[state.player].improvement_levels;
	const auto levels = all_levels.find(type);
	for (std::size_t stat = 0; stat < sim::stat_count; stat++)
	{
		const uint32_t gain = rules.rules.improvements[*improvement].gains[stat];
		if (gain == 0) continue;
		const std::optional<sim::Resources> costs = state.world.get_improvement_costs(state.player, type, stat);
		const sim::EntityType& current = state.world.get_type(state.player, type);
		const uint32_t gained = gain * (levels == all_levels.end() ? 0u : levels->second[stat]);
		std::string text = std::format("{}: {}{}{}", stat_names[stat], format_stat(current, stat), sim::Stat(stat) == sim::Stat::Training ? " %" : "", gained > 0 ? std::format(" (improved by {} %)", gained) : "");
		const ImVec2 corner(position.x + float(index % columns) * step, position.y + float(index / columns) * step);
		ImGui::SetCursorScreenPos(corner);
		index++;
		const bool is_enabled = costs && state.world.can_afford(state.player, *costs);
		// its picture is drawn on top, with its shape kept
		const bool is_pressed = draw_icon_button(std::format("stat{}", stat).c_str(), UiImage(), "", icon_size, is_enabled);
		if (ImGui::IsItemHovered())
		{
			ImGui::BeginTooltip();
			ImGui::TextUnformatted(text.c_str());
			ImGui::TextUnformatted(costs ? std::format("Improve by {} % for ", gain).c_str() : "Can't be improved further");
			if (costs)
			{
				ImGui::SameLine(0.0f, 0.0f);
				draw_costs(state, *costs);
			}
			ImGui::EndTooltip();
		}
		const bool is_clicked = ImGui::IsItemClicked();
		ImDrawList* const list = ImGui::GetWindowDrawList();
		draw_stat_icon(list, stat, current, ImVec2(corner.x + 5.0f * scale, corner.y + 3.0f * scale), icon_size - 10.0f * scale);
		if (!is_enabled) list->AddRectFilled(ImVec2(corner.x + 2.0f, corner.y + 2.0f), ImVec2(corner.x + icon_size - 2.0f, corner.y + icon_size - 2.0f), IM_COL32(20, 15, 10, 130), 4.0f);
		if (gained > 0)
		{
			const std::string gained_text = std::format("+{} %", gained);
			const ImVec2 text_size = ImGui::CalcTextSize(gained_text.c_str());
			const ImVec2 place(corner.x + icon_size - text_size.x - 4.0f * scale, corner.y + icon_size - text_size.y - 1.0f * scale);
			list->AddRectFilled(ImVec2(place.x - 3.0f, place.y), ImVec2(place.x + text_size.x + 2.0f, place.y + text_size.y), IM_COL32(20, 15, 10, 200), 3.0f);
			list->AddText(place, bonus_color, gained_text.c_str());
		}
		if (is_pressed) actions.commands.push_back(sim::ImproveCommand{.player = state.player, .type = type, .stat = uint32_t(stat)});
		else if (costs && is_clicked && !state.world.can_afford(state.player, *costs)) actions.message = describe_missing(state.world.get_players()[state.player].resources, *costs);
	}
}

UiImage Hud::get_stat_picture(std::size_t stat, const sim::EntityType& type)
{
	if (ui.get_data().second_game)
	{
		// it has none for armor
		const std::array<const char*, 4> names{"spr_game_unitinfo_icon_attack", ui.get_data().second_game->is_third() ? "icon_upg_hitpoints" : "icon_unitpwr_healGroup", "spr_game_unitinfo_icon_speed", "spr_game_unitinfo_icon_range"};
		return stat < names.size() ? ui.find_image(names[stat]).value_or(UiImage{}) : UiImage{};
	}
	const bool drives = type.fires_on_the_move || type.is_plane || type.medium != sim::Medium::Land;
	const PictureArea& area = sim::Stat(stat) == sim::Stat::Speed && drives ? vehicle_speed_area : stat_areas[stat];
	constexpr float page_size = 256.0f;
	const std::optional<UiImage> page = ui.find_image(std::format("textures/unit improvements_{:02}", area.page));
	if (!page) return {};
	return {.texture = page->texture, .first = ImVec2(area.x / page_size, area.y / page_size), .second = ImVec2((area.x + area.width) / page_size, (area.y + area.height) / page_size)};
}

// as large as it fits, without stretching it
void Hud::draw_stat_icon(ImDrawList* list, std::size_t stat, const sim::EntityType& type, ImVec2 position, float size)
{
	if (sim::Stat(stat) == sim::Stat::Training)
	{
		// the game has no picture for it, so this is a clock
		const ImVec2 center(position.x + size / 2.0f, position.y + size / 2.0f);
		const float radius = size * 0.42f;
		list->AddCircleFilled(center, radius, IM_COL32(236, 226, 200, 255));
		list->AddCircle(center, radius, IM_COL32(176, 128, 52, 255), 0, size * 0.09f);
		for (int i = 0; i < 12; i++)
		{
			const ImVec2 way(std::sin(float(i) * 0.5236f), -std::cos(float(i) * 0.5236f));
			list->AddCircleFilled(ImVec2(center.x + way.x * radius * 0.76f, center.y + way.y * radius * 0.76f), size * (i % 3 == 0 ? 0.03f : 0.016f), IM_COL32(60, 40, 25, 255));
		}
		list->AddLine(center, ImVec2(center.x, center.y - radius * 0.66f), IM_COL32(60, 40, 25, 255), size * 0.06f);
		list->AddLine(center, ImVec2(center.x + radius * 0.42f, center.y + radius * 0.24f), IM_COL32(60, 40, 25, 255), size * 0.07f);
		return;
	}
	const UiImage image = get_stat_picture(stat, type);
	if (image.texture == 0) return;
	const float width = image.second.x - image.first.x;
	const float height = image.second.y - image.first.y;
	const float factor = size / std::max(width, height);
	const ImVec2 first(position.x + (size - width * factor) / 2.0f, position.y + (size - height * factor) / 2.0f);
	list->AddImage(image.texture, first, ImVec2(first.x + width * factor, first.y + height * factor), image.first, image.second);
}

void Hud::draw_stats(const State& state, const sim::Entity& entity, ImVec2 position, float width, bool is_short)
{
	const sim::EntityType& type = state.world.get_type(entity);
	const sim::EntityType& usual_type = rules.rules.types[entity.type];
	const float scale = Ui::get_scale();
	const float icon = 27.0f * scale;
	const float row_height = 32.0f * scale;
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const float start = position.x;
	const auto draw = [&](std::size_t stat, const std::string& note)
	{
		const std::string value = format_stat(type, stat);
		const std::string usual_value = format_stat(usual_type, stat);
		const float gain = std::strtof(value.c_str(), nullptr) - std::strtof(usual_value.c_str(), nullptr);
		std::string bonus;
		if (gain > 0.04f)
		{
			bonus = std::format(" (+{:.1f}", gain);
			if (bonus.ends_with(".0")) bonus.resize(bonus.size() - 2);
			bonus += ")";
		}
		const float value_width = ImGui::CalcTextSize(value.c_str()).x;
		const float end = position.x + icon + 5.0f * scale + value_width + ImGui::CalcTextSize(bonus.c_str()).x;
		draw_stat_icon(list, stat, type, position, icon);
		const float text_y = position.y + (icon - ImGui::GetTextLineHeight()) / 2.0f;
		list->AddText(ImVec2(position.x + icon + 5.0f * scale, text_y), text_color, value.c_str());
		list->AddText(ImVec2(position.x + icon + 5.0f * scale + value_width, text_y), bonus_color, bonus.c_str());
		if (ImGui::IsMouseHoveringRect(position, ImVec2(end, position.y + icon))) ImGui::SetTooltip("%s: %s%s%s", stat_names[stat], value.c_str(), bonus.c_str(), note.c_str());
		position.x = std::max(end + 14.0f * scale, position.x + 78.0f * scale);
	};
	const bool attacks = type.damage > 0;
	if (attacks)
	{
		std::string note = std::format("\nEvery {:.1f} seconds", float(type.ticks_between_attacks) / float(sim::ticks_per_second));
		if (type.splash_radius > sim::Fixed()) note += "\nHits everybody around its target, but can be dodged";
		draw(std::size_t(sim::Stat::Damage), note);
	}
	if (attacks || type.converts) draw(std::size_t(sim::Stat::Range), std::format("\nSees {:.0f} cells far", to_float(type.sight_range)));
	if (type.speed > sim::Fixed()) draw(std::size_t(sim::Stat::Speed), " cells per second");
	const auto has_armor = [&](std::size_t weapon) { return type.armor[weapon] > 0; };
	// in the same row if there is nothing else
	if (position.x > start && !is_short)
	{
		position.x = start;
		position.y += row_height;
	}
	for (std::size_t weapon = 0; weapon < sim::weapon_count; weapon++)
	{
		if (has_armor(weapon) && position.x + 70.0f * scale < start + width) draw(std::size_t(sim::Stat::Armor) + weapon, "\nTakes that much of each hit away");
	}
	if (is_short) return;
	position = ImVec2(start, position.y + row_height);
	const Matchups matchups = find_matchups(ui.get_data(), rules, entity.type, get_epoch(state, entity));
	list->PushClipRect(position, ImVec2(start + width - 8.0f * scale, position.y + 60.0f * scale), true);
	list->AddText(position, dim_text_color, describe_matchups(matchups).c_str());
	list->PopClipRect();
}

bool Hud::draw_text_button(const char* label, ImVec2 position, const char* description)
{
	const float scale = Ui::get_scale();
	ImGui::SetCursorScreenPos(position);
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(145, 105, 52, 255));
	const bool is_pressed = ImGui::Button(label, ImVec2(150.0f * scale, 44.0f * scale));
	ImGui::PopStyleColor(2);
	if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", description);
	return is_pressed;
}

std::optional<UiImage> Hud::find_icon(uint32_t tech, uint32_t epoch)
{
	const std::optional<uint32_t>& type = rules.rules.techs[tech].type;
	if (is_upgrade(tech))
	{
		// that of walls, towers and gates has its own
		const std::vector<sim::Upgrade>& upgrades = rules.rules.techs[tech].upgrades;
		if (const std::optional<UiImage> image = upgrades.size() == 1 ? find_type_icon(upgrades[0].new_type, epoch) : std::nullopt) return image;
	}
	return ui.find_image(find_picture(type, epoch, rules.techs[tech]->button_id));
}

std::optional<UiImage> Hud::find_type_icon(uint32_t type, uint32_t epoch)
{
	return ui.find_image(find_type_picture(type, epoch));
}

std::string Hud::find_type_picture(uint32_t type, uint32_t epoch) const
{
	const auto tech = std::ranges::find(rules.rules.techs, std::optional(type), &sim::Tech::type);
	return find_picture(type, epoch, tech == rules.rules.techs.end() ? std::nullopt : std::optional(rules.techs[std::size_t(tech - rules.rules.techs.begin())]->button_id));
}

std::string Hud::find_picture(std::optional<uint32_t> type, uint32_t epoch, std::optional<uint32_t> usual_button) const
{
	// gates have the button of the wall
	if (type && rules.rules.types[*type].is_gate && !ui.get_data().second_game) return "textures/but_gate";
	// its own button has no picture
	if (type && rules.rules.types[*type].ticks_per_food > 0) return "textures/but_farm_15t";
	const std::vector<formats::ButtonEntry>& buttons = ui.get_data().buttons;
	const std::optional<uint32_t> new_button = type ? find_new_button(*type, epoch) : std::nullopt;
	if (const std::optional<uint32_t> id = new_button ? new_button : usual_button)
	{
		const auto button = std::ranges::find(buttons, *id, &formats::ButtonEntry::id);
		if (button != buttons.end() && !button->texture_path.empty() && !button->texture_path.contains(placeholder_icon)) return button->texture_path;
	}
	return type ? find_named_icon(*type) : std::string();
}

std::optional<uint32_t> Hud::find_new_button(uint32_t type, uint32_t epoch) const
{
	const GameData& data = ui.get_data();
	const GameData::EpochChanges* const changes = type < data.objects.size() ? data.find_changes(data.objects[type], epoch) : nullptr;
	return changes ? changes->button_id : std::nullopt;
}

// Some buildings only have theirs in a button that is named after them.
std::string Hud::find_named_icon(uint32_t type) const
{
	const std::vector<formats::ObjectEntry>& objects = ui.get_data().objects;
	if (type >= objects.size()) return {};
	std::string_view name = objects[type].name;
	if (name.starts_with("b ")) name.remove_prefix(std::min(name.find_first_not_of(' ', 1), name.size()));
	for (const formats::ButtonEntry& button : ui.get_data().buttons)
	{
		if (button.name != "z" + std::string(name) && button.name != std::string(name) + " - Paleo") continue;
		if (!button.texture_path.contains(placeholder_icon)) return button.texture_path;
	}
	return {};
}

bool Hud::draw_icon_button(const char* id, const std::optional<UiImage>& image, const std::string& name, float size, bool is_enabled)
{
	const ImVec2 position = ImGui::GetCursorScreenPos();
	const bool is_pressed = ImGui::InvisibleButton(id, ImVec2(size, size));
	const bool is_hovered = ImGui::IsItemHovered();
	const ImVec2 end(position.x + size, position.y + size);
	ImDrawList* const list = ImGui::GetWindowDrawList();
	list->AddRectFilled(position, end, IM_COL32(35, 28, 20, 255), 4.0f);
	const float inset = ImGui::IsItemActive() ? 4.0f : 2.0f;
	const ImU32 tint = is_enabled ? IM_COL32(255, 255, 255, 255) : IM_COL32(110, 100, 100, 255);
	// one without a texture is drawn by the caller
	if (image && image->texture != 0) list->AddImage(image->texture, ImVec2(position.x + inset, position.y + inset), ImVec2(end.x - inset, end.y - inset), image->first, image->second, tint);
	else if (!image)
	{
		list->PushClipRect(position, end, true);
		// the rest is in the tooltip
		const std::string_view title = std::string_view(name).substr(0, name.find('\n'));
		list->AddText(ImGui::GetFont(), std::max(ImGui::GetFontSize() * 0.85f, 12.0f), ImVec2(position.x + 5.0f, position.y + 4.0f), is_enabled ? text_color : disabled_text_color, title.data(), title.data() + title.size(), size - 8.0f);
		list->PopClipRect();
	}
	list->AddRect(position, end, is_hovered ? IM_COL32(255, 220, 130, 255) : IM_COL32(120, 95, 60, 255), 4.0f, 0, 2.0f);
	if (is_hovered && !name.empty()) ImGui::SetTooltip("%s", name.c_str());
	return is_pressed && is_enabled;
}

std::string Hud::describe_tech(const State& state, uint32_t tech_index) const
{
	const sim::Tech& tech = rules.rules.techs[tech_index];
	const uint32_t epoch = state.world.get_players()[state.player].epoch;
	std::string text;
	if (tech.research)
	{
		const std::string description = get_research_text(tech_index);
		const std::size_t start = description.find_first_not_of(' ', std::min(description.find(':'), description.size() - 1) + 1);
		if (start != std::string::npos) text += description.substr(start);
	}
	const auto add = [&](const std::string& part) { text += part.empty() ? "" : (text.empty() ? "\n" : "\n\n") + part; };
	if (tech.type)
	{
		const sim::EntityType& type = state.world.get_type(state.player, *tech.type);
		// how strong a building is matters less
		if (type.speed > sim::Fixed() || type.damage > 0)
		{
			add(describe_stats(type, nullptr));
			add(describe_matchups(find_matchups(ui.get_data(), rules, *tech.type, epoch)));
		}
	}
	for (const sim::Upgrade& upgrade : tech.upgrades)
	{
		const std::string title = tech.upgrades.size() > 1 ? get_type_name(upgrade.new_type) + "\n" : "";
		add(title + describe_stats(state.world.get_type(state.player, upgrade.new_type), &state.world.get_type(state.player, upgrade.old_type)));
	}
	return text;
}

std::string Hud::get_tech_name(uint32_t tech) const
{
	const std::optional<uint32_t>& type = rules.rules.techs[tech].type;
	if (const std::vector<sim::Upgrade>& upgrades = rules.rules.techs[tech].upgrades; !upgrades.empty())
	{
		std::string text;
		for (const sim::Upgrade& upgrade : upgrades) text += std::format("{}Upgrade {} to {}", text.empty() ? "" : "\n", get_type_name(upgrade.old_type), get_type_name(upgrade.new_type));
		return text;
	}
	if (rules.rules.techs[tech].research)
	{
		// such as "Pharmacy: +1 Citizen Speed"
		const std::string text = get_research_text(tech);
		return text.substr(0, text.find(':'));
	}
	return type ? get_type_name(*type) : std::format("Advance to: {}", ui.get_data().get_epoch_name(rules.rules.techs[tech].first_epoch + 1));
}

std::string Hud::get_research_text(uint32_t tech) const
{
	return ui.get_data().get_text(rules.techs[tech]->description_string_id, rules.techs[tech]->name);
}

std::string Hud::describe_key(KeyAction action) const
{
	const std::string name = ui.get_keys().get_name(action);
	return name.empty() ? "" : " (" + name + ")";
}

std::string Hud::get_type_name(uint32_t type) const
{
	const GameData& data = ui.get_data();
	return type < data.objects.size() ? data.get_name(data.objects[type]) : "?";
}
} // namespace app
