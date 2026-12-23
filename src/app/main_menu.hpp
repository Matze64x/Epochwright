#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "app/match.hpp"
#include "app/options_window.hpp"
#include "app/saved_games.hpp"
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
	MainMenu(Ui& ui, OptionsWindow& options, const GameRules& rules, std::filesystem::path save_directory, const std::optional<SkirmishSettings>& last_settings, Updates* updates, bool has_expansion);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override {}
	void draw_overlay() override;

	// what the player wants, once
	std::optional<SkirmishSettings> take_start();
	std::optional<std::filesystem::path> take_saved_game();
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
	std::string message;

	void draw_title();
	void draw_installation();
	void draw_updates();
	void draw_skirmish();
	void draw_civilization(ImVec2 center, ImVec2 size);
	void draw_load();
};
} // namespace app
