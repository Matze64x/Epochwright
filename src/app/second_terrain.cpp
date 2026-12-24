#include "app/second_terrain.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "formats/error.hpp"

namespace app
{
namespace
{
constexpr std::string_view water_texture = "waterLayer1";
constexpr std::string_view cliff_table = "db/Terrain/dbcliff.csv";
// the pieces of cliffs fill a cell
constexpr float cliff_model_size = 50.0f;
struct CliffTexture
{
	std::string_view climate;
	std::string_view file_name;
};
constexpr std::array cliff_textures{CliffTexture{"Temperate", "terr_cliff01"}, CliffTexture{"Arid", "terr_cliffarid_01"}, CliffTexture{"Tropical", "terr_cliff02"}};
// how many cells the images of the ground and the water cover; only the program knew
constexpr float ground_cell_count = 8.0f;
constexpr float water_cell_count = 10.0f;
// by render::RoadStyle
constexpr std::array<std::string_view, render::road_style_count> road_textures{"road1_piece_r", "road2_piece_r", "road3_piece_r", "path_piece"};
constexpr std::array<std::pair<std::string_view, std::string_view>, 3> bridge_files{{{"bld_bridge1_span", "bld_bridge1_span"}, {"bld_bridge5_span", "bld_bridge5_end"}, {"bld_bridge10_span", "bld_bridge10_end"}}};
// which of the twelve months the ground is shown in, starting with 0
constexpr std::size_t month = 6;
// of the four seasons of the third game, whose shaders make its dark images of the ground brighter
constexpr std::size_t summer = 1;
constexpr float third_ground_brightness = 1.8f;
constexpr std::string_view third_water_texture = "TestWater";

// the words between spaces
std::vector<std::string> split_words(const std::string& text)
{
	std::vector<std::string> words;
	std::size_t start = 0;
	while ((start = text.find_first_not_of(' ', start)) != std::string::npos)
	{
		const std::size_t end = std::min(text.find(' ', start), text.size());
		words.push_back(text.substr(start, end - start));
		start = end;
	}
	return words;
}

// the field of the first row that starts with this name; empty if there is none
std::string find_field(const std::vector<std::vector<std::string>>& rows, std::string_view name, std::size_t field)
{
	const auto row = std::ranges::find_if(rows, [&](const std::vector<std::string>& other) { return formats::is_same_name(other[0], name) && other.size() > field; });
	return row == rows.end() ? std::string() : (*row)[field];
}

// an entry of a table of the third game, whose kinds of terrain have names
const formats::DdfValue* find_third_terrain(const SecondGameModels& game, std::string_view climate, std::string_view name)
{
	const formats::DdfObject* const info = game.find_object("TerrainInfo", climate);
	const formats::DdfValue* const terrains = info ? info->value.find("TerrainTypes") : nullptr;
	if (!terrains) return nullptr;
	const auto terrain = std::ranges::find_if(terrains->entries, [&](const formats::DdfEntry& entry)
	{
		const formats::DdfValue* const other = entry.value.find("Name");
		return other && formats::is_same_name(other->text, name);
	});
	return terrain == terrains->entries.end() ? nullptr : &terrain->value;
}

formats::PixelImage cut_out(const formats::PixelImage& image, uint32_t left, uint32_t top, uint32_t width, uint32_t height)
{
	formats::PixelImage part{.width = width, .height = height, .has_alpha = false, .pixels = {}};
	part.pixels.reserve(std::size_t(width) * height * 4);
	for (uint32_t y = 0; y < height; y++)
	{
		for (uint32_t x = 0; x < width; x++)
		{
			const std::size_t pixel = (std::size_t(top + y) * image.width + left + x) * 4;
			for (std::size_t i = 0; i < 3; i++) part.pixels.push_back(std::byte(std::min(int(float(std::to_integer<int>(image.pixels[pixel + i])) * third_ground_brightness), 255)));
			part.pixels.push_back(std::byte(255));
		}
	}
	return part;
}

// All kinds of terrain of a climate are parts of one image there.
void add_third_textures(const SecondGameModels& game, const formats::SecondMap& map, render::TerrainAsset& asset)
{
	const formats::DdfObject* const info = game.find_object("TerrainInfo", map.climate);
	const formats::DdfValue* const seasons = info ? info->value.find("SeasonInfo") : nullptr;
	if (!seasons || seasons->entries.size() <= summer) return;
	const formats::DdfValue& season = seasons->entries[summer].value;
	const auto get = [](const formats::DdfValue& value, std::string_view name)
	{
		const formats::DdfValue* const found = value.find(name);
		if (!found) throw formats::FormatError(std::format("The terrain has no {}", name));
		return found;
	};
	const std::optional<formats::PixelImage> image = game.load_texture(get(season, "BaseTextureName")->text);
	const uint32_t row_count = std::max(uint32_t(get(season, "TextureRows")->get_number()), 1u);
	const uint32_t column_count = std::max(uint32_t(get(season, "TextureColumns")->get_number()), 1u);
	if (!image) return;
	const glm::vec2 cell_counts(get(info->value, "TerrainTextureTiling")->get_number());
	for (std::size_t i = 0; i < map.terrain_names.size(); i++)
	{
		const formats::DdfValue* const terrain = find_third_terrain(game, map.climate, map.terrain_names[i]);
		// a few have been renamed after the maps were made, but their order is the same
		const uint32_t page = terrain ? uint32_t(get(*terrain, "TexturePageIndex")->get_number()) - 1 : uint32_t(i);
		if (page >= row_count * column_count) continue;
		const uint32_t width = image->width / column_count;
		const uint32_t height = image->height / row_count;
		asset.textures[i] = render::TerrainTexture{.image = cut_out(*image, page % column_count * width, page / column_count * height, width, height), .cell_counts = cell_counts};
	}
}

// The renderer needs a square, of which the map is a part.
render::TerrainAsset make_terrain(const SecondGameModels& game, const formats::SecondMap& map)
{
	render::TerrainAsset asset;
	const uint32_t size = std::max(map.width, map.height);
	asset.map = formats::TerrainMap{.width = map.width, .height = map.height, .size = size, .terrain_indices = {}, .corner_heights = {}};
	asset.map.terrain_indices.assign(std::size_t(size) * size, formats::TerrainMap::no_terrain);
	asset.map.corner_heights.assign(std::size_t(size + 1) * (size + 1), 0.0f);
	asset.corner_terrain_indices.assign(asset.map.corner_heights.size(), formats::TerrainMap::no_terrain);
	for (uint32_t y = 0; y <= map.height; y++)
	{
		for (uint32_t x = 0; x <= map.width; x++)
		{
			const std::size_t target = std::size_t(y) * (size + 1) + x;
			asset.map.corner_heights[target] = map.heights[map.get_corner(x, y)];
			const uint16_t terrain_index = map.terrain_indices[map.get_corner(x, y)];
			// there are about forty
			if (terrain_index < formats::TerrainMap::no_terrain) asset.corner_terrain_indices[target] = uint8_t(terrain_index);
			if (x < map.width && y < map.height) asset.map.terrain_indices[std::size_t(y) * size + x] = 0;
		}
	}

	// a kind of terrain has a texture for each distance, which refers to one per month
	const auto terrains = game.read_rows(std::format("db/Terrain/dbterrain_{}.csv", map.climate));
	const auto textures = game.read_rows(std::format("db/Terrain/dbterraintexture_{}.csv", map.climate));
	const auto texture_sets = game.read_rows(std::format("db/Terrain/DbSeasonalTextureSets_{}.csv", map.climate));
	asset.textures.resize(map.terrain_names.size());
	if (game.is_third()) add_third_textures(game, map, asset);
	for (std::size_t i = 0; !game.is_third() && i < map.terrain_names.size(); i++)
	{
		if (!std::ranges::contains(map.terrain_indices, uint16_t(i))) continue;
		const std::vector<std::string> files = split_words(find_field(texture_sets, find_field(textures, find_field(terrains, map.terrain_names[i], 1), 1), 1));
		std::optional<formats::PixelImage> image = files.empty() ? std::nullopt : game.load_texture(files[std::min(month, files.size() - 1)]);
		if (image) asset.textures[i] = render::TerrainTexture{.image = std::move(*image), .cell_counts = glm::vec2(ground_cell_count)};
		else spdlog::warn("The terrain {} has no texture", map.terrain_names[i]);
	}
	if (std::optional<formats::PixelImage> water = game.load_texture(game.is_third() ? third_water_texture : water_texture)) asset.water_frames.push_back(std::move(*water));
	asset.water_cell_count = water_cell_count;
	for (std::size_t i = 0; i < road_textures.size(); i++)
	{
		if (std::optional<formats::PixelImage> road = game.load_texture(road_textures[i])) asset.road_textures[i] = std::move(*road);
	}
	return asset;
}
// Puts the pieces of the cliffs into the ground; returns their rock.
std::optional<render::ModelAsset> add_cliffs(const SecondGameModels& game, const formats::SecondMap& map, render::TerrainAsset& terrain)
{
	if (map.cliffs.empty()) return std::nullopt;
	const auto get_step = [&](const formats::SecondMap::Cliff& cliff)
	{
		const std::array<float, 4> heights{map.heights[map.get_corner(cliff.x, cliff.y)], map.heights[map.get_corner(cliff.x + 1, cliff.y)], map.heights[map.get_corner(cliff.x + 1, cliff.y + 1)], map.heights[map.get_corner(cliff.x, cliff.y + 1)]};
		return std::ranges::max(heights) - std::ranges::min(heights);
	};
	// The same for all of them, so that neighbors fit to each other. Most are as high as that.
	std::vector<float> steps;
	for (const formats::SecondMap::Cliff& cliff : map.cliffs) steps.push_back(get_step(cliff));
	std::ranges::nth_element(steps, steps.begin() + std::ptrdiff_t(steps.size() / 2));
	const float step = steps[steps.size() / 2];

	struct Piece
	{
		std::array<int8_t, 4> sides;
		ModelSource::Model model;
	};
	std::vector<Piece> pieces;
	for (const std::vector<std::string>& row : game.read_rows(cliff_table))
	{
		if (row.size() < 6) continue;
		Piece piece{};
		for (std::size_t side = 0; side < piece.sides.size(); side++) piece.sides[side] = int8_t(row[side + 2] == "1" ? 1 : row[side + 2] == "-1" ? -1 : 0);
		piece.model = game.load_file(row[0]);
		if (!piece.model.asset.model.frames.empty() && !piece.model.asset.model.levels.empty()) pieces.push_back(std::move(piece));
	}

	const auto climate = std::ranges::find(cliff_textures, map.climate, &CliffTexture::climate);
	render::ModelAsset rock;
	rock.model.levels.emplace_back();
	rock.model.frames.push_back({});
	std::vector<formats::CemVertex>& vertices = rock.model.frames[0].vertices;
	std::vector<uint32_t>& indices = rock.model.levels[0];
	terrain.replaced_cells.assign(terrain.map.terrain_indices.size(), false);
	for (const formats::SecondMap::Cliff& cliff : map.cliffs)
	{
		// how often a piece has to be turned to the left by a quarter to fit
		const Piece* piece = nullptr;
		std::size_t turns = 0;
		for (std::size_t i = 0; i < pieces.size() * 4 && !piece; i++)
		{
			turns = i % 4;
			bool fits = true;
			for (std::size_t side = 0; side < 4; side++) fits &= pieces[i / 4].sides[side] == cliff.sides[(side + turns) % 4];
			if (fits) piece = &pieces[i / 4];
		}
		if (!piece) continue;
		terrain.replaced_cells[std::size_t(cliff.y) * terrain.map.size + cliff.x] = true;
		const auto turn = [&](glm::vec2 direction)
		{
			for (std::size_t i = 0; i < turns; i++) direction = glm::vec2(-direction.y, direction.x);
			return direction;
		};
		const formats::CemModel& model = piece->model.asset.model;
		const auto get_position = [&](const formats::CemVertex& vertex)
		{
			const glm::vec2 inside = glm::clamp(turn(glm::vec2(vertex.position[0], vertex.position[1])) / cliff_model_size + 0.5f, glm::vec2(0.0f), glm::vec2(1.0f));
			const glm::vec2 position = glm::vec2(float(cliff.x), float(cliff.y)) + inside;
			// its height is what it differs from the slope between the corners
			const auto get = [&](uint32_t x, uint32_t y) { return map.heights[map.get_corner(cliff.x + x, cliff.y + y)]; };
			const float slope = std::lerp(std::lerp(get(0, 0), get(1, 0), inside.x), std::lerp(get(0, 1), get(1, 1), inside.x), inside.y);
			return glm::vec3(position, slope + vertex.position[2] / cliff_model_size * step);
		};
		for (const formats::CemMaterial& material : model.materials)
		{
			const std::string& texture = material.texture_name;
			const bool is_rock = texture.contains("cliff");
			for (const formats::CemMaterial::TriangleRange& range : material.ranges)
			{
				for (std::size_t i = std::size_t(range.first) * 3; i < std::size_t(range.first + range.count) * 3; i++)
				{
					const formats::CemVertex& vertex = model.frames[0].vertices[material.first_vertex + model.levels[0][i]];
					const glm::vec3 position = get_position(vertex);
					if (!is_rock)
					{
						terrain.replacing_triangles.push_back(position);
						continue;
					}
					const glm::vec2 normal = turn(glm::vec2(vertex.normal[0], vertex.normal[1]));
					indices.push_back(uint32_t(vertices.size()));
					vertices.push_back({.position = {position.x, position.y, position.z}, .normal = {normal.x, normal.y, vertex.normal[2]}, .texture_coordinates = vertex.texture_coordinates});
				}
			}
		}
	}
	std::optional<formats::PixelImage> texture = game.load_texture(climate == cliff_textures.end() ? cliff_textures[0].file_name : climate->file_name);
	if (vertices.empty() || !texture) return std::nullopt;
	const uint32_t vertex_count = uint32_t(vertices.size());
	rock.model.materials.push_back({.name = {}, .texture_index = 0, .ranges = {{.first = 0, .count = vertex_count / 3}}, .first_vertex = 0, .vertex_count = vertex_count, .texture_name = {}});
	rock.texture.emplace().levels.emplace_back().push_back(std::move(*texture));
	return rock;
}
} // namespace

SecondTerrain make_second_terrain(const SecondGameModels& game, const formats::SecondMap& map)
{
	SecondTerrain terrain{.ground = make_terrain(game, map), .rock = std::nullopt};
	terrain.rock = add_cliffs(game, map, terrain.ground);
	if (game.is_third()) return terrain;
	for (const auto& [middle, end] : bridge_files)
	{
		const auto load = [&](std::string_view file)
		{
			render::ModelAsset asset = std::move(game.load_file(file).asset);
			// what it is built with is always there
			std::erase_if(asset.model.materials, [](const formats::CemMaterial& material) { return material.texture_name.starts_with("scaffold"); });
			return asset;
		};
		terrain.bridges.push_back({.middle = load(middle), .end = load(end)});
	}
	return terrain;
}

std::vector<bool> find_blocked_cells(const SecondGameModels& game, const formats::SecondMap& map)
{
	constexpr std::size_t movement_field = 8;
	const auto terrains = game.read_rows(std::format("db/Terrain/dbterrain_{}.csv", map.climate));
	std::vector<bool> is_mountain;
	for (const std::string& name : map.terrain_names)
	{
		std::string movement = find_field(terrains, name, movement_field);
		if (const formats::DdfValue* const terrain = game.is_third() ? find_third_terrain(game, map.climate, name) : nullptr)
		{
			if (const formats::DdfValue* const type = terrain->find("TerrMoveType")) movement = type->text;
		}
		is_mountain.push_back(movement == "kTerrainMoveType_Mountain" || movement == "kTerrainMoveType_Cliff");
	}
	std::vector<bool> blocked(std::size_t(map.width) * map.height);
	for (uint32_t y = 0; y < map.height; y++)
	{
		for (uint32_t x = 0; x < map.width; x++)
		{
			int count = 0;
			for (const std::size_t corner : {map.get_corner(x, y), map.get_corner(x + 1, y), map.get_corner(x, y + 1), map.get_corner(x + 1, y + 1)}) count += is_mountain[map.terrain_indices[corner]] ? 1 : 0;
			// most of it
			blocked[std::size_t(y) * map.width + x] = count >= 3;
		}
	}
	for (const formats::SecondMap::Cliff& cliff : map.cliffs) blocked[std::size_t(cliff.y) * map.width + cliff.x] = true;
	return blocked;
}
} // namespace app
