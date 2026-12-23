#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <imgui.h>

#include "app/net_game.hpp"
#include "app/ui.hpp"
#include "net/message.hpp"

namespace app
{
// What the people in a multiplayer game write to each other.
class ChatBox
{
public:
	explicit ChatBox(Ui& ui) : ui(ui) {}

	// Before the game, within the current window from the cursor on. The colors are by player, as in GameData::colors.
	void draw(NetGame& game, std::span<const uint32_t> colors, ImVec2 size);
	// During it, at the left above this height: new lines for a while, and all of them with a field to write while it is open.
	void draw_in_game(NetGame& game, std::span<const uint32_t> colors, float bottom);
	void open();
	bool is_open() const { return is_writing; }

private:
	Ui& ui;
	std::array<char, net::max_chat_size + 1> text{};
	bool is_writing = false;
	bool wants_focus = false;
	std::size_t shown_lines = 0;

	// returns whether the player is done with it
	bool draw_field(NetGame& game, float width);
	void draw_line(const NetGame::ChatLine& line, std::span<const uint32_t> colors);
};
} // namespace app
