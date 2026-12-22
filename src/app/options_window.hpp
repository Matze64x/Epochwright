#pragma once

#include <optional>

#include "app/display.hpp"
#include "app/music_box.hpp"
#include "app/settings.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"

namespace app
{
// The window with the player's settings. All of them apply at once.
class OptionsWindow
{
public:
	OptionsWindow(Ui& ui, Display& display, SoundPlayer& sound_player, MusicBox& music_box) : ui(ui), display(display), sound_player(sound_player), music_box(music_box) {}

	void open() { is_shown = true; }
	void close();
	bool is_open() const { return is_shown; }
	void draw();

private:
	// what comes back if the player can't see the new resolution
	struct Trial
	{
		GraphicsSettings old_settings;
		double end;
	};

	Ui& ui;
	Display& display;
	SoundPlayer& sound_player;
	MusicBox& music_box;
	bool is_shown = false;
	std::optional<Trial> trial;

	void draw_graphics(float field_x, float field_width);
	void draw_sound(float field_x, float field_width);
	void draw_trial(ImVec2 size);
};
} // namespace app
