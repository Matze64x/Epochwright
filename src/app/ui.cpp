#include "app/ui.hpp"

#include <spdlog/spdlog.h>

#include "app/second_game.hpp"
#include "app/second_pictures.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <span>
#include <string_view>

#include "formats/sst.hpp"

namespace app
{
namespace
{
// for titles and buttons, and one that reads well when it is small; on Linux, every distribution has its own directories
constexpr std::array<const char*, 13> title_font_paths{
	"C:/Windows/Fonts/georgiab.ttf",
	"/usr/share/fonts/TTF/DejaVuSerif-Bold.ttf",
	"/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
	"/usr/share/fonts/dejavu-serif-fonts/DejaVuSerif-Bold.ttf",
	"/usr/share/fonts/truetype/DejaVuSerif-Bold.ttf",
	"/usr/share/fonts/noto/NotoSerif-Bold.ttf",
	"/usr/share/fonts/truetype/noto/NotoSerif-Bold.ttf",
	"/usr/share/fonts/google-noto/NotoSerif-Bold.ttf",
	"/usr/share/fonts/truetype/NotoSerif-Bold.ttf",
	"/usr/share/fonts/liberation/LiberationSerif-Bold.ttf",
	"/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",
	"/usr/share/fonts/liberation-serif-fonts/LiberationSerif-Bold.ttf",
	"/usr/share/fonts/truetype/LiberationSerif-Bold.ttf"
};
constexpr std::array<const char*, 14> text_font_paths{
	"C:/Windows/Fonts/seguisb.ttf",
	"C:/Windows/Fonts/segoeuib.ttf",
	"/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
	"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
	"/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
	"/usr/share/fonts/truetype/DejaVuSans-Bold.ttf",
	"/usr/share/fonts/noto/NotoSans-Bold.ttf",
	"/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
	"/usr/share/fonts/google-noto/NotoSans-Bold.ttf",
	"/usr/share/fonts/truetype/NotoSans-Bold.ttf",
	"/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
	"/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
	"/usr/share/fonts/liberation-sans-fonts/LiberationSans-Bold.ttf",
	"/usr/share/fonts/truetype/LiberationSans-Bold.ttf"
};
// Georgia's digits go below the line, so that a 0 looks like an o
constexpr std::array<const char*, 1> title_digit_paths{"C:/Windows/Fonts/cambriab.ttf"};
// the letters of all languages of the game that these fonts have, and dashes, quotation marks and the like
constexpr std::array<ImWchar, 7> text_ranges{0x20, 0x17f, 0x400, 0x45f, 0x2010, 0x2026, 0};
constexpr std::array<ImWchar, 9> ranges_without_digits{0x20, 0x2f, 0x3a, 0x17f, 0x400, 0x45f, 0x2010, 0x2026, 0};
constexpr std::array<ImWchar, 3> digit_ranges{0x30, 0x39, 0};
constexpr float reference_height = 1080.0f;
constexpr float min_reference_width = 1700.0f;
constexpr float title_size = 34.0f;
constexpr float text_size = 20.0f;
constexpr float min_text_size = 13.0f;
constexpr std::array<float, 4> font_scales{0.67f, 1.0f, 1.34f, 2.0f};
constexpr float background_ratio = 4.0f / 3.0f;
constexpr ImU32 white = IM_COL32(255, 255, 255, 255);

// The next larger one, as shrinking looks better.
ImFont* choose_font(const std::vector<ImFont*>& fonts, float size)
{
	const float scale = Ui::get_scale();
	std::size_t index = 0;
	while (index + 1 < fonts.size() && font_scales[index] < scale - 0.01f) index++;
	fonts[index]->Scale = std::max(size * scale, min_text_size) / (size * font_scales[index]);
	return fonts[index];
}

const char* find_font(std::span<const char* const> paths)
{
	const auto path = std::ranges::find_if(paths, [](const char* p) { return std::filesystem::exists(p); });
	return path == paths.end() ? nullptr : *path;
}

ImFont* add_font(const char* path, float size, const ImWchar* ranges)
{
	if (path) return ImGui::GetIO().Fonts->AddFontFromFileTTF(path, size, nullptr, ranges);
	ImFontConfig config;
	config.SizePixels = size;
	return ImGui::GetIO().Fonts->AddFontDefault(&config);
}

ImFont* add_title_font(float size)
{
	const char* const path = find_font(title_font_paths);
	const char* const digit_path = find_font(title_digit_paths);
	if (!path || !digit_path) return add_font(path, size, text_ranges.data());
	ImFont* const font = add_font(path, size, ranges_without_digits.data());
	ImFontConfig config;
	config.MergeMode = true;
	ImGui::GetIO().Fonts->AddFontFromFileTTF(digit_path, size, &config, digit_ranges.data());
	return font;
}

// light text on dark brown everywhere, whatever is behind it
void set_colors()
{
	ImGuiStyle& style = ImGui::GetStyle();
	// empty fields and check boxes would hardly be seen without
	style.FrameBorderSize = 1.0f;
	style.PopupBorderSize = 1.0f;
	const auto set = [&](ImGuiCol index, ImU32 color) { style.Colors[index] = ImGui::ColorConvertU32ToFloat4(color); };
	set(ImGuiCol_Text, IM_COL32(248, 240, 222, 255));
	set(ImGuiCol_TextDisabled, IM_COL32(178, 165, 142, 255));
	set(ImGuiCol_TextSelectedBg, IM_COL32(150, 105, 45, 255));
	set(ImGuiCol_WindowBg, IM_COL32(30, 22, 14, 240));
	set(ImGuiCol_PopupBg, IM_COL32(30, 22, 14, 250));
	set(ImGuiCol_Border, IM_COL32(120, 95, 60, 255));
	set(ImGuiCol_TitleBg, IM_COL32(60, 44, 25, 255));
	set(ImGuiCol_TitleBgActive, IM_COL32(85, 62, 33, 255));
	set(ImGuiCol_FrameBg, IM_COL32(66, 49, 29, 255));
	set(ImGuiCol_FrameBgHovered, IM_COL32(88, 65, 37, 255));
	set(ImGuiCol_FrameBgActive, IM_COL32(100, 74, 41, 255));
	set(ImGuiCol_Button, IM_COL32(105, 76, 38, 255));
	set(ImGuiCol_ButtonHovered, IM_COL32(135, 98, 48, 255));
	set(ImGuiCol_ButtonActive, IM_COL32(85, 61, 30, 255));
	set(ImGuiCol_Header, IM_COL32(105, 76, 38, 255));
	set(ImGuiCol_HeaderHovered, IM_COL32(125, 90, 44, 255));
	set(ImGuiCol_HeaderActive, IM_COL32(85, 61, 30, 255));
	set(ImGuiCol_CheckMark, IM_COL32(255, 210, 120, 255));
	set(ImGuiCol_SliderGrab, IM_COL32(200, 150, 75, 255));
	set(ImGuiCol_SliderGrabActive, IM_COL32(235, 185, 100, 255));
	set(ImGuiCol_ScrollbarBg, IM_COL32(20, 15, 9, 200));
	set(ImGuiCol_ScrollbarGrab, IM_COL32(120, 90, 50, 255));
	set(ImGuiCol_ScrollbarGrabHovered, IM_COL32(150, 112, 62, 255));
	set(ImGuiCol_ScrollbarGrabActive, IM_COL32(170, 128, 72, 255));
	set(ImGuiCol_Separator, IM_COL32(120, 95, 60, 255));
}
} // namespace

UiFonts UiFonts::load()
{
	// the first one is for the debug window
	ImGui::GetIO().Fonts->AddFontDefault();
	// it would remember where the windows were
	ImGui::GetIO().IniFilename = nullptr;
	set_colors();
	UiFonts fonts;
	for (const float scale : font_scales)
	{
		fonts.titles.push_back(add_title_font(title_size * scale));
		fonts.texts.push_back(add_font(find_font(text_font_paths), text_size * scale, text_ranges.data()));
	}
	return fonts;
}

ImFont* UiFonts::get_title() const
{
	return choose_font(titles, title_size);
}

ImFont* UiFonts::get_text() const
{
	return choose_font(texts, text_size);
}

Ui::Ui(const GameData& data, render::Renderer& renderer, const UiFonts& fonts, const KeyBindings& keys) : keys(keys), data(data), renderer(renderer), fonts(fonts), pointer(data, renderer)
{}

float Ui::get_scale()
{
	// narrow ones, such as 4:3, need everything smaller
	const ImVec2 size = ImGui::GetIO().DisplaySize;
	return std::max(std::min(size.y / reference_height, size.x / min_reference_width), 0.5f);
}

std::optional<UiImage> Ui::find_image(const std::string& path, std::size_t index)
{
	// each region of the second game has its own pictures
	const std::pair<std::string, std::size_t> key(path, data.second_game ? region : index);
	const auto found = images.find(key);
	if (found != images.end()) return found->second;
	std::optional<UiImage> image;
	std::optional<formats::SstTexture> texture;
	try
	{
		if (data.second_game)
		{
			if (std::optional<formats::PixelImage> sprite = data.second_game->load_sprite(find_second_picture(path), region)) texture = formats::SstTexture{.levels = {{std::move(*sprite)}}};
		}
		if (!texture) texture = formats::find_texture(data.archive, path);
		if (!texture && more_images) texture = formats::find_texture(*more_images, path);
	}
	catch (const std::exception& e)
	{
		spdlog::warn("{}: {}", path, e.what());
	}
	if (texture)
	{
		formats::PixelImage pixels = std::move(texture->levels.at(0).at(index));
		// the original doesn't care that one of its icons is completely transparent
		bool is_visible = false;
		for (std::size_t i = 3; i < pixels.pixels.size(); i += 4) is_visible |= pixels.pixels[i] != std::byte(0);
		for (std::size_t i = 3; i < pixels.pixels.size() && !is_visible; i += 4) pixels.pixels[i] = std::byte(255);
		image = UiImage{.texture = renderer.add_ui_texture(pixels)};
	}
	images.emplace(key, image);
	return image;
}

std::optional<UiImage> Ui::find_picture(const std::string& name, const std::function<std::optional<formats::PixelImage>()>& load)
{
	const std::pair<std::string, std::size_t> key("picture:" + name, 0);
	const auto found = images.find(key);
	if (found != images.end()) return found->second;
	const std::optional<formats::PixelImage> pixels = load();
	const std::optional<UiImage> image = pixels ? std::optional(UiImage{.texture = renderer.add_ui_texture(*pixels)}) : std::nullopt;
	images.emplace(key, image);
	return image;
}

void Ui::draw_full_picture(const UiImage& image, float ratio)
{
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	const float height = std::max(screen.y, screen.x / ratio);
	const ImVec2 origin((screen.x - height * ratio) / 2.0f, (screen.y - height) / 2.0f);
	ImGui::GetBackgroundDrawList()->AddImage(image.texture, origin, ImVec2(origin.x + height * ratio, origin.y + height), image.first, image.second);
}

void Ui::draw_background(const std::string& path)
{
	if (data.second_game)
	{
		if (data.second_game->is_third())
		{
			const std::optional<UiImage> screen = find_picture("main screen", [&] { return data.second_game->load_texture("ui_fe_Mainscreen_1600X1200"); });
			if (!screen) return;
			// it doesn't fill its texture
			constexpr float texture_size = 2048.0f;
			UiImage part = *screen;
			part.second = ImVec2(1600.0f / texture_size, 1200.0f / texture_size);
			draw_full_picture(part, 4.0f / 3.0f);
			return;
		}
		// the only one that is large enough
		const std::optional<UiImage> upper = find_image("spr_load_bkg_1A");
		const std::optional<UiImage> lower = find_image("spr_load_bkg_1B");
		if (!upper || !lower) return;
		constexpr float ratio = 4.0f / 3.0f;
		constexpr float upper_part = 2.0f / 3.0f;
		const ImVec2 screen_size = ImGui::GetIO().DisplaySize;
		const float height = std::max(screen_size.y, screen_size.x / ratio);
		const float left = (screen_size.x - height * ratio) / 2.0f;
		const float top = (screen_size.y - height) / 2.0f;
		ImDrawList* const list = ImGui::GetBackgroundDrawList();
		list->AddImage(upper->texture, ImVec2(left, top), ImVec2(left + height * ratio, top + height * upper_part), ImVec2(0.0f, 0.002f), ImVec2(1.0f, 0.998f));
		list->AddImage(lower->texture, ImVec2(left, top + height * upper_part), ImVec2(left + height * ratio, top + height), ImVec2(0.0f, 0.002f), ImVec2(1.0f, 0.998f));
		return;
	}
	constexpr int row_count = 3;
	constexpr int column_count = 4;
	const ImVec2 screen = ImGui::GetIO().DisplaySize;
	// fills the screen and cuts off what is too much
	const float height = std::max(screen.y, screen.x / background_ratio);
	const ImVec2 size(height * background_ratio, height);
	const ImVec2 origin((screen.x - size.x) / 2.0f, (screen.y - size.y) * 0.15f);
	ImDrawList* const list = ImGui::GetBackgroundDrawList();
	for (int row = 0; row < row_count; row++)
	{
		for (int column = 0; column < column_count; column++)
		{
			const std::optional<UiImage> image = find_image(std::format("{}_{}_{}", path, row + 1, column + 1));
			if (!image) continue;
			const ImVec2 lower(origin.x + size.x * float(column) / column_count, origin.y + size.y * float(row) / row_count);
			// without the outer half of the border pixels, which would be blended with the opposite side
			constexpr float inset = 0.5f / 256.0f;
			list->AddImage(image->texture, lower, ImVec2(lower.x + size.x / column_count, lower.y + size.y / row_count), ImVec2(inset, inset), ImVec2(1.0f - inset, 1.0f - inset));
		}
	}
}

bool Ui::draw_framed_button(const char* label, ImVec2 size, bool is_enabled, const std::optional<UiImage>& frame)
{
	const ImVec2 position = ImGui::GetCursorScreenPos();
	ImGui::BeginDisabled(!is_enabled);
	const bool is_pressed = ImGui::InvisibleButton(label, size);
	const bool is_hovered = is_enabled && ImGui::IsItemHovered();
	const bool is_active = ImGui::IsItemActive();
	ImGui::EndDisabled();
	ImDrawList* const list = ImGui::GetWindowDrawList();
	const ImVec2 end(position.x + size.x, position.y + size.y);
	const float rounding = size.y * 0.5f;
	const float inset = size.y * 0.12f;
	list->AddRectFilled(ImVec2(position.x + inset, position.y + inset), ImVec2(end.x - inset, end.y - inset), is_hovered ? IM_COL32(95, 60, 25, 245) : IM_COL32(35, 26, 17, 235), rounding);
	// two frames above each other, for the button and the pressed one
	if (frame)
	{
		const float first_y = is_active ? 0.336f : 0.0f;
		list->AddImage(frame->texture, position, end, ImVec2(0.0f, first_y), ImVec2(1.0f, first_y + 0.31f), !is_enabled ? IM_COL32(125, 125, 125, 255) : is_hovered ? IM_COL32(255, 225, 150, 255) : white);
	}
	else list->AddRect(ImVec2(position.x + inset, position.y + inset), ImVec2(end.x - inset, end.y - inset), !is_enabled ? IM_COL32(80, 65, 45, 255) : is_hovered ? IM_COL32(255, 220, 140, 255) : IM_COL32(150, 115, 65, 255), rounding, 0, 2.0f * get_scale());
	const std::string_view text = std::string_view(label).substr(0, std::string_view(label).find("##"));
	const char* const text_end = text.data() + text.size();
	// between the ornaments at both ends
	const float max_width = size.x - size.y * 1.5f;
	const float full_width = ImGui::CalcTextSize(text.data(), text_end).x;
	const float font_size = ImGui::GetFontSize() * std::min(max_width / std::max(full_width, 1.0f), 1.0f);
	const float width = full_width * font_size / ImGui::GetFontSize();
	const ImVec2 text_position(position.x + (size.x - width) / 2.0f, position.y + (size.y - font_size) / 2.0f);
	list->AddText(ImGui::GetFont(), font_size, ImVec2(text_position.x + 2.0f, text_position.y + 2.0f), IM_COL32(0, 0, 0, 200), text.data(), text_end);
	list->AddText(ImGui::GetFont(), font_size, text_position, !is_enabled ? IM_COL32(150, 140, 122, 255) : is_hovered ? IM_COL32(255, 240, 190, 255) : IM_COL32(245, 232, 202, 255), text.data(), text_end);
	return is_pressed;
}

void Ui::draw_panel(ImDrawList* list, ImVec2 lower, ImVec2 upper)
{
	const std::optional<UiImage> stone = find_image("textures/ingamebackground_01b");
	if (!stone)
	{
		list->AddRectFilled(lower, upper, IM_COL32(60, 60, 55, 240));
		return;
	}
	// 256 x 70 pixels of it, repeated to the side
	const float height = upper.y - lower.y;
	const float width = std::max(height * 256.0f / 70.0f, 256.0f);
	for (float x = lower.x; x < upper.x; x += width)
	{
		const float part = std::min((upper.x - x) / width, 1.0f);
		list->AddImage(stone->texture, ImVec2(x, lower.y), ImVec2(x + width * part, upper.y), ImVec2(0.0f, 0.004f), ImVec2(part, 69.0f / 256.0f));
	}
}

std::optional<UiImage> Ui::find_resource_icon(std::size_t index)
{
	if (data.second_game)
	{
		constexpr std::array<const char*, sim::resource_count + 1> names{"food", "wood", "stone", "gold", "iron", "tin", "saltpeter", "oil", "uranium", "popcap"};
		return index < names.size() ? find_image(std::format("icon_resource_{}", names[index])) : std::nullopt;
	}
	// where they are in the picture, as columns and rows
	constexpr std::array<std::array<int, 2>, 6> places{{{0, 1}, {2, 0}, {0, 0}, {1, 0}, {1, 1}, {2, 1}}};
	std::optional<UiImage> image = find_image("textures/ingamebackground_01a");
	if (index == sim::resource_count) index = places.size() - 1;
	else if (index >= sim::first_resource_count) return std::nullopt;
	if (!image) return std::nullopt;
	constexpr float left = 94.0f;
	constexpr float width = 54.0f;
	constexpr float height = 34.0f;
	const float x = left + width * float(places[index][0]);
	const float y = height * float(places[index][1]);
	image->first = ImVec2(x / 256.0f, y / 256.0f);
	image->second = ImVec2((x + width) / 256.0f, (y + height) / 256.0f);
	return image;
}
} // namespace app
