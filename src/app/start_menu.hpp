#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "app/installation.hpp"
#include "app/options_window.hpp"
#include "app/ui.hpp"
#include "app/updates.hpp"
#include "app/viewer.hpp"

namespace app
{
// The first thing that the player sees: which of the games to play, and what is the same for all of them. It can't use the pictures of any of them.
class StartMenu : public Viewer
{
public:
	// where the games are, if they are installed
	struct Installations
	{
		std::optional<std::filesystem::path> first;
		// The Art of Conquest
		bool has_expansion = false;
		std::optional<std::filesystem::path> second;
		std::optional<std::filesystem::path> third;
	};
	struct Choice
	{
		Game game;
		// asks where it is instead of playing it
		bool changes_folder = false;
	};

	// the updates if this program gets any; the message tells what went wrong, and the report is of the last time
	StartMenu(const UiFonts& fonts, OptionsWindow& options, Updates* updates, Installations installations, std::string message, std::optional<std::filesystem::path> crash_report);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D) const override { return {}; }
	void draw_debug_ui() override {}
	void draw_overlay() override;
	// to quit, unless there is a result
	bool is_done() const override { return is_closing || result; }

	const std::optional<Choice>& get_result() const { return result; }

private:
	UiFonts fonts;
	OptionsWindow& options;
	Updates* updates;
	Installations installations;
	std::string message;
	std::optional<std::filesystem::path> crash_report;
	std::optional<Choice> result;
	bool is_closing = false;

	void draw_game(Game game, const char* title, const char* description, const std::optional<std::filesystem::path>& directory, float width);
	void draw_updates();
};
} // namespace app
