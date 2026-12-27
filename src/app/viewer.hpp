#pragma once

#include "render/renderer.hpp"
#include "vkte_window/event_handler.hpp"

namespace app
{
// Something to look at in the window.
class Viewer
{
public:
	virtual ~Viewer() = default;
	virtual void handle_input(const vkte::EventHandler& event_handler, float seconds) = 0;
	virtual render::View get_view(vk::Extent2D resolution) const = 0;
	// While Windows doesn't let the program draw, such as while its window is moved. Only what others depend on goes on.
	virtual void keep_going(float) {}
	// while nothing can be drawn as the window isn't shown
	virtual void go_on_unseen(float seconds) { keep_going(seconds); }
	virtual void draw_debug_ui() = 0;
	// on top of everything, with ImGui's draw lists, even while the debug window is hidden
	virtual void draw_overlay() {}
	// whether the player is through with it
	virtual bool is_done() const { return false; }
};
} // namespace app
