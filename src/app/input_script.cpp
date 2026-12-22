#include "app/input_script.hpp"

#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace app
{
InputScript::InputScript(const std::string& path)
{
	std::ifstream file(path);
	if (!file) throw std::runtime_error("Failed to open " + path);
	std::string line;
	for (int line_number = 1; std::getline(file, line); line_number++)
	{
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.empty() || line[0] == '#') continue;
		const auto fail = [&] { return std::runtime_error(std::format("Line {} of {} is invalid: {}", line_number, path, line)); };
		std::istringstream words(line);
		uint32_t frame = 0;
		std::string command;
		if (!(words >> frame >> command)) throw fail();
		if (command == "move")
		{
			float x = 0.0f;
			float y = 0.0f;
			if (!(words >> x >> y)) throw fail();
			add_motion(frame, x, y);
		}
		else if (command == "click")
		{
			std::string name;
			float x = 0.0f;
			float y = 0.0f;
			if (!(words >> name >> x >> y) || (name != "left" && name != "right" && name != "middle")) throw fail();
			const uint8_t button = name == "left" ? SDL_BUTTON_LEFT : name == "right" ? SDL_BUTTON_RIGHT : SDL_BUTTON_MIDDLE;
			// the interface has to notice each of these steps
			add_motion(frame, x, y);
			add_button(frame + 2, button, true, x, y);
			add_button(frame + 4, button, false, x, y);
		}
		else if (command == "drag")
		{
			float first_x = 0.0f;
			float first_y = 0.0f;
			float second_x = 0.0f;
			float second_y = 0.0f;
			if (!(words >> first_x >> first_y >> second_x >> second_y)) throw fail();
			add_motion(frame, first_x, first_y);
			add_button(frame + 2, SDL_BUTTON_LEFT, true, first_x, first_y);
			add_motion(frame + 4, second_x, second_y);
			add_button(frame + 6, SDL_BUTTON_LEFT, false, second_x, second_y);
		}
		else if (command == "key" || command == "hold" || command == "release")
		{
			std::string name;
			std::getline(words >> std::ws, name);
			const SDL_Keycode key = SDL_GetKeyFromName(name.c_str());
			if (key == SDLK_UNKNOWN) throw fail();
			if (command != "release") add_key(frame, key, true);
			if (command != "hold") add_key(command == "key" ? frame + 1 : frame, key, false);
		}
		else if (command == "type")
		{
			std::string text;
			std::getline(words >> std::ws, text);
			if (text.empty()) throw fail();
			SDL_Event event{};
			event.type = SDL_EVENT_TEXT_INPUT;
			event.text.text = texts.emplace_back(std::move(text)).c_str();
			events[frame].push_back(event);
		}
		else if (command == "wheel")
		{
			SDL_Event event{};
			event.type = SDL_EVENT_MOUSE_WHEEL;
			if (!(words >> event.wheel.y)) throw fail();
			events[frame].push_back(event);
		}
		else if (command == "screenshot")
		{
			std::string name;
			std::getline(words >> std::ws, name);
			if (name.empty()) throw fail();
			screenshots[frame] = name;
		}
		else throw fail();
	}
}

void InputScript::prepare()
{
	SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
}

bool InputScript::is_prepared()
{
	return !SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, true);
}

void InputScript::play(uint32_t frame, const std::function<void(const std::string&)>& request_screenshot)
{
	if (const auto screenshot = screenshots.find(frame); screenshot != screenshots.end()) request_screenshot(screenshot->second);
	const auto frame_events = events.find(frame);
	if (frame_events == events.end()) return;
	SDL_WindowID window = 0;
	int window_count = 0;
	SDL_Window** const windows = SDL_GetWindows(&window_count);
	if (window_count > 0) window = SDL_GetWindowID(windows[0]);
	SDL_free(windows);
	for (SDL_Event event : frame_events->second)
	{
		// at the same place in all of these events
		event.window.windowID = window;
		SDL_PushEvent(&event);
	}
	// so that a frame which couldn't be drawn doesn't repeat them
	events.erase(frame_events);
}

void InputScript::add_motion(uint32_t frame, float x, float y)
{
	SDL_Event event{};
	event.type = SDL_EVENT_MOUSE_MOTION;
	event.motion.x = x;
	event.motion.y = y;
	events[frame].push_back(event);
}

void InputScript::add_button(uint32_t frame, uint8_t button, bool is_down, float x, float y)
{
	SDL_Event event{};
	event.type = is_down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
	event.button.button = button;
	event.button.down = is_down;
	event.button.clicks = 1;
	event.button.x = x;
	event.button.y = y;
	events[frame].push_back(event);
}

void InputScript::add_key(uint32_t frame, SDL_Keycode key, bool is_down)
{
	SDL_Event event{};
	event.type = is_down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	event.key.key = key;
	event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
	event.key.down = is_down;
	// the interface looks at these instead of the keys
	const SDL_Keymod modifier = key == SDLK_LCTRL ? SDL_KMOD_LCTRL : key == SDLK_LSHIFT ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
	held_modifiers = SDL_Keymod(is_down ? held_modifiers | modifier : held_modifiers & ~modifier);
	event.key.mod = held_modifiers;
	events[frame].push_back(event);
}
} // namespace app
