#include "app/map_loader.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include "formats/cem.hpp"
#include "formats/graphics_table.hpp"
#include "formats/object_table.hpp"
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
constexpr std::string_view object_table_name = "db/dbobjects.dat";
constexpr std::string_view graphics_table_name = "db/dbgraphics.dat";
// marks where the camera moves in cutscenes, so only the game's editor shows it
constexpr std::string_view camera_object_name = "x Camera Object";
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

std::vector<std::byte> read_file(const formats::SsaArchive& archive, std::string_view name)
{
	const formats::SsaArchive::Entry* const entry = archive.find(name);
	if (!entry) throw std::runtime_error(std::format("The game's archive has no {}", name));
	return archive.read(*entry);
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

// The original's colors are not known yet, nor where a scenario stores the choice.
glm::vec3 get_player_color(uint32_t player)
{
	constexpr std::array<glm::vec3, 9> colors{
		glm::vec3(1.0f), glm::vec3(0.25f, 0.4f, 1.0f), glm::vec3(1.0f, 0.2f, 0.15f), glm::vec3(0.2f, 0.8f, 0.25f), glm::vec3(1.0f, 0.85f, 0.2f),
		glm::vec3(0.7f, 0.3f, 0.9f), glm::vec3(1.0f, 0.55f, 0.15f), glm::vec3(0.2f, 0.85f, 0.85f), glm::vec3(1.0f, 0.5f, 0.75f)
	};
	return player == 0 ? colors[0] : colors[1 + (player - 1) % (colors.size() - 1)];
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

render::ModelScene load_objects(const formats::SsaArchive& archive, const formats::Scenario& scenario)
{
	const std::vector<formats::ObjectEntry> object_table = formats::read_object_table(read_file(archive, object_table_name));
	const std::vector<formats::GraphicsEntry> graphics_table = formats::read_graphics_table(read_file(archive, graphics_table_name));
	std::map<uint32_t, const formats::ObjectEntry*> objects_by_id;
	for (const formats::ObjectEntry& object : object_table) objects_by_id.emplace(object.id, &object);

	render::ModelScene scene;
	// by object id and look; none for what can't be seen
	std::map<std::pair<uint32_t, uint32_t>, std::optional<uint32_t>> model_indices;
	const auto find_model = [&](uint32_t object_id, uint32_t look_index) -> std::optional<uint32_t>
	{
		const auto object = objects_by_id.find(object_id);
		if (object == objects_by_id.end() || object->second->name == camera_object_name) return std::nullopt;
		const std::optional<uint32_t>& graphics_index = object->second->graphics_index;
		if (!graphics_index || *graphics_index >= graphics_table.size()) return std::nullopt;
		const formats::GraphicsEntry& graphics = graphics_table[*graphics_index];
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
		std::optional<render::ModelAsset> asset = load_look(archive, look);
		if (!asset) return std::nullopt;
		scene.models.push_back(std::move(*asset));
		return uint32_t(scene.models.size() - 1);
	};
	for (const formats::MapObject& object : scenario.objects)
	{
		const std::pair<uint32_t, uint32_t> key(object.object_id, object.look_index);
		auto model_index = model_indices.find(key);
		if (model_index == model_indices.end()) model_index = model_indices.emplace(key, find_model(object.object_id, object.look_index)).first;
		if (!model_index->second) continue;
		// spreads the animations by any number of frames that differs between neighbors
		const float animation_position = float((object.cell_x * 7 + object.cell_y * 13) % 64);
		scene.instances.push_back(render::ModelInstance{
			.model_index = *model_index->second,
			.transform = get_transform(object, scenario.terrain),
			.player_color = get_player_color(object.owner),
			.animation_position = animation_position
		});
	}
	return scene;
}
} // namespace

LoadedMap load_map(const std::filesystem::path& game_directory, std::string_view name)
{
	FoundScenario found = load_scenario(game_directory, name);
	const formats::SsaArchive archive(game_directory / "Data" / "data.ssa");
	LoadedMap map{.name = std::move(found.name), .terrain = {}, .objects = load_objects(archive, found.scenario)};
	map.terrain.map = std::move(found.scenario.terrain);

	const std::vector<formats::TerrainEntry> terrains = formats::read_terrain_table(read_file(archive, terrain_table_name));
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
