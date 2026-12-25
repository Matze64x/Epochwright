#include "app/key_bindings.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include <imgui.h>

namespace app
{
const std::array<KeyActionInfo, key_action_count> key_actions{{
	{"menu", "Menu, or cancel", "Game", {SDLK_ESCAPE}},
	{"pause", "Pause", nullptr, {SDLK_PAUSE, SDLK_F10}},
	{"faster", "Faster", nullptr, {SDLK_KP_PLUS}},
	{"slower", "Slower", nullptr, {SDLK_KP_MINUS}},
	{"fullscreen", "Full screen or window", nullptr, {SDLK_F11}},
	{"cheats", "Cheats", nullptr, {SDLK_F2}},
	{"objectives", "Objectives of a mission", nullptr, {SDLK_F3}},
	{"diplomacy", "Players and allies", nullptr, {SDLK_F4}},
	{"skip_cinematic", "Skip a cinematic, or chat", nullptr, {SDLK_RETURN}},
	{"debug_window", "Technical details", nullptr, {SDLK_F1}},
	{"move_up", "Move up", "Camera", {SDLK_UP, SDLK_W}},
	{"move_down", "Move down", nullptr, {SDLK_DOWN, SDLK_S}},
	{"move_left", "Move left", nullptr, {SDLK_LEFT, SDLK_A}},
	{"move_right", "Move right", nullptr, {SDLK_RIGHT, SDLK_D}},
	{"drag_camera", "Move with the mouse (hold)", nullptr, {mouse_button_bit | SDL_BUTTON_MIDDLE}},
	{"last_attack", "Go to the latest attack", nullptr, {SDLK_SPACE}},
	{"show_all", "Show the whole map", nullptr, {SDLK_HOME}},
	{"idle_citizen", "Select an idle citizen", "Selection", {SDLK_TAB}},
	{"add", "Add to it, queue orders, train five (hold)", nullptr, {SDLK_LSHIFT}},
	{"set_group", "Set a group (hold, with its key)", nullptr, {SDLK_LCTRL}},
	{"group_0", "Group 0", nullptr, {SDLK_0}},
	{"group_1", "Group 1", nullptr, {SDLK_1}},
	{"group_2", "Group 2", nullptr, {SDLK_2}},
	{"group_3", "Group 3", nullptr, {SDLK_3}},
	{"group_4", "Group 4", nullptr, {SDLK_4}},
	{"group_5", "Group 5", nullptr, {SDLK_5}},
	{"group_6", "Group 6", nullptr, {SDLK_6}},
	{"group_7", "Group 7", nullptr, {SDLK_7}},
	{"group_8", "Group 8", nullptr, {SDLK_8}},
	{"group_9", "Group 9", nullptr, {SDLK_9}},
	{"attack_move", "Attack on the way", "Orders", {SDLK_Q}, WithUnits},
	{"move", "Move", nullptr, {SDLK_M}, WithUnits | WithCitizens},
	{"stop", "Stop", nullptr, {SDLK_X}, WithUnits | WithCitizens},
	{"hold_position", "Stop and hold position", nullptr, {SDLK_H}, WithUnits},
	{"patrol", "Patrol", nullptr, {SDLK_P}, WithUnits | WithCitizens},
	{"guard_target", "Guard somebody", nullptr, {SDLK_G}, WithUnits},
	{"scout", "Scout", nullptr, {SDLK_C}, WithUnits},
	{"unload", "Unload at the mouse", nullptr, {SDLK_U}, WithUnits | WithCitizens},
	{"ability", "Use the special ability", nullptr, {SDLK_F}, WithUnits | WithCitizens},
	{"destroy", "Destroy (hold)", nullptr, {SDLK_DELETE}},
	{"turn_gate", "Turn a building while placing it", nullptr, {SDLK_R}},
	{"aggressive", "Behavior: aggressive", nullptr, {}},
	{"guard", "Behavior: defensive", nullptr, {}},
	{"peaceful", "Behavior: peaceful", nullptr, {}},
	{"build_town", "Town", "Groups of buildings", {place_bit | SDL_SCANCODE_Q}, WithCitizens},
	{"build_knowledge", "Knowledge", nullptr, {place_bit | SDL_SCANCODE_E}, WithCitizens},
	{"build_wonders", "Wonders", nullptr, {place_bit | SDL_SCANCODE_R}, WithCitizens},
	{"build_army", "Army", nullptr, {place_bit | SDL_SCANCODE_Z}, WithCitizens},
	{"build_fleet", "Ships and aircraft", nullptr, {place_bit | SDL_SCANCODE_C}, WithCitizens},
	{"build_defense", "Defense", nullptr, {place_bit | SDL_SCANCODE_V}, WithCitizens},
	{"build_special", "Special", nullptr, {place_bit | SDL_SCANCODE_B}, WithCitizens},
	{"button_1", "Button 1", "Buttons above the panel", {place_bit | SDL_SCANCODE_Q}, WithButtons},
	{"button_2", "Button 2", nullptr, {place_bit | SDL_SCANCODE_E}, WithButtons},
	{"button_3", "Button 3", nullptr, {place_bit | SDL_SCANCODE_R}, WithButtons},
	{"button_4", "Button 4", nullptr, {place_bit | SDL_SCANCODE_T}, WithButtons},
	{"button_5", "Button 5", nullptr, {place_bit | SDL_SCANCODE_F}, WithButtons},
	{"button_6", "Button 6", nullptr, {place_bit | SDL_SCANCODE_G}, WithButtons},
	{"button_7", "Button 7", nullptr, {place_bit | SDL_SCANCODE_H}, WithButtons},
	{"button_8", "Button 8", nullptr, {place_bit | SDL_SCANCODE_J}, WithButtons},
	{"button_9", "Button 9", nullptr, {place_bit | SDL_SCANCODE_Z}, WithButtons},
	{"button_10", "Button 10", nullptr, {place_bit | SDL_SCANCODE_X}, WithButtons},
	{"button_11", "Button 11", nullptr, {place_bit | SDL_SCANCODE_C}, WithButtons},
	{"button_12", "Button 12", nullptr, {place_bit | SDL_SCANCODE_V}, WithButtons}
}};

namespace
{
// none for what isn't a key, and for the buttons that select and give orders
KeyCode get_key(const SDL_Event& event)
{
	if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) return event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT ? 0 : mouse_button_bit | event.button.button;
	if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) return 0;
	switch (event.key.key)
	{
	// both are the same
	case SDLK_RSHIFT: return SDLK_LSHIFT;
	case SDLK_RCTRL: return SDLK_LCTRL;
	case SDLK_RALT: return SDLK_LALT;
	// the equals key has the plus with shift on some layouts
	case SDLK_PLUS:
	case SDLK_EQUALS: return SDLK_KP_PLUS;
	case SDLK_MINUS: return SDLK_KP_MINUS;
	default: return event.key.key;
	}
}
} // namespace

namespace
{
// what the key at this place is on the current keyboard, as get_key() would tell
KeyCode resolve(KeyCode key)
{
	return (key & mouse_button_bit) == 0 && (key & place_bit) != 0 ? KeyCode(SDL_GetKeyFromScancode(SDL_Scancode(key & ~place_bit), SDL_KMOD_NONE, false)) : key;
}
} // namespace

KeyMap get_usual_keys()
{
	KeyMap map;
	std::ranges::transform(key_actions, map.begin(), &KeyActionInfo::usual_keys);
	return map;
}

std::string get_key_name(KeyCode key)
{
	key = resolve(key);
	switch (key)
	{
	case 0: return "";
	case SDLK_LSHIFT: return "Shift";
	case SDLK_LCTRL: return "Ctrl";
	case SDLK_LALT: return "Alt";
	case SDLK_KP_PLUS: return "+";
	case SDLK_KP_MINUS: return "-";
	case mouse_button_bit | SDL_BUTTON_MIDDLE: return "Middle mouse button";
	default: break;
	}
	if ((key & mouse_button_bit) != 0) return std::format("Mouse button {}", key & ~mouse_button_bit);
	const std::string name = SDL_GetKeyName(key);
	return name.empty() ? std::format("Key {}", key) : name;
}

bool KeyBindings::dispatch_event(const SDL_Event& event)
{
	// the window gets no releases while another one has the focus
	if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) down_keys.clear();
	const KeyCode key = get_key(event);
	if (key == 0) return false;
	const bool is_mouse = (key & mouse_button_bit) != 0;
	if (event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
	{
		std::erase(down_keys, key);
		return false;
	}
	if (!is_mouse && event.key.repeat) return is_choosing;
	if (is_choosing)
	{
		is_choosing = false;
		chosen_key = key;
		return true;
	}
	if (is_mouse ? ImGui::GetIO().WantCaptureMouse : ImGui::GetIO().WantCaptureKeyboard) return false;
	if (!std::ranges::contains(down_keys, key)) down_keys.push_back(key);
	pressed_keys.push_back(key);
	return false;
}

bool KeyBindings::contains(const std::vector<KeyCode>& keys, KeyAction action) const
{
	return std::ranges::any_of(map[std::size_t(action)], [&](KeyCode key) { return key != 0 && std::ranges::contains(keys, resolve(key)); });
}

bool KeyBindings::is_down(KeyAction action) const
{
	return contains(down_keys, action);
}

bool KeyBindings::was_pressed(KeyAction action) const
{
	return contains(pressed_keys, action);
}

std::string KeyBindings::get_name(KeyAction action) const
{
	const std::array<KeyCode, 2>& keys = map[std::size_t(action)];
	return get_key_name(keys[0] != 0 ? keys[0] : keys[1]);
}

bool KeyBindings::can_bind(KeyAction action, std::size_t index, KeyCode key) const
{
	// nobody could get back here without it
	const std::array<KeyCode, 2>& menu_keys = map[std::size_t(KeyAction::Menu)];
	if (action == KeyAction::Menu) return key != 0 || menu_keys[1 - index] != 0;
	return key == 0 || !std::ranges::contains(menu_keys, resolve(key)) || std::ranges::count(menu_keys, 0u) == 0;
}

std::optional<KeyAction> KeyBindings::bind(KeyAction action, std::size_t index, KeyCode key)
{
	if (!can_bind(action, index, key)) return std::nullopt;
	std::optional<KeyAction> old_action;
	for (std::size_t i = 0; i < map.size() && key != 0; i++)
	{
		if ((key_actions[i].situations & key_actions[std::size_t(action)].situations) == 0) continue;
		for (KeyCode& other : map[i])
		{
			if (resolve(other) != resolve(key)) continue;
			other = 0;
			if (KeyAction(i) != action) old_action = KeyAction(i);
		}
	}
	map[std::size_t(action)][index] = key;
	return old_action;
}

void KeyBindings::start_choosing()
{
	is_choosing = true;
	chosen_key.reset();
}

std::optional<KeyCode> KeyBindings::take_chosen_key()
{
	return std::exchange(chosen_key, std::nullopt);
}
} // namespace app
