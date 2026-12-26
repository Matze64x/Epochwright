#pragma once

#include <optional>
#include <vector>

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_video.h>

#include "app/settings.hpp"
#include "render/renderer.hpp"

namespace app
{
// The window and how things are drawn, as the player wants it.
class Display
{
public:
	// the window and the renderer already have these
	Display(render::Renderer& renderer, const GraphicsSettings& settings, std::optional<SDL_Point> position = std::nullopt);
	// where the window is on the screens
	SDL_Point get_position() const;

	// with what the player changed without the options, such as the size of the window
	GraphicsSettings get_settings() const;
	void apply(const GraphicsSettings& new_settings);
	// F11
	void toggle_fullscreen();
	uint32_t get_max_sample_count() const { return renderer.get_max_sample_count(); }
	// what the display can show, or what a window on it can have, the largest first
	std::vector<ScreenSize> find_sizes(bool is_fullscreen) const;

private:
	render::Renderer& renderer;
	SDL_Window* window = nullptr;
	GraphicsSettings settings;

	void apply_window();
	void apply_rendering();
};
} // namespace app
