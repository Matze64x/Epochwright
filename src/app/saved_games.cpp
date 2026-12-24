#include "app/saved_games.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <format>
#include <functional>
#include <system_error>
#include <utility>

#include "app/match.hpp"
#include "app/replay_file.hpp"

namespace app
{
namespace
{
constexpr std::string_view extension = ".save";
constexpr uint32_t cancel_text = 30225;

std::string format_duration(uint64_t tick_count)
{
	const uint64_t seconds = tick_count / uint64_t(sim::ticks_per_second);
	return seconds < 3600 ? std::format("{}:{:02}", seconds / 60, seconds % 60) : std::format("{}:{:02}:{:02}", seconds / 3600, seconds / 60 % 60, seconds % 60);
}

// with a capital letter
std::string describe_mission(std::string_view match_name)
{
	std::string name = parse_mission(match_name).scenario;
	if (!name.empty()) name[0] = char(std::toupper(uint8_t(name[0])));
	return name;
}

// what the player has chosen as the map
std::string get_map_name(const SkirmishSettings& skirmish)
{
	return is_sequel(skirmish.version) ? skirmish.second_map : std::string(map_kind_names[std::size_t(skirmish.map.kind)]);
}

std::string describe(const sim::Replay& replay, const GameData& data)
{
	const std::string duration = format_duration(replay.checkpoints.empty() ? 0 : replay.checkpoints.back().tick_count);
	const std::optional<SkirmishSettings> skirmish = parse_skirmish(replay.map_name);
	if (!skirmish) return std::format("{}   {}", duration, describe_mission(replay.map_name));
	const uint32_t opponents = skirmish->map.player_count - 1;
	constexpr std::array<std::string_view, 4> games{"", "The Art of Conquest, ", "Empire Earth II, ", "Empire Earth III, "};
	// each game has its own
	const bool knows_epoch = is_sequel(skirmish->version) ? skirmish->version == data.version : !is_sequel(data.version);
	return std::format("{}   {}{}, {}, from {}", duration, games[std::size_t(skirmish->version)], get_map_name(*skirmish), skirmish->is_demo ? std::string("demo") : std::format("{} opponent{}", opponents, opponents == 1 ? "" : "s"), knows_epoch ? "the " + data.get_epoch_name(skirmish->epoch) : std::format("epoch {}", skirmish->epoch + 1));
}

// Windows doesn't allow everything in the names of files
std::string make_file_name(std::string_view name)
{
	constexpr std::string_view forbidden = "<>:\"/\\|?*";
	std::string result;
	for (const char c : name) result += uint8_t(c) < 32 || forbidden.contains(c) ? '-' : c;
	while (!result.empty() && (result.back() == ' ' || result.back() == '.')) result.pop_back();
	result.erase(0, result.find_first_not_of(' '));
	// devices have such names, with any extension
	std::string first = result.substr(0, result.find('.'));
	std::ranges::transform(first, first.begin(), [](char c) { return char(std::toupper(uint8_t(c))); });
	const bool is_numbered = first.size() == 4 && (first.starts_with("COM") || first.starts_with("LPT")) && std::isdigit(uint8_t(first[3]));
	if (is_numbered || first == "CON" || first == "PRN" || first == "AUX" || first == "NUL") result.insert(0, "_");
	return result;
}
} // namespace

std::string suggest_name(const std::filesystem::path& directory, std::string_view match_name, uint64_t tick_count)
{
	const std::optional<SkirmishSettings> skirmish = parse_skirmish(match_name);
	const std::string kind = skirmish ? get_map_name(*skirmish) : describe_mission(match_name);
	const std::string name = std::format("{}, {} min", kind, tick_count / uint64_t(sim::ticks_per_second) / 60);
	std::string result = name;
	std::error_code error;
	for (int i = 2; std::filesystem::exists(directory / (make_file_name(result) + std::string(extension)), error); i++) result = std::format("{} ({})", name, i);
	return result;
}

namespace
{
// throws a std::runtime_error if that isn't possible
void write(const sim::Replay& replay, const std::filesystem::path& path)
{
	std::filesystem::create_directories(path.parent_path());
	// a game that is overwritten survives if this fails
	std::filesystem::path new_path = path;
	new_path += ".new";
	save_replay(replay, new_path);
	std::filesystem::rename(new_path, path);
}
} // namespace

std::filesystem::path get_autosave_path(const std::filesystem::path& directory)
{
	return directory / ("Autosave" + std::string(extension));
}

void write_autosave(const sim::Replay& replay, const std::filesystem::path& directory)
{
	try
	{
		write(replay, get_autosave_path(directory));
	}
	catch (const std::exception& e)
	{
		spdlog::error("The game that was left isn't saved: {}", e.what());
	}
}

void SavedGames::open_for_loading()
{
	open(Mode::Load);
	if (!games.empty()) selected = 0;
}

void SavedGames::open_for_saving(const std::string& suggested_name)
{
	open(Mode::Save);
	set_name(suggested_name);
	wants_focus = true;
}

void SavedGames::open(Mode new_mode)
{
	mode = new_mode;
	question = Question::None;
	message.clear();
	find_games();
}

void SavedGames::find_games()
{
	selected.reset();
	games.clear();
	std::vector<std::pair<std::filesystem::file_time_type, SavedGame>> found;
	std::error_code error;
	for (std::filesystem::directory_iterator entry(directory, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
	{
		if (entry->path().extension() != extension) continue;
		SavedGame game{.path = entry->path(), .name = entry->path().stem().string(), .details = {}, .date = {}};
		std::error_code time_error;
		const std::filesystem::file_time_type time = entry->last_write_time(time_error);
		try
		{
			if (!time_error) game.date = std::format("{:%Y-%m-%d %H:%M}", std::chrono::floor<std::chrono::minutes>(std::chrono::current_zone()->to_local(std::chrono::clock_cast<std::chrono::system_clock>(time))));
		}
		catch (const std::runtime_error&)
		{
			// Windows doesn't know the time zone
		}
		try
		{
			game.details = describe(load_replay(game.path), ui.get_data());
			game.is_usable = true;
		}
		catch (const std::exception&)
		{
			game.details = "From another version of the program, which can't be continued";
		}
		found.emplace_back(time, std::move(game));
	}
	std::ranges::sort(found, std::greater(), [](const auto& game) { return game.first; });
	for (auto& [time, game] : found) games.push_back(std::move(game));
}

void SavedGames::set_name(std::string_view new_name)
{
	std::size_t size = std::min(new_name.size(), name.size() - 1);
	// not within a character
	while (size < new_name.size() && size > 0 && (uint8_t(new_name[size]) & 0xc0) == 0x80) size--;
	name.fill('\0');
	std::ranges::copy(new_name.substr(0, size), name.begin());
}

std::filesystem::path SavedGames::get_path() const
{
	return directory / (make_file_name(name.data()) + std::string(extension));
}

void SavedGames::write_game(const sim::Replay& replay)
{
	try
	{
		write(replay, get_path());
		close();
	}
	catch (const std::exception& e)
	{
		question = Question::None;
		message = std::string("The game wasn't saved: ") + e.what();
	}
}

SavedGames::Result SavedGames::draw()
{
	Result result;
	const float scale = Ui::get_scale();
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const ImVec2 size(1000.0f * scale, 860.0f * scale);
	const float margin = 40.0f * scale;
	ImGui::SetNextWindowPos(ImVec2(screen.x / 2.0f, screen.y / 2.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(25, 18, 10, 240));
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(12, 9, 5, 160));
	ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(120, 85, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(95, 68, 34, 255));
	ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(140, 100, 48, 255));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	ImGui::Begin("saved games", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(margin, 26.0f * scale));
	ImGui::TextUnformatted(mode == Mode::Save ? "Save Game" : "Load Game");
	ImGui::PopFont();

	ImGui::PushFont(ui.get_text_font());
	const float lower_height = (mode == Mode::Save ? 260.0f : 200.0f) * scale;
	ImGui::BeginDisabled(question != Question::None);
	ImGui::SetCursorPos(ImVec2(margin, 100.0f * scale));
	draw_list(size.y - 100.0f * scale - lower_height);
	if (mode == Mode::Save)
	{
		ImGui::SetCursorPos(ImVec2(margin, size.y - lower_height + 18.0f * scale));
		draw_name(result);
	}
	ImGui::EndDisabled();
	if (!message.empty())
	{
		ImGui::SetCursorPos(ImVec2(margin, size.y - 185.0f * scale));
		ImGui::PushTextWrapPos(size.x - margin);
		ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.45f, 1.0f), "%s", message.c_str());
		ImGui::PopTextWrapPos();
	}
	ImGui::PopFont();
	if (question == Question::None) draw_buttons(result, size);
	else draw_question(result, size);
	ImGui::End();
	ImGui::PopStyleColor(6);
	return result;
}

void SavedGames::draw_list(float height)
{
	const float scale = Ui::get_scale();
	ImGui::BeginChild("games", ImVec2(ImGui::GetWindowWidth() - 80.0f * scale, height));
	if (games.empty())
	{
		ImGui::SetCursorPos(ImVec2(14.0f * scale, 12.0f * scale));
		ImGui::TextUnformatted("There are no saved games yet.");
	}
	const float line_height = ImGui::GetTextLineHeight();
	const float row_height = 2.0f * line_height + 18.0f * scale;
	ImDrawList* const list = ImGui::GetWindowDrawList();
	for (std::size_t i = 0; i < games.size(); i++)
	{
		const SavedGame& game = games[i];
		ImGui::PushID(int(i));
		const ImVec2 position = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		if (ImGui::Selectable("##game", selected == i, ImGuiSelectableFlags_None, ImVec2(0.0f, row_height)))
		{
			selected = i;
			message.clear();
			if (mode == Mode::Save) set_name(game.name);
		}
		const float date_width = ImGui::CalcTextSize(game.date.c_str()).x;
		const float x = position.x + 14.0f * scale;
		const float y = position.y + 7.0f * scale;
		list->PushClipRect(position, ImVec2(position.x + width - date_width - 28.0f * scale, position.y + row_height), true);
		list->AddText(ImVec2(x, y), game.is_usable ? IM_COL32(250, 238, 210, 255) : IM_COL32(160, 150, 132, 255), game.name.c_str());
		list->PopClipRect();
		list->AddText(ImVec2(position.x + width - date_width - 14.0f * scale, y), IM_COL32(205, 190, 160, 255), game.date.c_str());
		list->AddText(ImVec2(x, y + line_height + 4.0f * scale), game.is_usable ? IM_COL32(205, 190, 160, 255) : IM_COL32(225, 140, 110, 255), game.details.c_str());
		ImGui::PopID();
	}
	ImGui::EndChild();
}

void SavedGames::draw_name(Result& result)
{
	const float scale = Ui::get_scale();
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f * scale, 11.0f * scale));
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Name");
	ImGui::SameLine(140.0f * scale);
	ImGui::SetNextItemWidth(ImGui::GetWindowWidth() - 180.0f * scale);
	// so that typing replaces the suggestion
	if (std::exchange(wants_focus, false)) ImGui::SetKeyboardFocusHere();
	const std::array<char, 80> old_name = name;
	if (ImGui::InputText("##name", name.data(), name.size(), ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue)) save(result);
	if (name != old_name) selected.reset();
	ImGui::PopStyleVar();
}

void SavedGames::save(Result& result)
{
	if (make_file_name(name.data()).empty()) return;
	std::error_code error;
	if (std::filesystem::exists(get_path(), error)) question = Question::Overwrite;
	else result.is_saving = true;
}

void SavedGames::draw_buttons(Result& result, ImVec2 size)
{
	const float scale = Ui::get_scale();
	const ImVec2 button(290.0f * scale, 80.0f * scale);
	const float y = size.y - button.y - 26.0f * scale;
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, y));
	if (ui.draw_button(ui.get_data().get_text(cancel_text, "Cancel").c_str(), button)) close();
	ImGui::SetCursorPos(ImVec2((size.x - button.x) / 2.0f, y));
	if (ui.draw_button("Delete", button, selected.has_value())) question = Question::Delete;
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 40.0f * scale, y));
	if (mode == Mode::Save)
	{
		if (ui.draw_button("Save", button, !make_file_name(name.data()).empty())) save(result);
	}
	else if (ui.draw_button("Load", button, selected && games[*selected].is_usable))
	{
		result.loaded_game = games[*selected].path;
		close();
	}
	ImGui::PopFont();
}

void SavedGames::draw_question(Result& result, ImVec2 size)
{
	const float scale = Ui::get_scale();
	const ImVec2 button(290.0f * scale, 80.0f * scale);
	const float y = size.y - button.y - 26.0f * scale;
	const bool deletes = question == Question::Delete;
	const std::string text = deletes ? std::format("Delete \"{}\"? This can't be undone.", games[*selected].name) : std::format("There already is a game called \"{}\". Replace it?", get_path().stem().string());
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, y - 60.0f * scale));
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", text.c_str());
	ImGui::PopFont();
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, y));
	if (ui.draw_button("No##question", button)) question = Question::None;
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 40.0f * scale, y));
	if (ui.draw_button(deletes ? "Delete##question" : "Replace##question", button))
	{
		question = Question::None;
		if (deletes)
		{
			std::error_code error;
			std::filesystem::remove(games[*selected].path, error);
			find_games();
			message = error ? "The game can't be deleted: " + error.message() : "";
		}
		else result.is_saving = true;
	}
	ImGui::PopFont();
}
} // namespace app
