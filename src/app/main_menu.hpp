#pragma once

#include <optional>

#include "app/match.hpp"
#include "app/ui.hpp"
#include "app/viewer.hpp"

namespace app
{
// The title screen, and the settings for a game against the computer.
class MainMenu : public Viewer
{
public:
	explicit MainMenu(Ui& ui);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override {}
	void draw_overlay() override;

	// what the player wants, once
	std::optional<SkirmishSettings> take_start();
	bool is_done() const override { return is_quitting; }

private:
	enum class Screen
	{
		Title,
		Skirmish,
		// one frame that tells that the map is being made
		Loading
	};

	Ui& ui;
	Screen screen = Screen::Title;
	SkirmishSettings settings;
	bool is_loading_shown = false;
	bool is_quitting = false;

	void draw_title();
	void draw_skirmish();
};
} // namespace app
