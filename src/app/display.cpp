#include "app/display.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>

#include <SDL3/SDL_stdinc.h>
#include <spdlog/spdlog.h>

namespace app
{
namespace
{
constexpr std::array<ScreenSize, 6> usual_sizes{{{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}}};
// the interface doesn't fit into less
constexpr ScreenSize min_size{1024, 700};

bool fits(ScreenSize size, ScreenSize available)
{
	return size.width <= available.width && size.height <= available.height;
}
} // namespace

Display::Display(render::Renderer& renderer, const GraphicsSettings& settings, std::optional<SDL_Point> position) : renderer(renderer), settings(settings)
{
	int count = 0;
	SDL_Window** const windows = SDL_GetWindows(&count);
	if (count > 0) window = windows[0];
	SDL_free(windows);
	// the full screen is the one that it is on
	if (position) SDL_SetWindowPosition(window, position->x, position->y);
	apply_rendering();
	if (settings.is_fullscreen) apply_window();
}

SDL_Point Display::get_position() const
{
	SDL_Point position{};
	SDL_GetWindowPosition(window, &position.x, &position.y);
	return position;
}

GraphicsSettings Display::get_settings() const
{
	GraphicsSettings current = settings;
	const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
	current.is_fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
	int width = 0;
	int height = 0;
	if ((flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)) == 0 && SDL_GetWindowSize(window, &width, &height)) current.window_size = {width, height};
	return current;
}

void Display::apply(const GraphicsSettings& new_settings)
{
	const GraphicsSettings old_settings = get_settings();
	settings = new_settings;
	if (new_settings.is_fullscreen != old_settings.is_fullscreen || (new_settings.is_fullscreen ? new_settings.fullscreen_size != old_settings.fullscreen_size : new_settings.window_size != old_settings.window_size)) apply_window();
	if (new_settings.shadows != old_settings.shadows || new_settings.sample_count != old_settings.sample_count || new_settings.limits_frame_rate != old_settings.limits_frame_rate) apply_rendering();
}

void Display::toggle_fullscreen()
{
	GraphicsSettings new_settings = get_settings();
	new_settings.is_fullscreen = !new_settings.is_fullscreen;
	apply(new_settings);
}

void Display::apply_window()
{
	bool is_done = true;
	if (settings.is_fullscreen)
	{
		// without a mode, it covers the display as it is
		SDL_DisplayMode mode;
		const bool has_mode = settings.fullscreen_size && SDL_GetClosestFullscreenDisplayMode(SDL_GetDisplayForWindow(window), settings.fullscreen_size->width, settings.fullscreen_size->height, 0.0f, false, &mode);
		is_done = SDL_SetWindowFullscreenMode(window, has_mode ? &mode : nullptr) && SDL_SetWindowFullscreen(window, true);
	}
	else
	{
		is_done = SDL_SetWindowFullscreen(window, false);
		// it has its old size back only after that
		SDL_SyncWindow(window);
		if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0) SDL_RestoreWindow(window);
		is_done = SDL_SetWindowSize(window, settings.window_size.width, settings.window_size.height) && is_done;
		SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	}
	if (!is_done) spdlog::warn("The window can't be changed: {}", SDL_GetError());
	SDL_SyncWindow(window);
	renderer.request_resize();
}

void Display::apply_rendering()
{
	constexpr uint32_t low_resolution = 2048;
	constexpr uint32_t high_resolution = 4096;
	renderer.set_shadow_resolution(settings.shadows == ShadowQuality::Off ? 0 : settings.shadows == ShadowQuality::Low ? low_resolution : high_resolution);
	renderer.set_sample_count(settings.sample_count);
	renderer.set_frame_limit(settings.limits_frame_rate);
}

std::vector<ScreenSize> Display::find_sizes(bool is_fullscreen) const
{
	std::vector<ScreenSize> sizes;
	const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
	int count = 0;
	SDL_DisplayMode** const modes = SDL_GetFullscreenDisplayModes(display, &count);
	for (int i = 0; i < count; i++) sizes.push_back({modes[i]->w, modes[i]->h});
	SDL_free(modes);
	if (!is_fullscreen)
	{
		sizes.insert(sizes.end(), usual_sizes.begin(), usual_sizes.end());
		SDL_Rect area;
		if (SDL_GetDisplayUsableBounds(display, &area)) std::erase_if(sizes, [&](ScreenSize size) { return !fits(size, {area.w, area.h}); });
		sizes.push_back(get_settings().window_size);
	}
	std::erase_if(sizes, [&](ScreenSize size) { return !fits(min_size, size) && size != settings.window_size; });
	std::ranges::sort(sizes, std::greater());
	const auto repeated = std::ranges::unique(sizes);
	sizes.erase(repeated.begin(), repeated.end());
	return sizes;
}
} // namespace app
