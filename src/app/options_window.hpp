#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "app/display.hpp"
#include "app/key_bindings.hpp"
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
	OptionsWindow(Ui& ui, Display& display, SoundPlayer& sound_player, MusicBox& music_box, KeyBindings& keys) : ui(ui), display(display), sound_player(sound_player), music_box(music_box), keys(keys) {}

	void open() { is_shown = true; }
	void close();
	// from the keys to the rest, and from there out
	void go_back();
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
	KeyBindings& keys;
	bool is_shown = false;
	bool shows_keys = false;
	// for what the player is choosing a key
	struct KeyChoice
	{
		KeyAction action;
		std::size_t index;
	};
	std::optional<KeyChoice> key_choice;
	std::string key_message;
	std::optional<Trial> trial;

	void draw_main_page(ImVec2 size);
	void draw_graphics(float field_x, float field_width);
	void draw_sound(float field_x, float field_width);
	void draw_trial(ImVec2 size);
	void draw_keys(ImVec2 size);
	void bind(KeyAction action, std::size_t index, KeyCode key);
	void stop_choosing_key();
};
} // namespace app
