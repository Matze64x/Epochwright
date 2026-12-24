#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/chat_box.hpp"
#include "app/campaigns.hpp"
#include "app/match.hpp"
#include "app/net_game.hpp"
#include "app/options_window.hpp"
#include "app/saved_games.hpp"
#include "app/second_match.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "app/updates.hpp"
#include "app/viewer.hpp"

namespace app
{
// what the player has entered for multiplayer games, see Settings
struct NetIdentity
{
	std::string name;
	std::string host_address;
	// only for trying it out on one machine
	bool is_local = false;
};

// The title screen, and the settings for a game against the computer or with other people.
class MainMenu : public Viewer
{
public:
	// The net game exists from when the player hosts or joins one, and starts with take_start(). Then where the saved games are, what was chosen for the last skirmish, if there was one, and the updates if this program gets any
	MainMenu(Ui& ui, OptionsWindow& options, SoundPlayer& sound_player, std::unique_ptr<NetGame>& net_game, NetIdentity& identity, const GameRules& rules, const std::vector<Campaign>& campaigns, const CampaignProgress& progress, const std::vector<SecondMapInfo>& second_maps, std::filesystem::path save_directory, const std::optional<SkirmishSettings>& last_settings, Updates* updates, bool has_expansion);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void keep_going(float) override
	{
		if (net_game) net_game->update();
	}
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
	// opens the settings for a skirmish, or for the net game
	void show_skirmish() { screen = Screen::Skirmish; }
	// the settings if the player has chosen the game that isn't loaded
	std::optional<SkirmishSettings> get_settings_for_other_version() const;
	// throws a std::runtime_error if that isn't possible
	void host(const SkirmishSettings& new_settings);
	void join();
	// something that went wrong
	void show_message(std::string new_message) { message = std::move(new_message); }
	bool is_done() const override { return is_quitting || is_changing_game || is_choosing_game; }
	// done because the player wants to choose another installation of the game
	bool wants_other_game() const { return is_changing_game; }
	// done because the player wants to play another part of the series
	bool wants_game_choice() const { return is_choosing_game; }

private:
	enum class Screen
	{
		Title,
		Skirmish,
		// hosts or joins a game
		Multiplayer,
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
	std::unique_ptr<NetGame>& net_game;
	NetIdentity& identity;
	ChatBox chat;
	bool has_expansion;
	Screen screen = Screen::Title;
	SkirmishSettings settings;
	bool is_loading_shown = false;
	bool is_quitting = false;
	bool asks_to_quit = false;
	bool is_changing_game = false;
	bool is_choosing_game = false;
	SavedGames saved_games;
	std::optional<std::filesystem::path> chosen_game;
	SoundPlayer& sound_player;
	const std::vector<Campaign>& campaigns;
	const CampaignProgress& progress;
	// only in Empire Earth II, whose skirmishes are on these
	const std::vector<SecondMapInfo>& second_maps;
	std::size_t campaign_index = 0;
	std::size_t mission_index = 0;
	// of the campaign that is shown
	std::optional<CampaignFiles> campaign_files;
	// what is read out before the mission
	formats::ScenarioScript briefing;
	std::optional<std::string> chosen_mission;
	std::string message;

	void draw_title();
	void draw_quit_question();
	void draw_installation();
	void draw_updates();
	void draw_message();
	void draw_multiplayer();
	void draw_connecting();
	// takes what has changed; returns whether the settings can be shown
	bool update_lobby();
	void leave_lobby(std::string reason);
	void start_alone(bool is_demo);
	void draw_chat(ImVec2 center, ImVec2 size);
	void draw_addresses(float x, float width);
	void draw_skirmish();
	// makes the settings fit to the maps of Empire Earth II
	void use_second_map();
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
