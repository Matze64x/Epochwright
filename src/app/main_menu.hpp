#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/campaigns.hpp"
#include "app/match.hpp"
#include "app/options_window.hpp"
#include "app/saved_games.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "app/updates.hpp"
#include "app/viewer.hpp"

namespace app
{
// The title screen, and the settings for a game against the computer.
class MainMenu : public Viewer
{
public:
	// where the saved games are, what was chosen for the last skirmish, if there was one, and the updates if this program gets any
	MainMenu(Ui& ui, OptionsWindow& options, SoundPlayer& sound_player, const GameRules& rules, const std::vector<Campaign>& campaigns, const CampaignProgress& progress, std::filesystem::path save_directory, const std::optional<SkirmishSettings>& last_settings, Updates* updates, bool has_expansion);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override {}
	void draw_overlay() override;

	// what the player wants, once
	std::optional<SkirmishSettings> take_start();
	std::optional<std::filesystem::path> take_saved_game();
	// the name of its match
	std::optional<std::string> take_mission();
	// shows what it is about, or starts it at once
	void show_mission(const std::string& match_name);
	void start_mission(const std::string& match_name);
	// the missions of the campaign that has this one
	void show_missions_with(const std::string& match_name);
	// as if the player had chosen it here
	void load(std::filesystem::path game);
	// opens the settings for a skirmish
	void show_skirmish() { screen = Screen::Skirmish; }
	// the settings if the player has chosen the game that isn't loaded
	std::optional<SkirmishSettings> get_settings_for_other_version() const;
	// something that went wrong
	void show_message(std::string new_message) { message = std::move(new_message); }
	bool is_done() const override { return is_quitting || is_changing_game; }
	// done because the player wants to choose another installation of the game
	bool wants_other_game() const { return is_changing_game; }

private:
	enum class Screen
	{
		Title,
		Skirmish,
		Campaigns,
		Briefing,
		Load,
		Options,
		// one frame that tells that the map is being made
		Loading
	};

	Ui& ui;
	OptionsWindow& options;
	const GameRules& rules;
	Updates* updates;
	bool has_expansion;
	Screen screen = Screen::Title;
	SkirmishSettings settings;
	bool is_loading_shown = false;
	bool is_quitting = false;
	bool is_changing_game = false;
	SavedGames saved_games;
	std::optional<std::filesystem::path> chosen_game;
	SoundPlayer& sound_player;
	const std::vector<Campaign>& campaigns;
	const CampaignProgress& progress;
	std::size_t campaign_index = 0;
	std::size_t mission_index = 0;
	// of the campaign that is shown
	std::optional<CampaignFiles> campaign_files;
	// what is read out before the mission
	formats::ScenarioScript briefing;
	std::optional<std::string> chosen_mission;
	std::string message;

	void draw_title();
	void draw_installation();
	void draw_updates();
	void draw_skirmish();
	void draw_players(ImVec2 center, ImVec2 size);
	void draw_civilization(ImVec2 center, ImVec2 size);
	void draw_load();
	void draw_campaigns();
	void draw_briefing();
	bool open_campaign(std::size_t index);
	void open_briefing(std::size_t index);
	void draw_campaign_background();
};
} // namespace app
