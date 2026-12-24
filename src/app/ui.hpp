#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>

#include "formats/ssa.hpp"
#include "formats/sst.hpp"
#include "app/game_data.hpp"
#include "app/key_bindings.hpp"
#include "app/mouse_pointer.hpp"
#include "render/renderer.hpp"
#include "sim/command.hpp"
#include "sim/rules.hpp"

namespace app
{
// a part of a texture, for ImGui
struct UiImage
{
	ImTextureID texture = 0;
	ImVec2 first{0.0f, 0.0f};
	ImVec2 second{1.0f, 1.0f};
};

struct UiFonts
{
	// the same font for different heights of the window, the smallest first
	std::vector<ImFont*> titles;
	std::vector<ImFont*> texts;

	// fits the current height of the window
	ImFont* get_title() const;
	ImFont* get_text() const;

	// from the system; has to be called once, after the renderer is created
	static UiFonts load();
};

// What the menus and the game's interface are drawn with: the original's pictures, and a font of the system.
class Ui
{
public:
	Ui(const GameData& data, render::Renderer& renderer, const UiFonts& fonts, const KeyBindings& keys);

	const GameData& get_data() const { return data; }
	const KeyBindings& get_keys() const { return keys; }
	// how groups go and stand, which stays the same from game to game
	sim::Formation& get_formation() { return formation; }
	ImFont* get_title_font() const { return fonts.get_title(); }
	ImFont* get_text_font() const { return fonts.get_text(); }
	// everything is laid out for a height of 1080
	static float get_scale();

	// loads it when it is first used; none if the game doesn't have it
	// that of the player, whose pictures are shown; only in the second game
	void set_region(uint32_t new_region) { region = new_region; }
	// and one of its images, as animations have several
	std::optional<UiImage> find_image(const std::string& path, std::size_t index = 0);
	// the same for one from elsewhere, which is only made if it isn't known yet
	std::optional<UiImage> find_picture(const std::string& name, const std::function<std::optional<formats::PixelImage>()>& load);
	// where it looks for what the game doesn't have
	void add_images(const std::filesystem::path& archive) { more_images.emplace(archive); }
	// which main menu the player wants; none if there is only one
	std::optional<bool> shows_expansion_title() const { return expansion_title; }
	void show_expansion_title(bool is_shown) { expansion_title = is_shown; }
	// has to be called while something is drawn, in every frame
	void show_pointer(Pointer new_pointer) { pointer.show(new_pointer, get_scale()); }
	// fills the screen and cuts off what is too much
	static void draw_full_picture(const UiImage& image, float ratio);
	// one of the pictures that fill the screen, which are cut into 3 x 4 parts
	void draw_background(const std::string& path);
	// in the frame of the original's buttons
	bool draw_button(const char* label, ImVec2 size, bool is_enabled = true) { return draw_framed_button(label, size, is_enabled, find_button_frame()); }
	// looks the same but for the frame, which not every game has
	static bool draw_framed_button(const char* label, ImVec2 size, bool is_enabled, const std::optional<UiImage>& frame);
	std::optional<UiImage> find_button_frame() { return find_image("textures/eegenericbutton"); }
	// a stretch of stone with a wooden border on top, from the original's status bar
	void draw_panel(ImDrawList* list, ImVec2 lower, ImVec2 upper);
	// by sim::Resource, then for the population
	std::optional<UiImage> find_resource_icon(std::size_t index);

private:
	uint32_t region = 0;
	const KeyBindings& keys;
	sim::Formation formation;
	std::optional<formats::SsaArchive> more_images;
	std::optional<bool> expansion_title;
	const GameData& data;
	render::Renderer& renderer;
	UiFonts fonts;
	MousePointer pointer;
	std::map<std::pair<std::string, std::size_t>, std::optional<UiImage>> images;
};
} // namespace app
