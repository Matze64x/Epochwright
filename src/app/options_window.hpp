#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "app/display.hpp"
#include "app/key_bindings.hpp"
#include "app/settings.hpp"
#include "app/ui.hpp"

namespace app
{
// The window with the player's settings, the same in the start menu and in every game. All of them apply at once.
class OptionsWindow
{
public:
	// the preferences are applied by who plays sounds; the expansion's choice is only shown if it is there
	OptionsWindow(const UiFonts& fonts, Display& display, KeyBindings& keys, Preferences& preferences, bool has_expansion) : fonts(fonts), display(display), keys(keys), preferences(preferences), has_expansion(has_expansion) {}
	// buttons get the frame of a game
	void set_button_frame(std::optional<UiImage> new_frame) { button_frame = new_frame; }

	void open() { is_shown = true; }
	void close();
	// from the keys to the rest, and from there out
	void go_back();
	bool is_open() const { return is_shown; }
	bool moves_at_edges() const { return preferences.moves_at_edges; }
	void draw();

private:
	// what comes back if the player can't see the new resolution
	struct Trial
	{
		GraphicsSettings old_settings;
		double end;
	};

	UiFonts fonts;
	Display& display;
	KeyBindings& keys;
	Preferences& preferences;
	bool has_expansion;
	std::optional<UiImage> button_frame;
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
	void draw_mouse(float field_x, float field_width);
	void draw_trial(ImVec2 size);
	void draw_keys(ImVec2 size);
	void bind(KeyAction action, std::size_t index, KeyCode key);
	void stop_choosing_key();
};
} // namespace app
