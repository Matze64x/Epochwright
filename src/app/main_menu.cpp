#include "app/main_menu.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <random>
#include <string>
#include <utility>

#include "app/product.hpp"

namespace app
{
namespace
{
// in the game's Language.dll
constexpr uint32_t single_player_text = 30200;
constexpr uint32_t multiplayer_text = 30201;
constexpr uint32_t exit_text = 30203;
constexpr uint32_t start_text = 30238;
constexpr uint32_t cancel_text = 30225;
constexpr uint32_t map_size_text = 30246;
constexpr uint32_t map_type_text = 30251;
constexpr uint32_t resources_text = 30252;
constexpr uint32_t epoch_text = 30255;
constexpr uint32_t difficulty_text = 30279;
constexpr uint32_t loading_text = 30293;
constexpr uint32_t reveal_map_text = 30283;
constexpr std::array<uint32_t, 2> no_yes_texts{30289, 30288};

constexpr std::array<uint32_t, 6> map_kind_texts{27000, 27006, 27002, 27001, 27003, 0};
constexpr std::array<uint32_t, 3> difficulty_texts{30269, 30248, 30270};
constexpr std::array<uint32_t, 3> starting_resources_texts{7149, 7148, 7150};

struct MapSize
{
	uint32_t text;
	const char* fallback;
	uint32_t side_length;
};
constexpr std::array<MapSize, 5> map_sizes{{{29700, "Tiny", 50}, {29701, "Small", 70}, {29702, "Medium", 90}, {29703, "Large", 120}, {29704, "Huge", 150}}};

void begin_window(const char* name, ImVec2 center, ImVec2 size)
{
	ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
}
} // namespace

MainMenu::MainMenu(Ui& ui, OptionsWindow& options, const GameRules& rules, std::filesystem::path save_directory, const std::optional<SkirmishSettings>& last_settings, Updates* updates, bool has_expansion) : ui(ui), options(options), rules(rules), updates(updates), has_expansion(has_expansion), saved_games(ui, std::move(save_directory))
{
	const uint32_t seed = std::random_device()();
	if (last_settings)
	{
		settings = *last_settings;
		settings.map.seed = seed;
		// the games have different epochs and civilizations
		if (settings.version != ui.get_data().version && settings.civilization >= first_civilization) settings.civilization = random_civilization;
		settings.version = ui.get_data().version;
		settings.epoch = std::min(settings.epoch, uint32_t(ui.get_data().epochs.size()) - 1);
		return;
	}
	settings.map = {.seed = seed, .kind = MapKind::Continental, .side_length = 70, .player_count = 2};
	settings.civilization = random_civilization;
	settings.version = ui.get_data().version;
}

std::optional<SkirmishSettings> MainMenu::get_settings_for_other_version() const
{
	return settings.version == ui.get_data().version ? std::nullopt : std::optional(settings);
}

void MainMenu::handle_input(const vkte::EventHandler& event_handler, float)
{
	if (event_handler.was_key_pressed(vkte::Key::Escape))
	{
		if (screen == Screen::Options)
		{
			options.go_back();
			if (!options.is_open()) screen = Screen::Title;
		}
		else if (screen == Screen::Skirmish || screen == Screen::Load) screen = Screen::Title;
		else if (screen == Screen::Title) is_quitting = true;
	}
}

render::View MainMenu::get_view(vk::Extent2D) const
{
	return {};
}

std::optional<SkirmishSettings> MainMenu::take_start()
{
	if (screen != Screen::Loading || !is_loading_shown || chosen_game) return std::nullopt;
	screen = Screen::Title;
	return settings;
}

std::optional<std::filesystem::path> MainMenu::take_saved_game()
{
	if (screen != Screen::Loading || !is_loading_shown || !chosen_game) return std::nullopt;
	screen = Screen::Title;
	is_loading_shown = false;
	return std::exchange(chosen_game, std::nullopt);
}

void MainMenu::draw_overlay()
{
	ui.show_pointer(Pointer::Normal);
	switch (screen)
	{
	case Screen::Title:
		draw_title();
		break;
	case Screen::Skirmish:
		draw_skirmish();
		break;
	case Screen::Load:
		draw_load();
		break;
	case Screen::Options:
		ui.draw_background("textures/singleplayer");
		options.draw();
		if (!options.is_open()) screen = Screen::Title;
		break;
	case Screen::Loading:
		ui.draw_background(settings.version == formats::GameVersion::Expansion ? "textures/bkg_splash" : "textures/splash");
		ImGui::PushFont(ui.get_title_font());
		{
			const std::string text = ui.get_data().get_text(loading_text, "Creating the world...");
			const ImVec2 size = ImGui::CalcTextSize(text.c_str());
			const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
			ImDrawList* const list = ImGui::GetForegroundDrawList();
			const ImVec2 position((screen_size.x - size.x) / 2.0f, screen_size.y * 0.9f - size.y);
			list->AddRectFilled(ImVec2(position.x - 24.0f, position.y - 10.0f), ImVec2(position.x + size.x + 24.0f, position.y + size.y + 10.0f), IM_COL32(20, 15, 10, 200), 12.0f);
			list->AddText(position, IM_COL32(245, 230, 195, 255), text.c_str());
		}
		ImGui::PopFont();
		is_loading_shown = true;
		break;
	}
}

void MainMenu::draw_title()
{
	ui.draw_background(ui.shows_expansion_title().value_or(false) ? "textures/bkg_title" : "textures/mainmenuback");
	const GameData& data = ui.get_data();
	const float scale = Ui::get_scale();
	const ImVec2 button(440.0f * scale, 92.0f * scale);
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	begin_window("title", ImVec2(screen_size.x / 2.0f, screen_size.y * 0.65f), ImVec2(button.x + 40.0f, 6.0f * (button.y + 16.0f) + 20.0f));
	ImGui::PushFont(ui.get_title_font());
	if (ui.draw_button(data.get_text(single_player_text, "Single Player").c_str(), button)) screen = Screen::Skirmish;
	if (ui.draw_button("Load Game", button))
	{
		saved_games.open_for_loading();
		screen = Screen::Load;
	}
	if (ui.draw_button("Demo", button))
	{
		settings.is_demo = true;
		settings.map.player_count = std::max(settings.map.player_count, 2u);
		screen = Screen::Loading;
	}
	ui.draw_button(data.get_text(multiplayer_text, "Multiplayer").c_str(), button, false);
	if (ui.draw_button("Options", button))
	{
		options.open();
		screen = Screen::Options;
	}
	if (ui.draw_button(data.get_text(exit_text, "Exit Game").c_str(), button)) is_quitting = true;
	ImGui::PopFont();
	ImGui::End();
	draw_installation();
	if (updates) draw_updates();
	if (message.empty()) return;
	ImGui::PushFont(ui.get_text_font());
	ImDrawList* const list = ImGui::GetForegroundDrawList();
	const ImVec2 text_size = ImGui::CalcTextSize(message.c_str());
	const ImVec2 position((screen_size.x - text_size.x) / 2.0f, screen_size.y - text_size.y * 2.0f);
	list->AddRectFilled(ImVec2(position.x - 14.0f, position.y - 6.0f), ImVec2(position.x + text_size.x + 14.0f, position.y + text_size.y + 6.0f), IM_COL32(90, 20, 10, 230), 6.0f);
	list->AddText(position, IM_COL32(255, 235, 220, 255), message.c_str());
	ImGui::PopFont();
}

// in the corner: which installation of the game is used, and the version
void MainMenu::draw_installation()
{
	const float scale = Ui::get_scale();
	ImGui::PushFont(ui.get_text_font());
	const std::string text = std::string(product_name) + " " + product_version + "   " + ui.get_data().game_directory.string();
	const ImVec2 text_size = ImGui::CalcTextSize(text.c_str());
	const ImVec2 button(120.0f * scale, text_size.y + 12.0f * scale);
	const ImVec2 size(text_size.x + button.x + 44.0f * scale, button.y + 16.0f * scale);
	const ImVec2 position(12.0f * scale, ImGui::GetIO().DisplaySize.y - size.y - 12.0f * scale);
	ImGui::GetBackgroundDrawList()->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y), IM_COL32(25, 18, 10, 235), 8.0f);
	begin_window("installation", ImVec2(position.x + size.x / 2.0f, position.y + size.y / 2.0f), size);
	ImGui::SetCursorPos(ImVec2(12.0f * scale, (size.y - text_size.y) / 2.0f));
	ImGui::TextUnformatted(text.c_str());
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 10.0f * scale, (size.y - button.y) / 2.0f));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	if (ImGui::Button("Change...", button)) is_changing_game = true;
	ImGui::PopStyleColor();
	ImGui::End();
	ImGui::PopFont();
}

// above it
void MainMenu::draw_updates()
{
	const float scale = Ui::get_scale();
	const Updates::Status status = updates->get_status();
	ImGui::PushFont(ui.get_text_font());
	const char* const label = "Update automatically";
	const float line_height = ImGui::GetTextLineHeight() + 12.0f * scale;
	const float button_width = status.can_install ? 150.0f * scale : 0.0f;
	const float status_width = status.text.empty() ? 0.0f : ImGui::CalcTextSize(status.text.c_str()).x + 20.0f * scale;
	const ImVec2 size(line_height + ImGui::CalcTextSize(label).x + status_width + button_width + 40.0f * scale, line_height + 16.0f * scale);
	const ImVec2 position(12.0f * scale, ImGui::GetIO().DisplaySize.y - 2.0f * (size.y + 12.0f * scale));
	ImGui::GetBackgroundDrawList()->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y), IM_COL32(25, 18, 10, 235), 8.0f);
	begin_window("updates", ImVec2(position.x + size.x / 2.0f, position.y + size.y / 2.0f), size);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f * scale, 6.0f * scale));
	ImGui::SetCursorPos(ImVec2(12.0f * scale, 8.0f * scale));
	bool is_automatic = updates->is_automatic();
	if (ImGui::Checkbox(label, &is_automatic)) updates->set_automatic(is_automatic);
	if (!status.text.empty())
	{
		ImGui::SameLine(0.0f, 20.0f * scale);
		ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", status.text.c_str());
	}
	if (status.can_install)
	{
		ImGui::SetCursorPos(ImVec2(size.x - button_width - 8.0f * scale, 8.0f * scale));
		ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
		if (ImGui::Button("Restart now", ImVec2(button_width, line_height)))
		{
			updates->install_and_restart();
			is_quitting = true;
		}
		ImGui::PopStyleColor();
	}
	ImGui::PopStyleVar();
	ImGui::End();
	ImGui::PopFont();
}

void MainMenu::load(std::filesystem::path game)
{
	chosen_game = std::move(game);
	message.clear();
	screen = Screen::Loading;
}

void MainMenu::draw_load()
{
	ui.draw_background("textures/singleplayer");
	const SavedGames::Result result = saved_games.draw();
	if (result.loaded_game) load(*result.loaded_game);
	else if (!saved_games.is_open()) screen = Screen::Title;
}

void MainMenu::draw_civilization(ImVec2 center, ImVec2 size)
{
	const float scale = Ui::get_scale();
	const GameCivilization& civilization = rules.civilizations[settings.civilization - first_civilization];
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("civilization", center, size);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(30.0f * scale, 26.0f * scale));
	ImGui::TextUnformatted(civilization.name.c_str());
	ImGui::PopFont();
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetCursorPosY(100.0f * scale);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * scale, 12.0f * scale));
	ImGui::PushTextWrapPos(size.x - 30.0f * scale);
	for (const std::string& description : civilization.descriptions)
	{
		ImGui::SetCursorPosX(30.0f * scale);
		ImGui::TextUnformatted(description.c_str());
	}
	ImGui::PopTextWrapPos();
	ImGui::PopStyleVar();
	ImGui::PopFont();
	ImGui::End();
}

void MainMenu::draw_skirmish()
{
	ui.draw_background("textures/singleplayer");
	const GameData& data = ui.get_data();
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 size(860.0f * scale, (has_expansion ? 975.0f : 910.0f) * scale);
	ImVec2 center(screen_size.x / 2.0f, screen_size.y / 2.0f);
	if (settings.civilization >= first_civilization)
	{
		// next to the settings
		const float gap = 20.0f * scale;
		const float width = std::min(720.0f * scale, screen_size.x - size.x - 3.0f * gap);
		center.x = (screen_size.x - width - gap) / 2.0f;
		draw_civilization(ImVec2(center.x + (size.x + width) / 2.0f + gap, center.y), ImVec2(width, size.y));
	}
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("skirmish", center, size);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, 26.0f * scale));
	ImGui::Text("%s", data.get_text(30245, "Random Map").c_str());
	ImGui::PopFont();
	ImGui::PushFont(ui.get_text_font());
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f * scale, 11.0f * scale));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * scale, 16.0f * scale));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(120, 85, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(40, 30, 18, 250));
	const float label_x = 40.0f * scale;
	const float field_x = 330.0f * scale;
	ImGui::SetCursorPosY(100.0f * scale);
	const auto draw_choice = [&](const std::string& label, uint32_t& value, uint32_t count, const auto& get_name)
	{
		ImGui::SetCursorPosX(label_x);
		ImGui::AlignTextToFramePadding();
		ImGui::Text("%s", label.c_str());
		ImGui::SameLine(field_x);
		ImGui::SetNextItemWidth(size.x - field_x - label_x);
		if (!ImGui::BeginCombo(("##" + label).c_str(), get_name(value).c_str())) return;
		for (uint32_t i = 0; i < count; i++)
		{
			if (ImGui::Selectable(get_name(i).c_str(), i == value)) value = i;
		}
		ImGui::EndCombo();
	};
	if (has_expansion)
	{
		uint32_t version = uint32_t(settings.version);
		draw_choice("Game", version, 2, [](uint32_t i) { return std::string(i == 0 ? "Empire Earth" : "The Art of Conquest"); });
		settings.version = formats::GameVersion(version);
	}
	// the last one is in space
	const uint32_t map_kind_count = uint32_t(map_kind_names.size()) - (settings.version == formats::GameVersion::Expansion ? 0 : 1);
	uint32_t kind = std::min(uint32_t(settings.map.kind), map_kind_count - 1);
	draw_choice(data.get_text(map_type_text, "Map Type"), kind, map_kind_count, [&](uint32_t i) { return data.get_text(map_kind_texts[i], map_kind_names[i]); });
	settings.map.kind = MapKind(kind);
	uint32_t map_size = uint32_t(std::ranges::find(map_sizes, settings.map.side_length, &MapSize::side_length) - map_sizes.begin());
	draw_choice(data.get_text(map_size_text, "Map Size"), map_size, uint32_t(map_sizes.size()), [&](uint32_t i) { return data.get_text(map_sizes[i].text, map_sizes[i].fallback); });
	settings.map.side_length = map_sizes[map_size].side_length;
	uint32_t opponents = settings.map.player_count - 2;
	draw_choice("Opponents", opponents, 7, [](uint32_t i) { return std::to_string(i + 1); });
	settings.map.player_count = opponents + 2;
	draw_choice("Civilization", settings.civilization, first_civilization + uint32_t(rules.civilizations.size()), [&](uint32_t i)
	{
		if (i == no_civilizations) return std::string("None, for nobody");
		if (i == random_civilization) return std::string("Random");
		const GameCivilization& civilization = rules.civilizations[i - first_civilization];
		return std::format("{} ({})", civilization.name, civilization.period);
	});
	uint32_t teams = uint32_t(settings.teams);
	draw_choice("Teams", teams, uint32_t(teams_names.size()), [](uint32_t i) { return std::string(teams_names[i]); });
	settings.teams = Teams(teams);
	uint32_t difficulty = uint32_t(settings.difficulty);
	draw_choice(data.get_text(difficulty_text, "Difficulty Level"), difficulty, uint32_t(difficulty_texts.size()), [&](uint32_t i) { return data.get_text(difficulty_texts[i], "?"); });
	settings.difficulty = ai::Difficulty(difficulty);
	draw_choice(data.get_text(resources_text, "Resources"), settings.resources, uint32_t(starting_resources.size()), [&](uint32_t i) { return data.get_text(starting_resources_texts[i], starting_resources[i].name); });
	if (settings.map.kind == MapKind::Space)
	{
		uint32_t choice = 0;
		draw_choice(data.get_text(epoch_text, "Starting Epoch"), choice, 1, [&](uint32_t) { return space_epoch < data.epochs.size() ? data.get_epoch_name(space_epoch) : "Space Age"; });
		settings.epoch = space_epoch;
	}
	else draw_choice(data.get_text(epoch_text, "Starting Epoch"), settings.epoch, uint32_t(data.epochs.size()), [&](uint32_t i) { return data.get_epoch_name(i); });
	uint32_t reveals_map = settings.has_fog ? 0 : 1;
	draw_choice(data.get_text(reveal_map_text, "Reveal Map"), reveals_map, 2, [&](uint32_t i) { return data.get_text(no_yes_texts[i], i == 0 ? "No" : "Yes"); });
	settings.has_fog = reveals_map == 0;
	ImGui::SetCursorPosX(label_x);
	ImGui::AlignTextToFramePadding();
	ImGui::Text("Map number");
	ImGui::SameLine(field_x);
	ImGui::SetNextItemWidth(size.x - field_x - label_x);
	ImGui::InputScalar("##seed", ImGuiDataType_U32, &settings.map.seed);
	ImGui::PopStyleColor(4);
	ImGui::PopStyleVar(2);
	ImGui::PopFont();

	ImGui::PushFont(ui.get_title_font());
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	ImGui::SetCursorPos(ImVec2(label_x, size.y - button.y - 30.0f * scale));
	if (ui.draw_button(data.get_text(cancel_text, "Cancel").c_str(), button)) screen = Screen::Title;
	ImGui::SameLine(size.x - button.x - label_x);
	if (ui.draw_button(data.get_text(start_text, "Start Game").c_str(), button))
	{
		settings.is_demo = false;
		screen = Screen::Loading;
	}
	ImGui::PopFont();
	ImGui::End();
}
} // namespace app
