#pragma once

#include <optional>
#include <string>

#include "app/installation.hpp"
#include "app/ui.hpp"
#include "app/viewer.hpp"

namespace app
{
// Asks which of the games should be played. It can't use the pictures of any of them.
class GameChooser : public Viewer
{
public:
	// which of them are installed; the message tells what went wrong
	GameChooser(const UiFonts& fonts, bool has_first, bool has_expansion, bool has_second, std::string message);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D) const override { return {}; }
	void draw_debug_ui() override {}
	void draw_overlay() override;
	// without a choice, unless there is a result
	bool is_done() const override { return is_closing || result; }

	// may be one that isn't installed, which the player wants to look for
	std::optional<Game> get_result() const { return result; }

private:
	UiFonts fonts;
	bool has_first;
	// The Art of Conquest
	bool has_expansion;
	bool has_second;
	std::string message;
	std::optional<Game> result;
	bool is_closing = false;

	// returns whether it was chosen
	bool draw_game(const char* title, const char* description, bool is_available, float width) const;
};
} // namespace app
