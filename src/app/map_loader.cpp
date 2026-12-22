#include "app/map_loader.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

#include "formats/scenario.hpp"
#include "formats/ssa.hpp"
#include "formats/sst.hpp"
#include "formats/terrain_table.hpp"

namespace app
{
namespace
{
constexpr std::string_view scenario_extension = ".scn";
constexpr std::string_view terrain_table_name = "db/dbterrain.dat";
constexpr std::string_view water_texture_path = "textures/water_ocean";
constexpr uint32_t water_frame_count = 16;

struct FoundScenario
{
	std::string name;
	formats::Scenario scenario;
};

FoundScenario load_scenario(const std::filesystem::path& game_directory, std::string_view name)
{
	std::vector<std::filesystem::path> archive_paths;
	for (const std::filesystem::directory_entry& file : std::filesystem::directory_iterator(game_directory / "Data" / "Campaigns"))
	{
		if (file.path().extension() == ".ssa") archive_paths.push_back(file.path());
	}
	std::ranges::sort(archive_paths);
	for (const std::filesystem::path& path : archive_paths)
	{
		const formats::SsaArchive archive(path);
		for (const formats::SsaArchive::Entry& entry : archive.get_entries())
		{
			if (entry.name.ends_with(scenario_extension) && entry.name.contains(name)) return {.name = entry.name, .scenario = formats::read_scenario(archive.read(entry))};
		}
	}
	throw std::runtime_error(std::format("There is no scenario with \"{}\" in its name", name));
}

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
} // namespace

LoadedMap load_map(const std::filesystem::path& game_directory, std::string_view name)
{
	FoundScenario found = load_scenario(game_directory, name);
	LoadedMap map{.name = std::move(found.name), .terrain = {.map = std::move(found.scenario.terrain), .textures = {}, .water_frames = {}}};

	const formats::SsaArchive archive(game_directory / "Data" / "data.ssa");
	const formats::SsaArchive::Entry* const terrain_table = archive.find(terrain_table_name);
	if (!terrain_table) throw std::runtime_error(std::format("The game's archive has no {}", terrain_table_name));
	const std::vector<formats::TerrainEntry> terrains = formats::read_terrain_table(archive.read(*terrain_table));
	const std::set<uint8_t> used_indices(map.terrain.map.terrain_indices.begin(), map.terrain.map.terrain_indices.end());
	map.terrain.textures.resize(terrains.size());
	for (const uint8_t index : used_indices)
	{
		if (index >= terrains.size()) continue;
		const formats::TerrainEntry& terrain = terrains[index];
		// more than the game's largest ones, but still harmless
		constexpr uint32_t max_count = 16;
		if (terrain.texture_column_count == 0 || terrain.texture_row_count == 0 || terrain.texture_column_count > max_count || terrain.texture_row_count > max_count) continue;
		std::vector<std::optional<formats::PixelImage>> images;
		for (uint32_t i = 0; i < terrain.texture_column_count * terrain.texture_row_count; i++) images.push_back(load_image(archive, std::format("{}_{}", terrain.texture_path, i + 1)));
		std::optional<formats::PixelImage> image = join_images(images, terrain.texture_column_count);
		if (image) map.terrain.textures[index] = render::TerrainTexture{.image = std::move(*image), .cell_counts = glm::vec2(terrain.texture_column_count, terrain.texture_row_count)};
	}
	for (uint32_t i = 0; i < water_frame_count; i++)
	{
		if (std::optional<formats::PixelImage> image = load_image(archive, std::format("{}_{}", water_texture_path, i + 1))) map.terrain.water_frames.push_back(std::move(*image));
	}
	return map;
}
} // namespace app
