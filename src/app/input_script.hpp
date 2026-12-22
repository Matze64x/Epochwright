#pragma once

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

namespace app
{
// Mouse and keyboard input from a file, for automated checks of everything that a player can do. Every line has the number of a
// frame and what happens in it; positions are in window coordinates:
//   10 move 800 450
//   20 click left 800 450
//   30 drag 100 100 500 400
//   40 key Escape
//   50 hold Left Shift     (until "release")
//   60 release Left Shift
//   70 wheel 2
//   75 type some text
//   80 screenshot frame.ppm
class InputScript
{
public:
	// throws a std::runtime_error if the file can't be read or a line isn't valid
	explicit InputScript(const std::string& path);

	// The window shouldn't get the focus while it runs, as the real mouse would interfere. Has to be called before it is created.
	static void prepare();
	static bool is_prepared();
	// puts the events of the frame into SDL's queue
	void play(uint32_t frame, const std::function<void(const std::string&)>& request_screenshot);

private:
	std::map<uint32_t, std::vector<SDL_Event>> events;
	std::map<uint32_t, std::string> screenshots;
	// what the events refer to, which must not move
	std::list<std::string> texts;
	// up to the line that is being read
	SDL_Keymod held_modifiers = SDL_KMOD_NONE;

	void add_motion(uint32_t frame, float x, float y);
	void add_button(uint32_t frame, uint8_t button, bool is_down, float x, float y);
	void add_key(uint32_t frame, SDL_Keycode key, bool is_down);
};
} // namespace app
