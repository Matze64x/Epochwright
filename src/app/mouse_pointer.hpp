#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

#include <SDL3/SDL_mouse.h>
#include <imgui.h>

#include "app/game_data.hpp"
#include "render/renderer.hpp"

namespace app
{
// what a click would do
enum class Pointer
{
	Normal,
	Attack,
	AttackMove,
	Convert,
	Gather,
	Build,
	Board,
	Unload,
	Invalid,
	Count
};

// The original's mouse pointers. While it exists, ImGui doesn't change the pointer.
class MousePointer
{
public:
	MousePointer(const GameData& data, render::Renderer& renderer);
	~MousePointer();
	MousePointer(const MousePointer&) = delete;
	MousePointer& operator=(const MousePointer&) = delete;

	// has to be called while ImGui draws, in every frame
	void show(Pointer pointer, float scale);

private:
	struct CursorDestroyer
	{
		void operator()(SDL_Cursor* cursor) const { SDL_DestroyCursor(cursor); }
	};
	static constexpr std::size_t count = std::size_t(Pointer::Count);

	render::Renderer& renderer;
	// none for those that the game doesn't have
	std::array<std::optional<formats::PixelImage>, count> images;
	// for the current scale
	std::array<std::unique_ptr<SDL_Cursor, CursorDestroyer>, count> cursors;
	float cursor_scale = 0.0f;
	std::optional<Pointer> shown;
	// Screenshots don't contain the system's pointer, and scripts don't move it. It is drawn for them instead.
	bool is_drawn;
	std::array<ImTextureID, count> textures{};

	SDL_Cursor* find_cursor(Pointer pointer);
};
} // namespace app
