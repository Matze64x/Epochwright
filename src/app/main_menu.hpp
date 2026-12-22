#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/match.hpp"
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
	MainMenu(Ui& ui, std::filesystem::path save_directory, const std::optional<SkirmishSettings>& last_settings, Updates* updates);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override {}
	void draw_overlay() override;

	// what the player wants, once
	std::optional<SkirmishSettings> take_start();
	std::optional<std::filesystem::path> take_saved_game();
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
		// one frame that tells that the map is being made
		Loading
	};

	Ui& ui;
	Updates* updates;
	Screen screen = Screen::Title;
	SkirmishSettings settings;
	bool is_loading_shown = false;
	bool is_quitting = false;
	bool is_changing_game = false;
	std::filesystem::path save_directory;
	// the newest one first
	std::vector<std::filesystem::path> saved_games;
	std::optional<std::filesystem::path> chosen_game;
	std::string message;

	void draw_title();
	void draw_installation();
	void draw_updates();
	void draw_skirmish();
	void find_saved_games();
	void draw_load();
};
} // namespace app
