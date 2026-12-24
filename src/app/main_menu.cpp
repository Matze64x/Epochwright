#include "app/main_menu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "app/map_assets.hpp"
#include "app/product.hpp"

namespace app
{
namespace
{
// in the game's Language.dll
constexpr uint32_t random_map_text = 30245;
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

constexpr std::array<uint32_t, 9> map_kind_texts{27000, 27006, 27002, 27001, 27003, 0, 0, 0, 0};
constexpr std::array<uint32_t, 3> difficulty_texts{30269, 30248, 30270};
constexpr std::array<uint32_t, 3> starting_resources_texts{7149, 7148, 7150};

struct MapSize
{
	uint32_t text;
	const char* fallback;
	uint32_t side_length;
};
constexpr std::array<MapSize, 5> map_sizes{{{29700, "Tiny", 50}, {29701, "Small", 70}, {29702, "Medium", 90}, {29703, "Large", 120}, {29704, "Huge", 150}}};

// "Player 2 (Red)" in the table
std::string get_color_name(const GameData& data, uint32_t index)
{
	const std::string& name = data.colors.at(index).name;
	const std::size_t start = name.find('(');
	const std::size_t end = name.find(')', start);
	return start == std::string::npos || end == std::string::npos ? name : name.substr(start + 1, end - start - 1);
}

void begin_window(const char* name, ImVec2 center, ImVec2 size)
{
	ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
}
} // namespace

namespace
{
void forget_civilizations(SkirmishSettings& settings)
{
	for (PlayerSettings& player : settings.players) player.civilization = random_civilization;
}
} // namespace

MainMenu::MainMenu(Ui& ui, OptionsWindow& options, SoundPlayer& sound_player, std::unique_ptr<NetGame>& net_game, NetIdentity& identity, const GameRules& rules, const std::vector<Campaign>& campaigns, const CampaignProgress& progress, const std::vector<SecondMapInfo>& second_maps, std::filesystem::path save_directory, const std::optional<SkirmishSettings>& last_settings, Updates* updates, bool has_expansion) : ui(ui), options(options), rules(rules), updates(updates), net_game(net_game), identity(identity), chat(ui), has_expansion(has_expansion), saved_games(ui, std::move(save_directory)), sound_player(sound_player), campaigns(campaigns), progress(progress), second_maps(second_maps)
{
	const uint32_t seed = std::random_device()();
	if (last_settings)
	{
		settings = *last_settings;
		settings.map.seed = seed;
		// the games have different epochs and civilizations
		if (settings.version != ui.get_data().version) forget_civilizations(settings);
		if (settings.version != ui.get_data().version) settings.map.kind = MapKind::Continental;
		settings.version = ui.get_data().version;
		settings.epoch = std::min(settings.epoch, uint32_t(ui.get_data().epochs.size()) - 1);
		use_second_map();
		return;
	}
	settings.map = {.seed = seed, .kind = MapKind::Continental, .side_length = 70, .player_count = 2};
	settings.version = ui.get_data().version;
	use_second_map();
}

void MainMenu::use_second_map()
{
	if (settings.version != formats::GameVersion::Second || second_maps.empty()) return;
	auto map = std::ranges::find(second_maps, settings.second_map, &SecondMapInfo::name);
	if (map == second_maps.end()) map = second_maps.begin();
	settings.second_map = map->name;
	settings.map.player_count = std::min(settings.map.player_count, map->max_players);
	settings.has_civilizations = false;
}

std::optional<SkirmishSettings> MainMenu::get_settings_for_other_version() const
{
	return settings.version == ui.get_data().version ? std::nullopt : std::optional(settings);
}

void MainMenu::handle_input(const vkte::EventHandler& event_handler, float)
{
	sound_player.update();
	if (event_handler.was_key_pressed(vkte::Key::Escape) && !(net_game && ImGui::GetIO().WantTextInput))
	{
		if (screen == Screen::Options)
		{
			options.go_back();
			if (!options.is_open()) screen = Screen::Title;
		}
		else if (screen == Screen::Briefing)
		{
			sound_player.stop_voice();
			screen = Screen::Campaigns;
		}
		else if (screen == Screen::Skirmish && net_game) leave_lobby("");
		else if (screen == Screen::Skirmish || screen == Screen::Multiplayer || screen == Screen::Load || screen == Screen::Campaigns) screen = Screen::Title;
		else if (screen == Screen::Title) asks_to_quit = !asks_to_quit;
	}
}

render::View MainMenu::get_view(vk::Extent2D) const
{
	return {};
}

std::optional<SkirmishSettings> MainMenu::take_start()
{
	if (screen != Screen::Loading || !is_loading_shown || chosen_game || chosen_mission) return std::nullopt;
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

std::optional<std::string> MainMenu::take_mission()
{
	if (screen != Screen::Loading || !is_loading_shown || !chosen_mission) return std::nullopt;
	screen = Screen::Campaigns;
	is_loading_shown = false;
	return std::exchange(chosen_mission, std::nullopt);
}

bool MainMenu::open_campaign(std::size_t index)
{
	try
	{
		campaign_files.emplace(campaigns.at(index).path);
		campaign_index = index;
		message.clear();
		return true;
	}
	catch (const std::exception& e)
	{
		message = e.what();
		screen = Screen::Title;
		return false;
	}
}

void MainMenu::open_briefing(std::size_t index)
{
	mission_index = index;
	message.clear();
	try
	{
		formats::Scenario scenario = campaign_files->read_scenario(campaigns[campaign_index].missions[index].match_name);
		if (!scenario.script) throw std::runtime_error("The mission has no script");
		briefing = std::move(*scenario.script);
	}
	catch (const std::exception& e)
	{
		message = e.what();
		screen = Screen::Title;
		return;
	}
	screen = Screen::Briefing;
	if (const std::optional<std::vector<std::byte>> voice = campaign_files->find_sound(briefing.briefing_sound)) sound_player.play_voice(*voice);
}

void MainMenu::show_missions_with(const std::string& match_name)
{
	for (std::size_t i = 0; i < campaigns.size(); i++)
	{
		if (!std::ranges::contains(campaigns[i].missions, match_name, &Campaign::Mission::match_name)) continue;
		if (open_campaign(i)) screen = Screen::Campaigns;
		return;
	}
}

void MainMenu::show_mission(const std::string& match_name)
{
	show_missions_with(match_name);
	if (screen != Screen::Campaigns) return;
	const std::vector<Campaign::Mission>& missions = campaigns[campaign_index].missions;
	open_briefing(std::size_t(std::ranges::find(missions, match_name, &Campaign::Mission::match_name) - missions.begin()));
}

void MainMenu::start_mission(const std::string& match_name)
{
	show_missions_with(match_name);
	sound_player.stop_voice();
	chosen_mission = match_name;
	screen = Screen::Loading;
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
	case Screen::Multiplayer:
		draw_multiplayer();
		break;
	case Screen::Load:
		draw_load();
		break;
	case Screen::Campaigns:
		draw_campaigns();
		break;
	case Screen::Briefing:
		draw_briefing();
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
	const ImVec2 button(440.0f * scale, 80.0f * scale);
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	begin_window("title", ImVec2(screen_size.x / 2.0f, screen_size.y * 0.65f), ImVec2(button.x + 40.0f, 7.0f * (button.y + 16.0f) + 20.0f));
	ImGui::PushFont(ui.get_title_font());
	if (ui.draw_button("Campaigns", button, !campaigns.empty()) && open_campaign(campaign_index)) screen = Screen::Campaigns;
	const bool is_second = data.version == formats::GameVersion::Second;
	if (ui.draw_button(is_second ? "Skirmish" : data.get_text(random_map_text, "Random Map").c_str(), button, !is_second || !second_maps.empty())) screen = Screen::Skirmish;
	if (ui.draw_button("Load Game", button))
	{
		saved_games.open_for_loading();
		screen = Screen::Load;
	}
	if (ui.draw_button("Demo", button, !is_second || !second_maps.empty()))
	{
		start_alone(true);
	}
	if (ui.draw_button(data.get_text(multiplayer_text, "Multiplayer").c_str(), button))
	{
		message.clear();
		screen = Screen::Multiplayer;
	}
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
	draw_message();
	if (asks_to_quit) draw_quit_question();
}

// after Escape, which is often pressed once too much
void MainMenu::draw_quit_question()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 button(300.0f * scale, 80.0f * scale);
	const ImVec2 size(2.0f * button.x + 90.0f * scale, 230.0f * scale);
	const ImVec2 center(screen_size.x / 2.0f, screen_size.y / 2.0f);
	ImGui::SetNextWindowFocus();
	ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 250));
	ImGui::Begin("quit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(ui.get_title_font());
	const char* const text = "Do you want to quit?";
	ImGui::SetCursorPos(ImVec2((size.x - ImGui::CalcTextSize(text).x) / 2.0f, 36.0f * scale));
	ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", text);
	const float y = size.y - button.y - 30.0f * scale;
	ImGui::SetCursorPos(ImVec2(30.0f * scale, y));
	if (ui.draw_button("Stay", button)) asks_to_quit = false;
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 30.0f * scale, y));
	if (ui.draw_button("Quit", button)) is_quitting = true;
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleColor();
}

// what went wrong, at the bottom
void MainMenu::draw_message()
{
	if (message.empty()) return;
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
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
	const ImVec2 button(140.0f * scale, text_size.y + 12.0f * scale);
	const ImVec2 size(text_size.x + 2.0f * button.x + 54.0f * scale, button.y + 16.0f * scale);
	const ImVec2 position(12.0f * scale, ImGui::GetIO().DisplaySize.y - size.y - 12.0f * scale);
	ImGui::GetBackgroundDrawList()->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y), IM_COL32(25, 18, 10, 235), 8.0f);
	begin_window("installation", ImVec2(position.x + size.x / 2.0f, position.y + size.y / 2.0f), size);
	ImGui::SetCursorPos(ImVec2(12.0f * scale, (size.y - text_size.y) / 2.0f));
	ImGui::TextUnformatted(text.c_str());
	ImGui::SetCursorPos(ImVec2(size.x - 2.0f * (button.x + 10.0f * scale), (size.y - button.y) / 2.0f));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	if (ImGui::Button("Change...", button)) is_changing_game = true;
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 10.0f * scale, (size.y - button.y) / 2.0f));
	if (ImGui::Button("Other games", button)) is_choosing_game = true;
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

// that of the campaign, or the usual one
void MainMenu::draw_campaign_background()
{
	const Campaign& campaign = campaigns[campaign_index];
	constexpr float ratio = 4.0f / 3.0f;
	const std::optional<UiImage> background = ui.find_picture(campaign.path.string(), [&] { return campaign_files->find_background(); });
	if (background) Ui::draw_full_picture(*background, ratio);
	else ui.draw_background("textures/singleplayer");
}

// all campaigns at the left, and the missions of the chosen one at the right
void MainMenu::draw_campaigns()
{
	draw_campaign_background();
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const float list_width = 430.0f * scale;
	const ImVec2 size(std::min(1400.0f * scale, screen_size.x - 40.0f * scale), 900.0f * scale);
	const ImVec2 center(screen_size.x / 2.0f, screen_size.y / 2.0f);
	const ImVec2 origin(center.x - size.x / 2.0f, center.y - size.y / 2.0f);
	ImGui::GetBackgroundDrawList()->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(25, 18, 10, 225), 18.0f);
	begin_window("campaigns", center, size);
	ImGui::PushFont(ui.get_title_font());
	std::optional<std::size_t> new_campaign;
	std::optional<formats::GameVersion> last_version;
	float y = 26.0f * scale;
	for (std::size_t i = 0; i < campaigns.size(); i++)
	{
		if (last_version != campaigns[i].version)
		{
			last_version = campaigns[i].version;
			ImGui::PushFont(ui.get_text_font());
			ImGui::SetCursorPos(ImVec2(44.0f * scale, y));
			ImGui::TextColored(ImVec4(1.0f, 0.88f, 0.6f, 1.0f), "%s", campaigns[i].version == formats::GameVersion::Original ? "Empire Earth" : "The Art of Conquest");
			ImGui::PopFont();
			y += 36.0f * scale;
		}
		const ImVec2 button(list_width - 50.0f * scale, 74.0f * scale);
		ImGui::SetCursorPos(ImVec2(30.0f * scale, y));
		if (i == campaign_index) ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(origin.x + 22.0f * scale, origin.y + y - 3.0f * scale), ImVec2(origin.x + list_width - 12.0f * scale, origin.y + y + button.y + 3.0f * scale), IM_COL32(150, 105, 45, 160), 34.0f * scale);
		if (ui.draw_button((campaigns[i].title + "##" + std::to_string(i)).c_str(), button)) new_campaign = i;
		y += button.y + 8.0f * scale;
	}
	const ImVec2 back(list_width - 50.0f * scale, 74.0f * scale);
	ImGui::SetCursorPos(ImVec2(30.0f * scale, size.y - back.y - 24.0f * scale));
	if (ui.draw_button("Back", back)) screen = Screen::Title;
	const Campaign& campaign = campaigns[campaign_index];
	ImGui::SetCursorPos(ImVec2(list_width + 30.0f * scale, 30.0f * scale));
	ImGui::TextUnformatted(campaign.title.c_str());
	ImGui::PopFont();

	ImGui::PushFont(ui.get_text_font());
	std::optional<std::size_t> new_mission;
	const float row = 78.0f * scale;
	// the one that is played next stands out
	const auto next = std::ranges::find_if_not(campaign.missions, [&](const Campaign::Mission& mission) { return progress.is_won(mission.match_name); });
	for (std::size_t i = 0; i < campaign.missions.size(); i++)
	{
		const Campaign::Mission& mission = campaign.missions[i];
		const ImVec2 position(list_width + 30.0f * scale, 110.0f * scale + float(i) * (row + 8.0f * scale));
		const ImVec2 row_size(size.x - list_width - 60.0f * scale, row);
		ImGui::SetCursorPos(position);
		const ImVec2 corner = ImGui::GetCursorScreenPos();
		if (ImGui::InvisibleButton(mission.match_name.c_str(), row_size)) new_mission = i;
		const bool is_next = next != campaign.missions.end() && std::size_t(next - campaign.missions.begin()) == i;
		ImDrawList* const list = ImGui::GetWindowDrawList();
		const ImVec2 end(corner.x + row_size.x, corner.y + row_size.y);
		list->AddRectFilled(corner, end, ImGui::IsItemHovered() ? IM_COL32(125, 90, 44, 245) : IM_COL32(62, 46, 27, 235), 8.0f * scale);
		if (is_next) list->AddRect(corner, end, IM_COL32(235, 185, 100, 255), 8.0f * scale, 0, 2.0f * scale);
		const float text_y = corner.y + (row - ImGui::GetTextLineHeight()) / 2.0f;
		list->AddText(ImVec2(corner.x + 22.0f * scale, text_y), IM_COL32(248, 240, 222, 255), std::format("{}.  {}", i + 1, mission.title).c_str());
		if (!progress.is_won(mission.match_name)) continue;
		const char* const won = "Won";
		list->AddText(ImVec2(end.x - ImGui::CalcTextSize(won).x - 22.0f * scale, text_y), IM_COL32(150, 235, 130, 255), won);
	}
	ImGui::PopFont();
	ImGui::End();
	draw_message();
	if (new_campaign) open_campaign(*new_campaign);
	else if (new_mission) open_briefing(*new_mission);
}

void MainMenu::draw_briefing()
{
	draw_campaign_background();
	const Campaign::Mission mission = campaigns[campaign_index].missions[mission_index];
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 size(std::min(1700.0f * scale, screen_size.x - 40.0f * scale), 940.0f * scale);
	const ImVec2 center(screen_size.x / 2.0f, screen_size.y / 2.0f);
	const ImVec2 origin(center.x - size.x / 2.0f, center.y - size.y / 2.0f);
	ImGui::GetBackgroundDrawList()->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("briefing", center, size);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, 26.0f * scale));
	ImGui::TextUnformatted(mission.title.c_str());
	ImGui::PopFont();
	float text_x = 40.0f * scale;
	const float top = 104.0f * scale;
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	const float text_height = size.y - top - button.y - 60.0f * scale;
	if (const std::optional<UiImage> picture = ui.find_picture(mission.match_name, [&] { return campaign_files->find_picture(briefing.briefing_picture); }))
	{
		const ImVec2 picture_size = ImGui::GetIO().DisplaySize.x < 1200.0f * scale ? ImVec2(320.0f * scale, 240.0f * scale) : ImVec2(720.0f * scale, 540.0f * scale);
		const ImVec2 corner(origin.x + text_x, origin.y + top);
		ImGui::GetWindowDrawList()->AddImage(picture->texture, corner, ImVec2(corner.x + picture_size.x, corner.y + picture_size.y));
		text_x += picture_size.x + 36.0f * scale;
	}
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetCursorPos(ImVec2(text_x, top));
	ImGui::BeginChild("text", ImVec2(size.x - text_x - 30.0f * scale, text_height));
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextUnformatted(briefing.briefing.c_str());
	ImGui::PopTextWrapPos();
	ImGui::EndChild();
	ImGui::PopFont();
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, size.y - button.y - 26.0f * scale));
	if (ui.draw_button("Back", button))
	{
		sound_player.stop_voice();
		screen = Screen::Campaigns;
	}
	ImGui::SetCursorPos(ImVec2(size.x - button.x - 40.0f * scale, size.y - button.y - 26.0f * scale));
	if (ui.draw_button("Start", button)) start_mission(mission.match_name);
	ImGui::PopFont();
	ImGui::End();
}

void MainMenu::draw_civilization(ImVec2 center, ImVec2 size)
{
	const float scale = Ui::get_scale();
	const GameCivilization& civilization = rules.civilizations[settings.players[0].civilization - first_civilization];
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

void MainMenu::start_alone(bool is_demo)
{
	settings.is_demo = is_demo;
	// it would never end
	if (!settings.has_opponents()) set_teams(settings.players, Teams::None);
	for (PlayerSettings& player : settings.players) player.kind = PlayerSettings::Kind::Computer;
	screen = Screen::Loading;
}

void MainMenu::host(const SkirmishSettings& new_settings)
{
	net_game = std::make_unique<NetGame>(identity.name, new_settings, identity.is_local);
	message.clear();
	screen = Screen::Skirmish;
}

void MainMenu::join()
{
	net_game = std::make_unique<NetGame>(identity.name, identity.host_address);
	message.clear();
	screen = Screen::Skirmish;
}

void MainMenu::leave_lobby(std::string reason)
{
	net_game.reset();
	message = std::move(reason);
	screen = Screen::Multiplayer;
}

void MainMenu::draw_multiplayer()
{
	ui.draw_background("textures/singleplayer");
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 size(900.0f * scale, 640.0f * scale);
	const ImVec2 center(screen_size.x / 2.0f, screen_size.y / 2.0f);
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("multiplayer", center, size);
	const float margin = 40.0f * scale;
	const float field_x = 300.0f * scale;
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	const auto draw_field = [&](const char* label, const char* hint, std::string& value, std::size_t max_size)
	{
		std::array<char, 128> text{};
		value.copy(text.data(), std::min(value.size(), text.size() - 1));
		ImGui::PushFont(ui.get_text_font());
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f * scale, 11.0f * scale));
		ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
		ImGui::SetCursorPosX(margin);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::SameLine(field_x);
		ImGui::SetNextItemWidth(size.x - field_x - margin);
		const bool is_entered = ImGui::InputTextWithHint((std::string("##") + label).c_str(), hint, text.data(), std::min(text.size(), max_size + 1), ImGuiInputTextFlags_EnterReturnsTrue);
		value = text.data();
		ImGui::PopStyleColor();
		ImGui::PopStyleVar();
		ImGui::PopFont();
		return is_entered;
	};
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(margin, 26.0f * scale));
	ImGui::TextUnformatted(ui.get_data().get_text(multiplayer_text, "Multiplayer").c_str());
	ImGui::PopFont();
	ImGui::SetCursorPosY(115.0f * scale);
	draw_field("Your name", "Player", identity.name, net::max_name_size);
	ImGui::SetCursorPosY(205.0f * scale);
	const bool is_entered = draw_field("Address of the host", "such as 192.168.1.20", identity.host_address, 100);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(size.x - margin - button.x, 285.0f * scale));
	const bool has_address = !identity.host_address.empty();
	const bool joins = ui.draw_button("Join a game", button, has_address) || (is_entered && has_address);
	ImGui::SetCursorPos(ImVec2(margin, 285.0f * scale));
	const bool hosts = ui.draw_button("Host a game", button);
	ImGui::SetCursorPos(ImVec2(margin, size.y - button.y - 30.0f * scale));
	if (ui.draw_button(ui.get_data().get_text(cancel_text, "Cancel").c_str(), button))
	{
		message.clear();
		screen = Screen::Title;
	}
	ImGui::PopFont();
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetCursorPos(ImVec2(margin, 400.0f * scale));
	ImGui::PushTextWrapPos(size.x - margin);
	ImGui::TextUnformatted("One player hosts the game, and the others connect to that address. In the same network this works right away; over the internet, a virtual network such as Tailscale connects you. If Windows asks the host whether others may connect, allow it.");
	ImGui::PopTextWrapPos();
	ImGui::PopFont();
	ImGui::End();
	draw_message();
	try
	{
		if (joins) join();
		else if (hosts)
		{
			// everybody can come until the host decides otherwise
			SkirmishSettings new_settings = settings;
			for (PlayerSettings& player : new_settings.players) player.kind = PlayerSettings::Kind::Open;
			host(new_settings);
		}
	}
	catch (const std::exception& e)
	{
		leave_lobby(e.what());
	}
}

void MainMenu::draw_connecting()
{
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 size(720.0f * scale, 250.0f * scale);
	const ImVec2 center(screen_size.x / 2.0f, screen_size.y / 2.0f);
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("connecting", center, size);
	ImGui::PushFont(ui.get_text_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, 40.0f * scale));
	ImGui::Text("Connecting to %s...", identity.host_address.c_str());
	ImGui::PopFont();
	ImGui::PushFont(ui.get_title_font());
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	ImGui::SetCursorPos(ImVec2((size.x - button.x) / 2.0f, size.y - button.y - 30.0f * scale));
	const bool is_cancelled = ui.draw_button(ui.get_data().get_text(cancel_text, "Cancel").c_str(), button);
	ImGui::PopFont();
	ImGui::End();
	if (is_cancelled) leave_lobby("");
}

bool MainMenu::update_lobby()
{
	if (net_game->is_closed())
	{
		leave_lobby(net_game->get_error());
		return false;
	}
	if (net_game->is_connecting())
	{
		draw_connecting();
		return false;
	}
	if (net_game->get_settings().version == formats::GameVersion::Expansion && !has_expansion)
	{
		leave_lobby("The host plays The Art of Conquest, which isn't installed here");
		return false;
	}
	if (const bool is_second = ui.get_data().version == formats::GameVersion::Second; is_second != (net_game->get_settings().version == formats::GameVersion::Second))
	{
		leave_lobby(is_second ? "The host plays the first Empire Earth. Choose it with \"Other games\" to join." : "The host plays Empire Earth II. Choose it with \"Other games\" to join.");
		return false;
	}
	settings = net_game->get_settings();
	// the other one is loaded first
	if (settings.version != ui.get_data().version) return false;
	// what others wish for may not exist
	for (PlayerSettings& player : settings.players)
	{
		if (player.civilization >= first_civilization + rules.civilizations.size()) player.civilization = random_civilization;
	}
	if (!net_game->take_start()) return true;
	screen = Screen::Loading;
	return false;
}

void MainMenu::draw_chat(ImVec2 center, ImVec2 size)
{
	const float margin = 24.0f * Ui::get_scale();
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("lobby chat", center, size);
	ImGui::PushFont(ui.get_text_font());
	std::vector<uint32_t> colors{0};
	for (const PlayerSettings& player : settings.players) colors.push_back(player.color);
	ImGui::SetCursorPos(ImVec2(margin, margin));
	ImGui::BeginGroup();
	chat.draw(*net_game, colors, ImVec2(size.x - 2.0f * margin, size.y - 2.0f * margin));
	ImGui::EndGroup();
	ImGui::PopFont();
	ImGui::End();
}

// where the others can connect to
void MainMenu::draw_addresses(float x, float width)
{
	ImGui::SetCursorPosX(x);
	ImGui::PushTextWrapPos(x + width);
	if (!net_game->is_host()) ImGui::TextUnformatted("The host chooses the settings and starts the game.");
	else if (net_game->get_addresses().empty()) ImGui::TextUnformatted("This computer isn't connected to a network.");
	else
	{
		std::string text = "Others can join at ";
		// there can be many of virtual machines
		constexpr std::size_t max_count = 4;
		const std::vector<std::string>& addresses = net_game->get_addresses();
		for (std::size_t i = 0; i < std::min(addresses.size(), max_count); i++)
		{
			if (i > 0) text += i + 1 == std::min(addresses.size(), max_count) ? " or " : ", ";
			text += addresses[i];
			if (net::is_tailscale_address(addresses[i])) text += " (Tailscale)";
		}
		ImGui::TextUnformatted(text.c_str());
	}
	ImGui::PopTextWrapPos();
}

// Who plays, and color, team and civilization of everyone. In a net game, the host decides for all, and others for themselves.
void MainMenu::draw_players(ImVec2 center, ImVec2 size)
{
	const GameData& data = ui.get_data();
	const float scale = Ui::get_scale();
	const float margin = 30.0f * scale;
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("players", center, size);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(margin, 26.0f * scale));
	ImGui::TextUnformatted("Players");
	ImGui::PopFont();
	ImGui::PushFont(ui.get_text_font());
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f * scale, 6.0f * scale));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(70, 52, 30, 230));
	ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(110, 80, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(145, 105, 52, 255));
	ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(120, 85, 40, 255));
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(40, 30, 18, 250));
	const float row_height = 52.0f * scale;
	const float swatch = 36.0f * scale;
	const float column_gap = 12.0f * scale;
	const float first_field = margin + swatch + (net_game ? 200.0f : 130.0f) * scale;
	const auto get_difficulty = [&](uint32_t difficulty) { return data.get_text(difficulty_texts[difficulty], std::array{"Easy", "Normal", "Hard"}[difficulty]); };
	// Difficulty, color and team are as wide as their longest text, as fonts differ a lot between systems. The civilization gets the rest.
	std::array<float, 4> column_widths{};
	const auto fit = [&](std::size_t column, const std::string& text)
	{
		// with the arrow
		const float width = ImGui::CalcTextSize(text.c_str()).x + 2.0f * ImGui::GetStyle().FramePadding.x + ImGui::GetFrameHeight();
		column_widths[column] = std::max(column_widths[column], std::ceil(width));
	};
	for (uint32_t i = 0; i < difficulty_texts.size(); i++) fit(0, get_difficulty(i));
	if (net_game) fit(0, "Person");
	for (uint32_t i = 0; i < player_color_count; i++) fit(1, get_color_name(data, i));
	for (uint32_t i = 1; i <= max_player_count; i++) fit(2, std::format("Team {}", i));
	const float fields_width = size.x - first_field - margin - float(column_widths.size() - 1) * column_gap;
	fit(3, "Random civilization");
	// if there isn't enough space, long names of colors are cut off
	column_widths[1] = std::min(column_widths[1], std::max(fields_width - column_widths[0] - column_widths[2] - column_widths[3], 0.15f * fields_width));
	column_widths[3] = fields_width - column_widths[0] - column_widths[1] - column_widths[2];
	const uint32_t own_index = net_game ? net_game->get_player() - 1u : 0;
	const bool is_host = !net_game || net_game->is_host();
	const std::array<std::string, net::max_player_count> names = net_game ? net_game->get_names() : std::array<std::string, net::max_player_count>();
	const auto get_color = [&](uint32_t index)
	{
		const glm::vec3 color = get_player_color(data, std::array{0u, index}, 1);
		return ImVec4(color.x, color.y, color.z, 1.0f);
	};
	constexpr ImGuiColorEditFlags swatch_flags = ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop;
	const std::span<PlayerSettings> players = settings.get_active();
	for (uint32_t i = 0; i < players.size(); i++)
	{
		PlayerSettings& player = players[i];
		const float y = 96.0f * scale + float(i) * row_height;
		const auto start_field = [&](uint32_t column)
		{
			float x = first_field;
			for (uint32_t j = 0; j < column; j++) x += column_widths[j] + column_gap;
			ImGui::SetCursorPos(ImVec2(x, y));
			ImGui::SetNextItemWidth(column_widths[column]);
		};
		ImGui::PushID(int(i));
		ImGui::SetCursorPos(ImVec2(margin, y));
		ImGui::ColorButton("swatch", get_color(player.color), swatch_flags, ImVec2(swatch, swatch));
		ImGui::SetCursorPos(ImVec2(margin + swatch + column_gap, y));
		ImGui::AlignTextToFramePadding();
		// long names end at the first field
		const ImVec2 corner = ImGui::GetCursorScreenPos();
		ImGui::PushClipRect(corner, ImVec2(corner.x + first_field - margin - swatch - 1.5f * column_gap, corner.y + row_height), true);
		ImGui::TextUnformatted(!names[i].empty() ? names[i].c_str() : i == own_index ? "You" : std::format("Player {}", i + 1).c_str());
		ImGui::PopClipRect();
		ImGui::BeginDisabled(!is_host && i != own_index);
		start_field(0);
		using Kind = PlayerSettings::Kind;
		const bool is_computer = !net_game || player.kind == Kind::Computer;
		ImGui::BeginDisabled(!is_host);
		if (i > 0 && ImGui::BeginCombo("##kind", is_computer ? get_difficulty(uint32_t(player.difficulty)).c_str() : player.kind == Kind::Person ? "Person" : "Open"))
		{
			// whoever is there already stays
			if (net_game && ImGui::Selectable(player.kind == Kind::Person ? "Person" : "Open", !is_computer) && is_computer) player.kind = Kind::Open;
			for (uint32_t j = 0; j < difficulty_texts.size(); j++)
			{
				if (!ImGui::Selectable(get_difficulty(j).c_str(), is_computer && j == uint32_t(player.difficulty))) continue;
				player.difficulty = ai::Difficulty(j);
				player.kind = Kind::Computer;
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		start_field(1);
		if (ImGui::BeginCombo("##color", get_color_name(data, player.color).c_str(), ImGuiComboFlags_HeightLargest))
		{
			for (uint32_t j = 0; j < player_color_count; j++)
			{
				ImGui::PushID(int(j));
				ImGui::ColorButton("choice", get_color(j), swatch_flags | ImGuiColorEditFlags_NoInputs, ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
				ImGui::SameLine();
				if (ImGui::Selectable(get_color_name(data, j).c_str(), j == player.color))
				{
					// whoever has it gets this one's
					const auto owner = std::ranges::find(settings.players, j, &PlayerSettings::color);
					if (owner != settings.players.end()) owner->color = player.color;
					player.color = j;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		start_field(2);
		if (ImGui::BeginCombo("##team", std::format("Team {}", player.team).c_str()))
		{
			for (uint32_t j = 1; j <= max_player_count; j++)
			{
				if (ImGui::Selectable(std::format("Team {}", j).c_str(), j == player.team)) player.team = j;
			}
			ImGui::EndCombo();
		}
		start_field(3);
		const auto get_civilization = [&](uint32_t civilization)
		{
			if (civilization < first_civilization || civilization - first_civilization >= rules.civilizations.size()) return std::string("Random civilization");
			const GameCivilization& found = rules.civilizations[civilization - first_civilization];
			return std::format("{} ({})", found.name, found.period);
		};
		if (settings.has_civilizations && ImGui::BeginCombo("##civilization", get_civilization(player.civilization).c_str(), ImGuiComboFlags_HeightLarge))
		{
			for (uint32_t j = random_civilization; j < first_civilization + rules.civilizations.size(); j++)
			{
				if (ImGui::Selectable(get_civilization(j).c_str(), j == player.civilization)) player.civilization = j;
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}
	ImGui::SetCursorPos(ImVec2(margin, 104.0f * scale + float(players.size()) * row_height));
	for (std::size_t i = 0; i < teams_names.size() && is_host; i++)
	{
		if (i > 0) ImGui::SameLine(0.0f, column_gap);
		if (ImGui::Button(teams_names[i])) set_teams(settings.players, Teams(i));
	}
	const std::ptrdiff_t open_count = net_game ? std::ranges::count(players, PlayerSettings::Kind::Open, &PlayerSettings::kind) : 0;
	const std::string problem = !settings.has_opponents() ? (net_game ? "Everybody is in the same team" : "You need an opponent") : open_count > 0 ? std::format("{} {} open", open_count, open_count == 1 ? "place is" : "places are") : "";
	if (!problem.empty())
	{
		if (is_host) ImGui::SameLine(0.0f, column_gap);
		ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.4f, 1.0f), "%s", problem.c_str());
	}
	ImGui::PopStyleColor(5);
	ImGui::PopStyleVar();
	ImGui::PopFont();
	ImGui::End();
}

void MainMenu::draw_skirmish()
{
	ui.draw_background("textures/singleplayer");
	if (net_game && !update_lobby()) return;
	const bool is_host = !net_game || net_game->is_host();
	const GameData& data = ui.get_data();
	const bool is_second = data.version == formats::GameVersion::Second;
	const float scale = Ui::get_scale();
	const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
	const ImVec2 size(860.0f * scale, 975.0f * scale);
	// the players are next to the settings, and below them what the civilization is good at
	const float gap = 20.0f * scale;
	const float width = std::min(960.0f * scale, screen_size.x - size.x - 3.0f * gap);
	const ImVec2 center((screen_size.x - width - gap) / 2.0f, screen_size.y / 2.0f);
	const float right_x = center.x + (size.x + width) / 2.0f + gap;
	const float top = center.y - size.y / 2.0f;
	const uint32_t civilization = settings.has_civilizations && settings.players[0].civilization >= first_civilization ? settings.players[0].civilization : 0;
	const bool has_lower_part = net_game || civilization > 0;
	const float players_height = has_lower_part ? (190.0f + 52.0f * float(settings.map.player_count)) * scale : size.y;
	const PlayerSettings own = net_game ? settings.players.at(net_game->get_player() - 1u) : PlayerSettings();
	draw_players(ImVec2(right_x, top + players_height / 2.0f), ImVec2(width, players_height));
	if (net_game && !is_host)
	{
		if (const PlayerSettings& wanted = settings.players.at(net_game->get_player() - 1u); wanted != own) net_game->wish(wanted);
	}
	if (has_lower_part)
	{
		const float height = size.y - players_height - gap;
		if (net_game) draw_chat(ImVec2(right_x, top + size.y - height / 2.0f), ImVec2(width, height));
		else draw_civilization(ImVec2(right_x, top + size.y - height / 2.0f), ImVec2(width, height));
	}
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(center.x - size.x / 2.0f, center.y - size.y / 2.0f), ImVec2(center.x + size.x / 2.0f, center.y + size.y / 2.0f), IM_COL32(25, 18, 10, 235), 18.0f);
	begin_window("skirmish", center, size);
	ImGui::PushFont(ui.get_title_font());
	ImGui::SetCursorPos(ImVec2(40.0f * scale, 26.0f * scale));
	ImGui::Text("%s", net_game ? data.get_text(multiplayer_text, "Multiplayer").c_str() : is_second ? "Skirmish" : data.get_text(random_map_text, "Random Map").c_str());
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
	ImGui::BeginDisabled(!is_host);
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
		if (settings.version != formats::GameVersion(version))
		{
			settings.version = formats::GameVersion(version);
			forget_civilizations(settings);
			if (settings.version == formats::GameVersion::Original)
			{
				settings.epoch = std::min(settings.epoch, space_epoch - 1);
				settings.last_epoch = std::min(settings.last_epoch, space_epoch - 1);
				if (settings.map.kind == MapKind::Space) settings.map.kind = MapKind::Continental;
			}
			else if (settings.last_epoch == space_epoch - 1) settings.last_epoch = space_epoch;
		}
	}
	uint32_t max_players = max_player_count;
	if (is_second)
	{
		const auto found = std::ranges::find(second_maps, settings.second_map, &SecondMapInfo::name);
		// the host of a net game can have others
		uint32_t map = uint32_t(found == second_maps.end() ? 0 : found - second_maps.begin());
		draw_choice(data.get_text(map_type_text, "Map"), map, uint32_t(second_maps.size()), [&](uint32_t i) { return i < second_maps.size() ? std::format("{} (up to {} players)", second_maps[i].name, second_maps[i].max_players) : settings.second_map; });
		if (is_host && map < second_maps.size())
		{
			settings.second_map = second_maps[map].name;
			max_players = second_maps[map].max_players;
			settings.map.player_count = std::min(settings.map.player_count, max_players);
		}
		uint32_t has_territories = settings.has_territories ? 1 : 0;
		draw_choice("Territories", has_territories, 2, [](uint32_t i) { return std::string(i == 0 ? "No, build everywhere" : "Yes, claim them with city centers"); });
		settings.has_territories = has_territories == 1;
	}
	else
	{
		std::vector<MapKind> kinds;
		for (uint32_t i = 0; i < map_kind_names.size(); i++)
		{
			if (MapKind(i) != MapKind::Space || settings.version == formats::GameVersion::Expansion) kinds.push_back(MapKind(i));
		}
		uint32_t kind = uint32_t(std::ranges::find(kinds, settings.map.kind) - kinds.begin()) % uint32_t(kinds.size());
		draw_choice(data.get_text(map_type_text, "Map Type"), kind, uint32_t(kinds.size()), [&](uint32_t i) { return data.get_text(map_kind_texts[std::size_t(kinds[i])], map_kind_names[std::size_t(kinds[i])]); });
		settings.map.kind = kinds[kind];
		// others can be given with --map or by a host; the closest one is shown
		const auto get_difference = [&](const MapSize& size) { return std::max(size.side_length, settings.map.side_length) - std::min(size.side_length, settings.map.side_length); };
		const uint32_t closest_size = uint32_t(std::ranges::min_element(map_sizes, {}, get_difference) - map_sizes.begin());
		uint32_t map_size = closest_size;
		draw_choice(data.get_text(map_size_text, "Map Size"), map_size, uint32_t(map_sizes.size()), [&](uint32_t i) { return data.get_text(map_sizes[i].text, map_sizes[i].fallback); });
		if (map_size != closest_size) settings.map.side_length = map_sizes[map_size].side_length;
	}
	uint32_t opponents = settings.map.player_count - 2;
	draw_choice("Other players", opponents, max_players - 1, [](uint32_t i) { return std::to_string(i + 1); });
	settings.map.player_count = opponents + 2;
	uint32_t has_civilizations = settings.has_civilizations ? 1 : 0;
	if (!is_second) draw_choice("Civilizations", has_civilizations, 2, [&](uint32_t i) { return data.get_text(no_yes_texts[i], i == 0 ? "No" : "Yes"); });
	settings.has_civilizations = has_civilizations == 1;
	draw_choice(data.get_text(resources_text, "Resources"), settings.resources, uint32_t(starting_resources.size()), [&](uint32_t i) { return data.get_text(starting_resources_texts[i], starting_resources[i].name); });
	if (settings.map.kind == MapKind::Space)
	{
		uint32_t choice = 0;
		draw_choice(data.get_text(epoch_text, "Starting Epoch"), choice, 1, [&](uint32_t) { return space_epoch < data.epochs.size() ? data.get_epoch_name(space_epoch) : "Space Age"; });
		settings.epoch = space_epoch;
		settings.last_epoch = space_epoch;
	}
	else
	{
		const uint32_t epoch_count = settings.version == formats::GameVersion::Original ? space_epoch : space_epoch + 1;
		const auto get_epoch_name = [&](uint32_t i) { return i < data.epochs.size() ? data.get_epoch_name(i) : std::string("Space Age"); };
		const bool had_all_epochs = settings.last_epoch + 1 >= epoch_count;
		draw_choice(data.get_text(epoch_text, "Starting Epoch"), settings.epoch, uint32_t(data.epochs.size()), get_epoch_name);
		// only those that can still come
		uint32_t later = std::clamp(settings.last_epoch, settings.epoch, epoch_count - 1) - settings.epoch;
		if (had_all_epochs) later = epoch_count - 1 - settings.epoch;
		draw_choice("Last Epoch", later, epoch_count - settings.epoch, [&](uint32_t i) { return get_epoch_name(settings.epoch + i); });
		settings.last_epoch = settings.epoch + later;
	}
	uint32_t reveals_map = settings.has_fog ? 0 : 1;
	draw_choice(data.get_text(reveal_map_text, "Reveal Map"), reveals_map, 2, [&](uint32_t i) { return data.get_text(no_yes_texts[i], i == 0 ? "No" : "Yes"); });
	settings.has_fog = reveals_map == 0;
	ImGui::SetCursorPosX(label_x);
	ImGui::AlignTextToFramePadding();
	// it decides who starts where on the maps of the second game
	ImGui::Text("%s", is_second ? "Number for the places" : "Map number");
	ImGui::SameLine(field_x);
	ImGui::SetNextItemWidth(size.x - field_x - label_x);
	ImGui::InputScalar("##seed", ImGuiDataType_U32, &settings.map.seed);
	ImGui::EndDisabled();
	if (net_game) draw_addresses(label_x, size.x - 2.0f * label_x);
	ImGui::PopStyleColor(4);
	ImGui::PopStyleVar(2);
	ImGui::PopFont();

	ImGui::PushFont(ui.get_title_font());
	const ImVec2 button(360.0f * scale, 84.0f * scale);
	bool is_cancelled = false;
	ImGui::SetCursorPos(ImVec2(label_x, size.y - button.y - 30.0f * scale));
	if (ui.draw_button(data.get_text(cancel_text, "Cancel").c_str(), button)) is_cancelled = true;
	bool starts = false;
	if (is_host)
	{
		if (net_game) net_game->set_settings(settings);
		ImGui::SameLine(size.x - button.x - label_x);
		starts = ui.draw_button(data.get_text(start_text, "Start Game").c_str(), button, net_game ? net_game->can_start() : settings.has_opponents());
	}
	ImGui::PopFont();
	ImGui::End();
	if (is_cancelled)
	{
		if (net_game) leave_lobby("");
		else screen = Screen::Title;
	}
	else if (starts && net_game) net_game->start();
	else if (starts) start_alone(false);
}
} // namespace app
