#include "app/map_assets.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <format>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include "formats/cem.hpp"
#include "formats/sst.hpp"

namespace app
{
namespace
{
constexpr std::string_view water_texture_path = "textures/water_ocean";
constexpr uint32_t water_frame_count = 16;
// marks where the camera moves in cutscenes, so only the game's editor shows it
constexpr std::string_view camera_object_name = "x Camera Object";

std::optional<formats::PixelImage> load_image(const formats::SsaArchive& archive, const std::string& path)
{
	const formats::SsaArchive::Entry* const entry = archive.find(path + ".sst");
	if (!entry) return std::nullopt;
	return formats::read_sst(archive.read(*entry)).levels.at(0).at(0);
}

// the images side by side, row by row from the bottom; none if one is missing or has another size
std::optional<formats::PixelImage> join_images(const std::vector<std::optional<formats::PixelImage>>& images, uint32_t column_count)
{
	if (images.empty() || !images[0]) return std::nullopt;
	const uint32_t width = images[0]->width;
	const uint32_t height = images[0]->height;
	const uint32_t row_count = uint32_t(images.size()) / column_count;
	formats::PixelImage joined{.width = width * column_count, .height = height * row_count, .has_alpha = false, .pixels = {}};
	joined.pixels.resize(std::size_t(joined.width) * joined.height * 4);
	const std::size_t line_byte_size = std::size_t(width) * 4;
	for (std::size_t i = 0; i < images.size(); i++)
	{
		if (!images[i] || images[i]->width != width || images[i]->height != height) return std::nullopt;
		const std::size_t column = i % column_count;
		const std::size_t row = row_count - 1 - i / column_count;
		for (std::size_t y = 0; y < height; y++)
		{
			const std::size_t target = ((row * height + y) * joined.width + column * width) * 4;
			std::copy_n(images[i]->pixels.begin() + std::ptrdiff_t(y * line_byte_size), line_byte_size, joined.pixels.begin() + std::ptrdiff_t(target));
		}
	}
	return joined;
}

// None if there is no such model. The names in the table can end with a space or an exclamation mark.
std::optional<render::ModelAsset> load_look(const formats::SsaArchive& archive, const formats::GraphicsEntry::Look& look)
{
	const std::string model_path = look.model_path.substr(0, look.model_path.find_last_not_of(" !") + 1);
	const formats::SsaArchive::Entry* const entry = archive.find(model_path + ".cem");
	if (!entry) return std::nullopt;
	render::ModelAsset asset{.model = formats::read_cem(archive.read(*entry)), .texture = std::nullopt};
	if (const formats::SsaArchive::Entry* const texture = archive.find(look.texture_path + ".sst")) asset.texture = formats::read_sst(archive.read(*texture));
	return asset;
}

// the number at the end, counted from 1
std::optional<uint32_t> get_epoch(std::string_view model_path)
{
	if (model_path.size() < 3 || model_path[model_path.size() - 3] != '_') return std::nullopt;
	uint32_t epoch = 0;
	const char* const end = model_path.data() + model_path.size();
	const auto [parsed_end, error] = std::from_chars(end - 2, end, epoch);
	return error == std::errc() && parsed_end == end ? std::optional(epoch) : std::nullopt;
}
} // namespace

render::TerrainAsset load_terrain(const GameData& data, formats::TerrainMap map)
{
	render::TerrainAsset asset;
	const std::set<uint8_t> used_indices(map.terrain_indices.begin(), map.terrain_indices.end());
	asset.textures.resize(data.terrains.size());
	for (const uint8_t index : used_indices)
	{
		if (index >= data.terrains.size()) continue;
		const formats::TerrainEntry& terrain = data.terrains[index];
		// more than the game's largest ones, but still harmless
		constexpr uint32_t max_count = 16;
		if (terrain.texture_column_count == 0 || terrain.texture_row_count == 0 || terrain.texture_column_count > max_count || terrain.texture_row_count > max_count) continue;
		std::vector<std::optional<formats::PixelImage>> images;
		for (uint32_t i = 0; i < terrain.texture_column_count * terrain.texture_row_count; i++) images.push_back(load_image(data.archive, std::format("{}_{}", terrain.texture_path, i + 1)));
		std::optional<formats::PixelImage> image = join_images(images, terrain.texture_column_count);
		if (image) asset.textures[index] = render::TerrainTexture{.image = std::move(*image), .cell_counts = glm::vec2(terrain.texture_column_count, terrain.texture_row_count)};
	}
	for (uint32_t i = 0; i < water_frame_count; i++)
	{
		if (std::optional<formats::PixelImage> image = load_image(data.archive, std::format("{}_{}", water_texture_path, i + 1))) asset.water_frames.push_back(std::move(*image));
	}
	asset.map = std::move(map);
	return asset;
}

glm::mat4 get_transform(const formats::MapObject& object, const formats::TerrainMap& map)
{
	if (!object.transform)
	{
		// the middle of a cell is between two opposite corners; which ones only matters where the ground is bent
		const float height = (map.get_corner_height(object.cell_x, object.cell_y) + map.get_corner_height(object.cell_x + 1, object.cell_y + 1)) / 2.0f;
		return glm::translate(glm::mat4(1.0f), glm::vec3(float(object.cell_x) + 0.5f, float(object.cell_y) + 0.5f, height));
	}
	const std::array<float, 12>& rows = *object.transform;
	return glm::transpose(glm::mat4(glm::vec4(rows[0], rows[1], rows[2], rows[3]), glm::vec4(rows[4], rows[5], rows[6], rows[7]), glm::vec4(rows[8], rows[9], rows[10], rows[11]), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)));
}

glm::vec3 get_player_color(const GameData& data, uint32_t player)
{
	if (player == 0 || player > data.colors.size()) return glm::vec3(1.0f);
	const std::array<float, 3>& color = data.colors[player - 1].color;
	return glm::vec3(color[0], color[1], color[2]);
}

ModelLibrary::ModelLibrary(const GameData& data, render::Renderer& renderer) : data(data), renderer(renderer)
{
	renderer.clear_models();
}

std::optional<uint32_t> ModelLibrary::find(uint32_t object, uint32_t look_index, std::optional<uint32_t> epoch)
{
	const std::optional<uint32_t> entry = get_entry(object, epoch);
	if (!entry) return std::nullopt;
	const std::pair<uint32_t, uint32_t> key(*entry, look_index);
	const auto model = models.find(key);
	return model != models.end() ? model->second : models.emplace(key, load(*entry, look_index)).first->second;
}

const formats::GraphicsEntry* ModelLibrary::find_graphics(uint32_t object, std::optional<uint32_t> epoch)
{
	const std::optional<uint32_t> entry = get_entry(object, epoch);
	return entry ? &data.graphics[*entry] : nullptr;
}

std::optional<uint32_t> ModelLibrary::get_entry(uint32_t object, std::optional<uint32_t> epoch)
{
	if (object >= data.objects.size() || data.objects[object].name == camera_object_name) return std::nullopt;
	const std::optional<uint32_t>& graphics_index = data.objects[object].graphics_index;
	if (!graphics_index || *graphics_index >= data.graphics.size()) return std::nullopt;
	if (!epoch) return graphics_index;
	const std::pair<uint32_t, uint32_t> key(object, *epoch);
	const auto known = entries_in_epochs.find(key);
	return known != entries_in_epochs.end() ? known->second : entries_in_epochs.emplace(key, find_entry(object, *epoch)).first->second;
}

// The entries for the epochs have the same model name except for the epoch's number at the end.
uint32_t ModelLibrary::find_entry(uint32_t object, uint32_t epoch) const
{
	const uint32_t own_entry = *data.objects[object].graphics_index;
	const std::string& own_path = data.graphics[own_entry].look.model_path;
	const std::optional<uint32_t> own_epoch = get_epoch(own_path);
	if (!own_epoch) return own_entry;
	uint32_t best = own_entry;
	uint32_t best_epoch = *own_epoch;
	for (uint32_t i = 0; i < data.graphics.size(); i++)
	{
		const std::string& path = data.graphics[i].look.model_path;
		// variants for the campaigns
		if (data.graphics[i].name.starts_with("x ") || path.size() != own_path.size() || !path.starts_with(std::string_view(own_path).substr(0, own_path.size() - 2))) continue;
		const std::optional<uint32_t> entry_epoch = get_epoch(path);
		if (!entry_epoch) continue;
		// the newest one that isn't too new, otherwise the oldest one
		const bool fits = *entry_epoch <= epoch + 1;
		const bool best_fits = best_epoch <= epoch + 1;
		const bool is_better = fits != best_fits ? fits : fits ? *entry_epoch > best_epoch : *entry_epoch < best_epoch;
		if (!is_better) continue;
		best = i;
		best_epoch = *entry_epoch;
	}
	return best;
}

std::optional<uint32_t> ModelLibrary::load(uint32_t entry, uint32_t look_index)
{
	const formats::GraphicsEntry& graphics = data.graphics[entry];
	formats::GraphicsEntry::Look look = graphics.look;
	if (look_index < graphics.alternative_looks.size() && !graphics.alternative_looks[look_index].model_path.empty())
	{
		const formats::GraphicsEntry::Look& other_look = graphics.alternative_looks[look_index];
		look.model_path = other_look.model_path;
		// otherwise it shares the usual one
		if (!other_look.texture_path.empty()) look.texture_path = other_look.texture_path;
	}
	// farms have theirs only there
	if (look.texture_path.empty()) look.texture_path = graphics.alternative_looks[0].texture_path;
	const std::optional<render::ModelAsset> asset = load_look(data.archive, look);
	return asset ? std::optional(renderer.add_model(*asset)) : std::nullopt;
}
} // namespace app
