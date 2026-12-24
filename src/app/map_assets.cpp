#include "app/map_assets.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include <spdlog/spdlog.h>

#include "app/game_setup.hpp"
#include "app/nif_converter.hpp"
#include "app/second_game.hpp"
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
	const std::optional<formats::SstTexture> texture = formats::find_texture(archive, path);
	if (!texture) return std::nullopt;
	return texture->levels.at(0).at(0);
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
	return render::ModelAsset{.model = formats::read_cem(archive.read(*entry)), .texture = formats::find_texture(archive, look.texture_path)};
}
} // namespace

std::optional<render::ModelAsset> make_crops(const GameData& data)
{
	// as in the soil's texture
	constexpr int row_count = 8;
	constexpr float height = 0.13f;
	const formats::SsaArchive::Entry* const texture = data.archive.find("textures/Stalk01.sst");
	if (!texture) return std::nullopt;
	render::ModelAsset crops{.model = {}, .texture = formats::read_sst(data.archive.read(*texture))};
	formats::CemFrame frame{};
	std::vector<uint32_t> indices;
	const auto add_wall = [&](glm::vec2 start, glm::vec2 end, float texture_start, float texture_end)
	{
		const uint32_t first = uint32_t(frame.vertices.size());
		for (const float part : {0.0f, 1.0f})
		{
			for (const float up : {0.0f, 1.0f})
			{
				const glm::vec2 place = glm::mix(start, end, part);
				frame.vertices.push_back({.position = {place.x, place.y, up * height}, .normal = {0.0f, 0.0f, 1.0f}, .texture_coordinates = {glm::mix(texture_start, texture_end, part), 1.0f - up}});
			}
		}
		indices.insert(indices.end(), {first, first + 2, first + 3, first, first + 3, first + 1});
	};
	for (int row = 0; row < row_count; row++)
	{
		const float y = (float(row) + 0.5f) / float(row_count) - 0.5f;
		const float shift = 0.37f * float(row);
		// two that cross, so that it looks thick from every side
		for (const float lean : {-0.025f, 0.025f}) add_wall({-0.48f, y - lean}, {0.48f, y + lean}, shift + lean * 10.0f, shift + lean * 10.0f + 2.0f);
	}
	const uint32_t vertex_count = uint32_t(frame.vertices.size());
	crops.model.materials.push_back({.name = {}, .texture_index = 0, .ranges = {{.first = 0, .count = uint32_t(indices.size() / 3)}}, .first_vertex = 0, .vertex_count = vertex_count, .texture_name = {}});
	crops.model.levels.push_back(std::move(indices));
	crops.model.frames.push_back(std::move(frame));
	return crops;
}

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
	asset.is_space = is_in_space(map);
	for (uint32_t i = 0; i < water_frame_count && !asset.is_space; i++)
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
		const float ground = (map.get_corner_height(object.cell_x, object.cell_y) + map.get_corner_height(object.cell_x + 1, object.cell_y + 1)) / 2.0f;
		// fish swim near the surface
		const float height = std::max(ground, 0.0f);
		return glm::translate(glm::mat4(1.0f), glm::vec3(float(object.cell_x) + 0.5f, float(object.cell_y) + 0.5f, height));
	}
	const std::array<float, 12>& rows = *object.transform;
	return glm::transpose(glm::mat4(glm::vec4(rows[0], rows[1], rows[2], rows[3]), glm::vec4(rows[4], rows[5], rows[6], rows[7]), glm::vec4(rows[8], rows[9], rows[10], rows[11]), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)));
}

glm::vec3 get_player_color(const GameData& data, std::span<const uint32_t> colors, uint32_t player)
{
	if (player == 0 || player >= colors.size() || colors[player] >= data.colors.size()) return glm::vec3(1.0f);
	const std::array<float, 3>& color = data.colors[colors[player]].color;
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
	// most have only the usual one
	const auto& other_looks = data.graphics[*entry].alternative_looks;
	if (data.second_game) look_index = look_index < SecondGameModels::region_names.size() ? look_index : 0;
	else if (look_index >= other_looks.size() || other_looks[look_index].model_path.empty()) look_index = UINT32_MAX;
	const std::pair<uint32_t, uint32_t> key(*entry, look_index);
	const auto model = models.find(key);
	return model != models.end() ? model->second : models.emplace(key, load(*entry, look_index)).first->second;
}

const formats::GraphicsEntry* ModelLibrary::find_graphics(uint32_t object, std::optional<uint32_t> epoch) const
{
	const std::optional<uint32_t> entry = get_entry(object, epoch);
	if (!entry) return nullptr;
	const auto second = second_graphics.find(*entry);
	return second == second_graphics.end() ? &data.graphics[*entry] : &second->second;
}

std::optional<uint32_t> ModelLibrary::get_entry(uint32_t object, std::optional<uint32_t> epoch) const
{
	if (object >= data.objects.size() || data.objects[object].name == camera_object_name) return std::nullopt;
	const std::optional<uint32_t>& graphics_index = data.objects[object].graphics_index;
	if (!graphics_index || *graphics_index >= data.graphics.size()) return std::nullopt;
	const GameData::EpochChanges* const changes = epoch ? data.find_changes(data.objects[object], *epoch) : nullptr;
	return changes && changes->graphics_index && *changes->graphics_index < data.graphics.size() ? changes->graphics_index : graphics_index;
}

std::optional<uint32_t> ModelLibrary::load(uint32_t entry, uint32_t look_index)
{
	if (data.second_game) return load_second(entry, look_index);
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
	return load(look);
}

std::optional<uint32_t> ModelLibrary::load(const formats::GraphicsEntry::Look& look)
{
	try
	{
		const std::optional<render::ModelAsset> asset = load_look(data.archive, look);
		return asset ? std::optional(renderer.add_model(*asset)) : std::nullopt;
	}
	catch (const std::exception& e)
	{
		// what can't be read isn't seen, but the game goes on
		spdlog::warn("{}: {}", look.model_path, e.what());
		return std::nullopt;
	}
}

std::optional<uint32_t> ModelLibrary::load_second(uint32_t entry, uint32_t region)
{
	using Action = formats::GraphicsEntry::Action;
	struct State
	{
		std::string_view name;
		Action action;
	};
	// The first one that a model has counts. Only gates open, which never do anything else.
	constexpr std::array states{State{"Idle", Action::Idle}, State{"Walk", Action::Walk}, State{"Attack1", Action::Attack}, State{"Death", Action::Death}, State{"Attack1", Action::Hunt}, State{"MineGold", Action::Mine}, State{"Mine", Action::Mine}, State{"Forage", Action::Forage}, State{"FarmHarvesting", Action::Farm}, State{"ChopWood", Action::Chop}, State{"Build", Action::Build}, State{"CarryWood", Action::Carry}, State{"Open", gate_action},
		// those of the third game only know one kind of work, and some machines only drive
		State{"Harvest", Action::Chop}, State{"Harvest", Action::Mine}, State{"Harvest", Action::Build}, State{"Run", Action::Walk}};
	std::array<std::string_view, states.size()> names;
	std::ranges::transform(states, names.begin(), &State::name);
	formats::GraphicsEntry graphics = data.graphics[entry];
	try
	{
		std::optional<SecondGameModels::Look> look = data.second_game->load_look(graphics.look.model_path, names, region);
		if (!look) return std::nullopt;
		for (formats::CemFrame& frame : look->model.asset.model.frames)
		{
			if (!graphics.is_turned) break;
			for (formats::CemVertex& vertex : frame.vertices)
			{
				for (const std::size_t i : {0, 1})
				{
					vertex.position[i] = -vertex.position[i];
					vertex.normal[i] = -vertex.normal[i];
				}
			}
		}
		for (const State& state : states)
		{
			formats::GraphicsEntry::Animation& animation = graphics.animations[std::size_t(state.action)];
			const auto found = std::ranges::find_if(look->model.animations, [&](const ModelSource::Animation& other) { return formats::is_same_name(other.name, state.name); });
			if (animation.seconds_per_frame > 0.0f || found == look->model.animations.end() || found->frame_count < 2) continue;
			animation = {.first_frame = found->first_frame, .last_frame = found->first_frame + found->frame_count - 1, .seconds_per_frame = 1.0f / converted_frames_per_second};
			// about when a blow hits or an arrow leaves
			animation.action_frame = animation.first_frame + found->frame_count / 2;
		}
		const uint32_t model = renderer.add_model(look->model.asset);
		second_graphics.insert_or_assign(entry, std::move(graphics));
		return model;
	}
	catch (const std::exception& e)
	{
		spdlog::warn("{}: {}", graphics.name, e.what());
		return std::nullopt;
	}
}
} // namespace app
