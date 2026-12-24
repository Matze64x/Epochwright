#include "app/mouse_pointer.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_surface.h>

#include "app/input_script.hpp"
#include "app/second_game.hpp"
#include "app/second_pictures.hpp"
#include "formats/sst.hpp"
#include "spdlog/spdlog.h"

namespace app
{
namespace
{
// by Pointer
constexpr std::array<const char*, std::size_t(Pointer::Count)> names{"normal", "attack", "attack ground", "convert", "gather", "build", "board transport", "leave transport", "invalid"};

// the others point with their upper left corner
bool is_centered(Pointer pointer)
{
	return pointer == Pointer::Invalid;
}
} // namespace

MousePointer::MousePointer(const GameData& data, render::Renderer& renderer) : renderer(renderer), is_drawn(InputScript::is_prepared())
{
	for (std::size_t i = 0; i < count; i++)
	{
		const std::string name = "textures/" + std::string(names[i]) + " pointer.tga";
		if (data.second_game) images[i] = data.second_game->load_sprite(find_second_picture(name));
		else if (const formats::SsaArchive::Entry* const entry = data.archive.find(name)) images[i] = formats::read_pointer(data.archive.read(*entry));
	}
	ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
}

MousePointer::~MousePointer()
{
	ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
	// before its cursors are gone
	SDL_SetCursor(SDL_GetDefaultCursor());
}

void MousePointer::show(Pointer pointer, float scale)
{
	// smaller ones could hardly be recognized
	scale = std::clamp(scale, 1.0f, 4.0f);
	if (is_drawn)
	{
		const std::optional<formats::PixelImage>& image = images[std::size_t(pointer)];
		if (!image) return;
		ImTextureID& texture = textures[std::size_t(pointer)];
		if (texture == 0) texture = renderer.add_ui_texture(*image);
		const ImVec2 size(float(image->width) * scale, float(image->height) * scale);
		ImVec2 position = ImGui::GetIO().MousePos;
		if (is_centered(pointer)) position = ImVec2(position.x - size.x / 2.0f, position.y - size.y / 2.0f);
		ImGui::GetForegroundDrawList()->AddImage(texture, position, ImVec2(position.x + size.x, position.y + size.y));
		return;
	}
	if (scale != cursor_scale)
	{
		SDL_SetCursor(SDL_GetDefaultCursor());
		for (std::unique_ptr<SDL_Cursor, CursorDestroyer>& cursor : cursors) cursor.reset();
		cursor_scale = scale;
		shown.reset();
	}
	if (shown == pointer) return;
	SDL_Cursor* const cursor = find_cursor(pointer);
	SDL_SetCursor(cursor ? cursor : SDL_GetDefaultCursor());
	shown = pointer;
}

SDL_Cursor* MousePointer::find_cursor(Pointer pointer)
{
	std::optional<formats::PixelImage>& image = images[std::size_t(pointer)];
	std::unique_ptr<SDL_Cursor, CursorDestroyer>& cursor = cursors[std::size_t(pointer)];
	if (cursor || !image) return cursor.get();
	const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(SDL_CreateSurfaceFrom(int(image->width), int(image->height), SDL_PIXELFORMAT_RGBA32, image->pixels.data(), int(image->width) * 4), SDL_DestroySurface);
	if (!surface) return nullptr;
	const int width = int(std::lround(float(image->width) * cursor_scale));
	const int height = int(std::lround(float(image->height) * cursor_scale));
	const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> scaled(SDL_ScaleSurface(surface.get(), width, height, SDL_SCALEMODE_LINEAR), SDL_DestroySurface);
	if (!scaled) return nullptr;
	cursor.reset(SDL_CreateColorCursor(scaled.get(), is_centered(pointer) ? width / 2 : 0, is_centered(pointer) ? height / 2 : 0));
	if (!cursor) spdlog::warn("A mouse pointer can't be used: {}", SDL_GetError());
	return cursor.get();
}
} // namespace app
