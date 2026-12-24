#include "app/statistics_window.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <numeric>
#include <string_view>

#include "app/map_assets.hpp"

namespace app
{
namespace
{
constexpr ImU32 text_color = IM_COL32(240, 230, 210, 255);
constexpr ImU32 dim_color = IM_COL32(170, 155, 130, 255);
constexpr ImU32 best_color = IM_COL32(255, 214, 110, 255);
constexpr ImU32 grid_color = IM_COL32(255, 235, 200, 28);
constexpr ImU32 surface_color = IM_COL32(20, 15, 10, 255);

// such as 12,345
std::string format_number(uint64_t value)
{
	std::string text = std::to_string(value);
	for (std::size_t i = text.size(); i > 3; i -= 3) text.insert(i - 3, ",");
	return text;
}

std::string format_time(uint64_t ticks)
{
	const uint64_t seconds = ticks / sim::ticks_per_second;
	if (seconds >= 3600) return std::format("{}:{:02}:{:02}", seconds / 3600, seconds / 60 % 60, seconds % 60);
	return std::format("{}:{:02}", seconds / 60, seconds % 60);
}

// the dark ones can't be seen on a dark window
ImU32 get_line_color(glm::vec3 color)
{
	constexpr float min_brightness = 0.42f;
	const float brightness = 0.3f * color.x + 0.59f * color.y + 0.11f * color.z;
	if (brightness < min_brightness)
	{
		const float part = (min_brightness - brightness) / (1.0f - brightness);
		color += (glm::vec3(1.0f) - color) * part;
	}
	return ImGui::ColorConvertFloat4ToU32(ImVec4(color.x, color.y, color.z, 1.0f));
}

// 1, 2 or 5 times a power of ten, so that there are at most that many steps
uint64_t find_step(uint64_t largest, uint64_t max_step_count)
{
	for (uint64_t power = 1;; power *= 10)
	{
		for (const uint64_t factor : {1, 2, 5})
		{
			if (factor * power * max_step_count >= largest) return factor * power;
		}
	}
}

// whole minutes
uint64_t find_time_step(uint64_t ticks)
{
	constexpr uint64_t max_step_count = 10;
	constexpr uint64_t minute = 60 * sim::ticks_per_second;
	for (const uint64_t minutes : {1, 2, 5, 10, 15, 30})
	{
		if (minutes * minute * max_step_count >= ticks) return minutes * minute;
	}
	const uint64_t hour = 60 * minute;
	return hour * std::max<uint64_t>(1, (ticks + max_step_count * hour - 1) / (max_step_count * hour));
}

void draw_text(ImDrawList* list, ImVec2 position, ImVec2 alignment, ImU32 color, const std::string& text)
{
	const ImVec2 size = ImGui::CalcTextSize(text.c_str());
	list->AddText(ImVec2(std::round(position.x - alignment.x * size.x), std::round(position.y - alignment.y * size.y)), color, text.c_str());
}

void draw_time_axis(ImDrawList* list, ImVec2 lower, ImVec2 upper, uint64_t ticks, float scale)
{
	const uint64_t step = find_time_step(ticks);
	for (uint64_t tick = 0; tick <= ticks; tick += step)
	{
		const float x = lower.x + (upper.x - lower.x) * float(double(tick) / double(ticks));
		list->AddLine(ImVec2(x, lower.y), ImVec2(x, upper.y), grid_color);
		draw_text(list, ImVec2(x, upper.y + 6.0f * scale), ImVec2(0.5f, 0.0f), dim_color, format_time(tick));
	}
}
} // namespace

std::vector<StatisticsWindow::Row> StatisticsWindow::find_rows(const State& state) const
{
	const std::span<const sim::Player> players = state.world.get_players();
	std::vector<Row> rows;
	for (std::size_t i = 1; i < players.size() && i < state.names.size(); i++)
	{
		const auto is_active = [](const sim::Statistics::Sample& sample) { return sample.soldiers > 0 || sample.workers > 0; };
		if (state.is_mission && std::ranges::none_of(players[i].statistics.samples, is_active)) continue;
		rows.push_back({.player = sim::PlayerId(i), .name = state.names[i], .color = get_line_color(get_player_color(ui.get_data(), state.colors, uint32_t(i)))});
	}
	std::ranges::stable_sort(rows, {}, [&](const Row& row) { return players[row.player].team; });
	return rows;
}

void StatisticsWindow::draw(const State& state)
{
	if (!is_shown) return;
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 size(std::min(1560.0f * scale, screen.x * 0.98f), 960.0f * scale);
	const float margin = 34.0f * scale;
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y / 2.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 248));
	ImGui::PushStyleColor(ImGuiCol_Text, text_color);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(margin, 24.0f * scale));
	ImGui::Begin("statistics", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	const std::vector<Row> rows = find_rows(state);

	ImGui::PushFont(ui.get_title_font());
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "Statistics");
	const std::string time = format_time(state.world.get_tick_count());
	ImGui::SameLine(size.x - margin - ImGui::CalcTextSize(time.c_str()).x);
	ImGui::TextUnformatted(time.c_str());
	ImGui::PopFont();

	ImGui::PushFont(ui.get_text_font());
	ImGui::Dummy(ImVec2(0.0f, 4.0f * scale));
	draw_table(state, rows);
	ImGui::Dummy(ImVec2(0.0f, 10.0f * scale));
	draw_graph_buttons();
	ImGui::Dummy(ImVec2(0.0f, 4.0f * scale));
	const ImVec2 button(300.0f * scale, 72.0f * scale);
	const ImVec2 graph_size(size.x - 2.0f * margin, size.y - ImGui::GetCursorPosY() - button.y - 40.0f * scale);
	if (graph == Graph::Epochs) draw_epochs(state, rows, graph_size);
	else draw_lines(state, rows, graph_size);
	ImGui::PopFont();

	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(size.x - margin - button.x, size.y - button.y - 20.0f * scale));
	if (ui.draw_button("Close", button)) is_shown = false;
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor(2);
}

void StatisticsWindow::draw_table(const State& state, std::span<const Row> rows)
{
	struct Column
	{
		const char* name;
		// above it and those that follow without one
		const char* group;
		// of a resource, instead of the name
		std::optional<std::size_t> icon;
		std::function<uint64_t(const sim::Statistics&)> get;
		// losing the most isn't an achievement
		bool has_best = true;
	};
	std::vector<Column> columns{
		{"Trained", "Units", std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.units_trained); }},
		{"Killed", nullptr, std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.units_killed); }},
		{"Lost", nullptr, std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.units_lost); }, false},
		{"Army", nullptr, std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.largest_army); }},
		{"Built", "Buildings", std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.buildings_built); }},
		{"Destroyed", nullptr, std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.buildings_destroyed); }},
		{"Lost", nullptr, std::nullopt, [](const sim::Statistics& statistics) { return uint64_t(statistics.buildings_lost); }, false}};
	constexpr std::array<const char*, sim::resource_count> column_names{"Food", "Wood", "Stone", "Gold", "Iron", "Tin", "Saltpeter", "Oil", "Uranium"};
	for (std::size_t i = 0; i < state.world.get_rules().resource_count; i++) columns.push_back({column_names[i], i == 0 ? "Gathered" : nullptr, i, [i](const sim::Statistics& statistics) { return statistics.gathered[i]; }});
	columns.push_back({"Total", nullptr, std::nullopt, [](const sim::Statistics& statistics) { return std::accumulate(statistics.gathered.begin(), statistics.gathered.end(), uint64_t(0)); }});

	const float scale = Ui::get_scale();
	const std::span<const sim::Player> players = state.world.get_players();
	const float row_height = 34.0f * scale;
	const auto draw_right = [](ImU32 color, const std::string& text)
	{
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text.c_str()).x));
		ImGui::PushStyleColor(ImGuiCol_Text, color);
		ImGui::TextUnformatted(text.c_str());
		ImGui::PopStyleColor();
	};
	ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, IM_COL32(255, 235, 200, 12));
	ImGui::PushStyleColor(ImGuiCol_TableRowBg, IM_COL32(0, 0, 0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8.0f * scale, 5.0f * scale));
	if (ImGui::BeginTable("table", int(columns.size()) + 1, ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("player", ImGuiTableColumnFlags_WidthStretch, 4.4f);
		for (std::size_t i = 0; i < columns.size(); i++) ImGui::TableSetupColumn(std::to_string(i).c_str(), ImGuiTableColumnFlags_WidthStretch, columns[i].icon || i + 1 == columns.size() ? 1.05f : 1.0f);
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		for (const Column& column : columns)
		{
			ImGui::TableNextColumn();
			if (column.group) draw_right(IM_COL32(255, 224, 153, 255), column.group);
		}
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		for (const Column& column : columns)
		{
			ImGui::TableNextColumn();
			const std::optional<UiImage> icon = column.icon ? ui.find_resource_icon(*column.icon) : std::nullopt;
			if (icon)
			{
				const float height = ImGui::GetTextLineHeight() * 1.2f;
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - 1.5f * height));
				ImGui::Image(icon->texture, ImVec2(1.5f * height, height), icon->first, icon->second);
				if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", column.name);
			}
			else
			{
				draw_right(dim_color, column.name);
				if (std::string_view(column.name) == "Army" && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "The most soldiers, ships and aircraft at the same time");
			}
		}
		for (const Row& row : rows)
		{
			ImGui::TableNextRow(ImGuiTableRowFlags_None, row_height);
			if (&row - rows.data() & 1) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(255, 235, 200, 14));
			ImGui::TableNextColumn();
			const ImVec2 corner = ImGui::GetCursorScreenPos();
			const float side = ImGui::GetTextLineHeight();
			ImGui::GetWindowDrawList()->AddRectFilled(corner, ImVec2(corner.x + side, corner.y + side), row.color, 4.0f * scale);
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + side + 10.0f * scale);
			ImGui::TextUnformatted(row.name.c_str());
			std::string details = std::format("Team {}{}", players[row.player].team, players[row.player].is_defeated ? ", defeated" : "");
			if (row.player < state.civilizations.size() && state.civilizations[row.player]) details += ", " + state.rules.civilizations[*state.civilizations[row.player]].name;
			ImGui::SameLine(0.0f, 10.0f * scale);
			ImGui::PushStyleColor(ImGuiCol_Text, dim_color);
			ImGui::TextUnformatted(details.c_str());
			ImGui::PopStyleColor();
			for (const Column& column : columns)
			{
				ImGui::TableNextColumn();
				const uint64_t value = column.get(players[row.player].statistics);
				const bool is_best = column.has_best && value > 0 && std::ranges::all_of(rows, [&](const Row& other) { return column.get(players[other.player].statistics) <= value; });
				draw_right(is_best ? best_color : text_color, format_number(value));
			}
		}
		ImGui::EndTable();
	}
	ImGui::PopStyleVar();
	ImGui::PopStyleColor(2);
}

void StatisticsWindow::draw_graph_buttons()
{
	constexpr std::array<std::pair<Graph, const char*>, 4> graphs{{{Graph::Army, "Army"}, {Graph::Citizens, "Citizens"}, {Graph::Resources, "Gathered resources"}, {Graph::Epochs, "Epochs"}}};
	const float scale = Ui::get_scale();
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(16.0f * scale, 7.0f * scale));
	for (const auto& [kind, name] : graphs)
	{
		if (kind != graphs.front().first) ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Button, kind == graph ? IM_COL32(150, 98, 36, 255) : IM_COL32(70, 50, 28, 255));
		if (ImGui::Button(name)) graph = kind;
		ImGui::PopStyleColor();
	}
	ImGui::PopStyleVar();
}

void StatisticsWindow::draw_lines(const State& state, std::span<const Row> rows, ImVec2 size)
{
	using Sample = sim::Statistics::Sample;
	const std::span<const sim::Player> players = state.world.get_players();
	const auto get_value = [&](const Sample& sample) { return graph == Graph::Army ? uint64_t(sample.soldiers) : graph == Graph::Citizens ? uint64_t(sample.workers) : sample.gathered; };
	const auto get_samples = [&](const Row& row) -> const std::vector<Sample>& { return players[row.player].statistics.samples; };
	const float scale = Ui::get_scale();
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const ImVec2 corner = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("graph", size);
	const bool is_hovered = ImGui::IsItemHovered();
	list->AddRectFilled(corner, ImVec2(corner.x + size.x, corner.y + size.y), surface_color, 6.0f * scale);
	std::size_t count = 0;
	uint64_t largest = 1;
	for (const Row& row : rows)
	{
		count = std::max(count, get_samples(row).size());
		for (const Sample& sample : get_samples(row)) largest = std::max(largest, get_value(sample));
	}
	if (count < 2)
	{
		draw_text(list, ImVec2(corner.x + size.x / 2.0f, corner.y + size.y / 2.0f), ImVec2(0.5f, 0.5f), dim_color, "The game was too short");
		return;
	}
	const uint64_t step = find_step(largest, 5);
	const uint64_t top = (largest + step - 1) / step * step;
	const ImVec2 lower(corner.x + 90.0f * scale, corner.y + 20.0f * scale);
	// the names are at the ends of the lines
	const ImVec2 upper(corner.x + size.x - 190.0f * scale, corner.y + size.y - 40.0f * scale);
	// the first one is taken after some time
	const auto get_x = [&](std::size_t i) { return lower.x + (upper.x - lower.x) * float(i + 1) / float(count); };
	const auto get_y = [&](uint64_t value) { return upper.y - (upper.y - lower.y) * float(double(value) / double(top)); };
	for (uint64_t value = 0; value <= top; value += step)
	{
		list->AddLine(ImVec2(lower.x, get_y(value)), ImVec2(upper.x, get_y(value)), grid_color);
		draw_text(list, ImVec2(lower.x - 10.0f * scale, get_y(value)), ImVec2(1.0f, 0.5f), dim_color, format_number(value));
	}
	draw_time_axis(list, lower, upper, count * sim::Statistics::ticks_between_samples, scale);

	struct Label
	{
		float y;
		const Row* row;
	};
	std::vector<Label> labels;
	std::vector<ImVec2> points;
	for (const Row& row : rows)
	{
		const std::vector<Sample>& samples = get_samples(row);
		points.clear();
		for (std::size_t i = 0; i < samples.size(); i++) points.push_back(ImVec2(get_x(i), get_y(get_value(samples[i]))));
		list->AddPolyline(points.data(), int(points.size()), row.color, ImDrawFlags_None, 2.5f * scale);
		if (points.empty()) continue;
		labels.push_back({.y = points.back().y, .row = &row});
	}
	// not over each other: down from the top, then back up from the bottom
	std::ranges::stable_sort(labels, {}, &Label::y);
	const float label_height = std::min(ImGui::GetTextLineHeight() * 1.1f, (size.y - 10.0f * scale) / float(std::max<std::size_t>(labels.size(), 1)));
	for (std::size_t i = 1; i < labels.size(); i++) labels[i].y = std::max(labels[i].y, labels[i - 1].y + label_height);
	float lowest = upper.y;
	for (std::size_t i = labels.size(); i-- > 0;)
	{
		labels[i].y = std::min(labels[i].y, lowest);
		lowest = labels[i].y - label_height;
	}
	for (const Label& label : labels)
	{
		const float x = upper.x + 14.0f * scale;
		list->AddCircleFilled(ImVec2(x, label.y), 5.0f * scale, label.row->color);
		list->PushClipRect(corner, ImVec2(corner.x + size.x - 6.0f * scale, corner.y + size.y), true);
		draw_text(list, ImVec2(x + 12.0f * scale, label.y), ImVec2(0.0f, 0.5f), text_color, label.row->name);
		list->PopClipRect();
	}

	const float pointer = ImGui::GetIO().MousePos.x;
	if (!is_hovered || pointer < lower.x || pointer > upper.x) return;
	const std::size_t nearest = std::clamp<std::size_t>(std::size_t(std::lround((pointer - lower.x) / (upper.x - lower.x) * float(count))), 1, count) - 1;
	list->AddLine(ImVec2(get_x(nearest), lower.y), ImVec2(get_x(nearest), upper.y), IM_COL32(255, 235, 200, 110));
	std::vector<const Row*> order;
	for (const Row& row : rows)
	{
		if (nearest < get_samples(row).size()) order.push_back(&row);
	}
	std::ranges::stable_sort(order, std::ranges::greater(), [&](const Row* row) { return get_value(get_samples(*row)[nearest]); });
	if (!ImGui::BeginTooltip()) return;
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", format_time((nearest + 1) * sim::Statistics::ticks_between_samples).c_str());
	for (const Row* row : order)
	{
		const uint64_t value = get_value(get_samples(*row)[nearest]);
		const ImVec2 center(get_x(nearest), get_y(value));
		list->AddCircleFilled(center, 6.5f * scale, surface_color);
		list->AddCircleFilled(center, 4.5f * scale, row->color);
		const ImVec2 position = ImGui::GetCursorScreenPos();
		const float side = ImGui::GetTextLineHeight();
		ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(position.x, position.y + side * 0.15f), ImVec2(position.x + side * 0.7f, position.y + side * 0.85f), row->color, 3.0f * scale);
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + side);
		ImGui::TextUnformatted(std::format("{}  {}", format_number(value), row->name).c_str());
	}
	ImGui::EndTooltip();
}

// a bar for each player, with a part for each epoch
void StatisticsWindow::draw_epochs(const State& state, std::span<const Row> rows, ImVec2 size)
{
	const std::span<const sim::Player> players = state.world.get_players();
	const float scale = Ui::get_scale();
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const ImVec2 corner = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("epochs", size);
	const bool is_hovered = ImGui::IsItemHovered();
	list->AddRectFilled(corner, ImVec2(corner.x + size.x, corner.y + size.y), surface_color, 6.0f * scale);
	const uint64_t end = std::max<uint64_t>(state.world.get_tick_count(), 1);
	const ImVec2 lower(corner.x + 210.0f * scale, corner.y + 16.0f * scale);
	const ImVec2 upper(corner.x + size.x - 40.0f * scale, corner.y + size.y - 40.0f * scale);
	draw_time_axis(list, lower, upper, end, scale);
	const float height = std::min(56.0f * scale, (upper.y - lower.y) / float(std::max<std::size_t>(rows.size(), 1)));
	const float gap = height * 0.18f;
	const ImVec2 pointer = ImGui::GetIO().MousePos;
	for (std::size_t i = 0; i < rows.size(); i++)
	{
		const sim::Player& player = players[rows[i].player];
		const float y = lower.y + height * float(i);
		const float middle = y + height / 2.0f;
		list->AddCircleFilled(ImVec2(corner.x + 22.0f * scale, middle), 6.0f * scale, rows[i].color);
		list->PushClipRect(corner, ImVec2(lower.x - 8.0f * scale, corner.y + size.y), true);
		draw_text(list, ImVec2(corner.x + 36.0f * scale, middle), ImVec2(0.0f, 0.5f), text_color, rows[i].name);
		list->PopClipRect();
		std::vector<std::pair<uint32_t, uint64_t>> epochs{{player.first_epoch, 0}};
		epochs.insert(epochs.end(), player.statistics.epoch_ticks.begin(), player.statistics.epoch_ticks.end());
		for (std::size_t j = 0; j < epochs.size(); j++)
		{
			const auto [epoch, start] = epochs[j];
			const uint64_t next = j + 1 < epochs.size() ? epochs[j + 1].second : end;
			const auto get_x = [&](uint64_t tick) { return lower.x + (upper.x - lower.x) * float(double(tick) / double(end)); };
			const ImVec2 first(get_x(start), y + gap);
			const ImVec2 last(std::max(get_x(next) - 2.0f * scale, first.x + 1.0f), y + height - gap);
			// the later, the brighter
			const float brightness = 0.32f + 0.5f * float(epoch) / 14.0f;
			const ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(brightness, brightness * 0.72f, brightness * 0.38f, 1.0f));
			const bool is_pointed = is_hovered && pointer.x >= first.x && pointer.x < last.x && pointer.y >= first.y && pointer.y < last.y;
			list->AddRectFilled(first, last, color, 4.0f * scale);
			if (is_pointed) list->AddRect(first, last, best_color, 4.0f * scale, ImDrawFlags_None, 2.0f * scale);
			const std::string name = ui.get_data().get_epoch_name(epoch);
			// as much as there is room for
			const std::string long_text = j == 0 ? name : name + "  " + format_time(start);
			const float room = last.x - first.x - 14.0f * scale;
			const std::string& text = ImGui::CalcTextSize(long_text.c_str()).x <= room ? long_text : name;
			if (ImGui::CalcTextSize(text.c_str()).x <= room) draw_text(list, ImVec2(first.x + 8.0f * scale, middle), ImVec2(0.0f, 0.5f), brightness > 0.6f ? IM_COL32(25, 16, 8, 255) : IM_COL32(255, 248, 235, 255), text);
			if (is_pointed) ImGui::SetTooltip("%s", std::format("{}\n{} at {}\nfor {}", rows[i].name, name, format_time(start), format_time(next - start)).c_str());
		}
	}
}
} // namespace app
