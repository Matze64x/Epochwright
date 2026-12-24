#include "app/second_map_viewer.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <numbers>
#include <span>
#include <stdexcept>
#include <system_error>

#include <glm/ext/matrix_transform.hpp>
#include <spdlog/spdlog.h>

namespace app
{
namespace
{
constexpr std::array<std::string_view, 3> map_directories{"maps", "scenario", "scenario_ee2x"};
constexpr std::string_view color_table = "db/UI/dbcolor.csv";
constexpr std::string_view player_color_prefix = "playerColor_";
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
// which of the twelve months the ground is shown in, starting with 0
constexpr std::size_t month = 6;
constexpr float move_speed = 0.9f;

std::vector<std::byte> read_file(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	const std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	if (!file) throw std::runtime_error(std::format("Failed to read {}", path.string()));
	const std::span<const std::byte> bytes = std::as_bytes(std::span(data));
	return {bytes.begin(), bytes.end()};
}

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

std::vector<glm::vec3> load_player_colors(const SecondGameModels& game)
{
	// nature
	std::vector<glm::vec3> colors{glm::vec3(1.0f)};
	for (const std::vector<std::string>& row : game.read_rows(color_table))
	{
		if (!row[0].starts_with(player_color_prefix) || row.size() < 2) continue;
		glm::vec3 color(0.0f);
		const std::vector<std::string> words = split_words(row[1]);
		for (std::size_t i = 0; i < std::min<std::size_t>(words.size(), 3); i++)
		{
			int value = 0;
			std::from_chars(words[i].data(), words[i].data() + words[i].size(), value);
			color[glm::length_t(i)] = float(value) / 255.0f;
		}
		colors.push_back(color);
	}
	return colors;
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
	for (std::size_t i = 0; i < map.terrain_names.size(); i++)
	{
		if (!std::ranges::contains(map.terrain_indices, uint16_t(i))) continue;
		const std::vector<std::string> files = split_words(find_field(texture_sets, find_field(textures, find_field(terrains, map.terrain_names[i], 1), 1), 1));
		std::optional<formats::PixelImage> image = files.empty() ? std::nullopt : game.load_texture(files[std::min(month, files.size() - 1)]);
		if (image) asset.textures[i] = render::TerrainTexture{.image = std::move(*image), .cell_counts = glm::vec2(ground_cell_count)};
		else spdlog::warn("The terrain {} has no texture", map.terrain_names[i]);
	}
	if (std::optional<formats::PixelImage> water = game.load_texture(water_texture)) asset.water_frames.push_back(std::move(*water));
	asset.water_cell_count = water_cell_count;
	return asset;
}
} // namespace

SecondMapViewer::SecondMapViewer(render::Renderer& renderer, const UiFonts& fonts, const SecondGameModels& game, const std::filesystem::path& game_directory, const std::string& map_name) :
	renderer(renderer), fonts(fonts), game(game), camera(glm::vec2(0.0f), glm::vec2(1.0f), glm::vec2(1.0f, 0.0f)), player_colors(load_player_colors(game))
{
	for (const std::string_view directory : map_directories)
	{
		const std::size_t first = paths.size();
		std::error_code directory_error;
		for (std::filesystem::directory_iterator entry(game_directory / directory, directory_error); !directory_error && entry != std::filesystem::directory_iterator(); entry.increment(directory_error))
		{
			if (entry->path().extension() == ".map" || entry->path().extension() == ".scn") paths.push_back(entry->path());
		}
		std::ranges::sort(paths.begin() + std::ptrdiff_t(first), paths.end());
	}
	if (paths.empty()) throw std::runtime_error("The game has no maps");
	const auto path = std::ranges::find_if(paths, [&](const std::filesystem::path& other) { return other.stem().string().contains(map_name); });
	if (path == paths.end()) throw std::runtime_error(std::format("There is no map named \"{}\"", map_name));
	show(std::size_t(path - paths.begin()));
}

void SecondMapViewer::look_at(glm::vec2 cell, float distance)
{
	camera.look_at(cell);
	camera.set_distance(distance);
}

void SecondMapViewer::handle_input(const vkte::EventHandler& event_handler, float elapsed_seconds)
{
	seconds += elapsed_seconds;
	if (event_handler.was_key_pressed(vkte::Key::Escape)) is_closing = true;
	if (event_handler.was_key_pressed(vkte::Key::N)) show((index + 1) % paths.size());
	if (event_handler.was_key_pressed(vkte::Key::P)) show((index + paths.size() - 1) % paths.size());
	const auto get_direction = [&](vkte::Key key, vkte::Key opposite) { return (event_handler.is_key_down(key) ? 1.0f : 0.0f) - (event_handler.is_key_down(opposite) ? 1.0f : 0.0f); };
	camera.move(glm::vec2(get_direction(vkte::Key::Right, vkte::Key::Left), get_direction(vkte::Key::Up, vkte::Key::Down)) * move_speed * elapsed_seconds);
	if (!ImGui::GetIO().WantCaptureMouse)
	{
		if (event_handler.is_key_down(vkte::Key::MouseLeft))
		{
			const vkte::MouseVector motion = event_handler.get_mouse_motion();
			camera.move(glm::vec2(-motion.x, motion.y) / ImGui::GetIO().DisplaySize.y);
		}
		camera.zoom(event_handler.get_mouse_wheel_motion().y);
	}
	find_visible_instances();
}

void SecondMapViewer::find_visible_instances()
{
	// around the middle of a model, for what is large and for shadows; larger than any building
	constexpr float margin_in_cells = 8.0f;
	const ImVec2 size = ImGui::GetIO().DisplaySize;
	const glm::mat4 view_projection = camera.get_view_projection(size.x / std::max(size.y, 1.0f));
	const glm::mat4 rows = glm::transpose(view_projection);
	const glm::vec2 margins = margin_in_cells * glm::vec2(glm::length(glm::vec3(rows[0])), glm::length(glm::vec3(rows[1])));
	visible_instances.clear();
	for (std::size_t i = 0; i < instances.size(); i++)
	{
		const glm::vec4 position = view_projection * instances[i].transform[3];
		const float limit = position.w + margin_in_cells;
		if ((i == 0 && has_rock) || (std::abs(position.x) <= limit + margins.x && std::abs(position.y) <= limit + margins.y)) visible_instances.push_back(instances[i]);
	}
}

render::View SecondMapViewer::get_view(vk::Extent2D resolution) const
{
	const glm::mat4 view_projection = camera.get_view_projection(float(resolution.width) / float(resolution.height));
	return render::View{
		.model = {.view_projection = view_projection, .instances = visible_instances, .seconds = seconds},
		.terrain = {.view_projection = view_projection, .seconds = seconds, .brightness = {}},
		.particles = {},
		.has_shadows = true
	};
}

void SecondMapViewer::draw_overlay()
{
	const float scale = Ui::get_scale();
	ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
	ImGui::SetNextWindowSize(ImVec2(430.0f * scale, ImGui::GetIO().DisplaySize.y));
	ImGui::Begin("maps", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
	ImGui::PushFont(fonts.get_text());
	if (ImGui::Button("Back", ImVec2(200.0f * scale, 44.0f * scale))) is_closing = true;
	ImGui::SameLine();
	if (ImGui::Button("Units and buildings", ImVec2(-1.0f, 44.0f * scale))) is_changing_to_models = true;
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextDisabled("Drag or use the arrow keys to move, scroll to come closer. N and P change the map.");
	if (!error.empty()) ImGui::TextUnformatted(error.c_str());
	else ImGui::Text("%u x %u cells, %zu units, %zu trees, %u territories, %zu places to start", map.width, map.height, map.units.size(), map.trees.size(), map.territory_count, map.start_positions.size());
	ImGui::PopTextWrapPos();
	const float missing_height = missing.empty() ? 0.0f : 200.0f * scale;
	ImGui::BeginChild("names", ImVec2(0.0f, -missing_height), ImGuiChildFlags_Borders);
	std::optional<std::size_t> chosen;
	for (std::size_t i = 0; i < paths.size(); i++)
	{
		if (ImGui::Selectable(paths[i].stem().string().c_str(), i == index)) chosen = i;
	}
	ImGui::EndChild();
	if (!missing.empty())
	{
		ImGui::TextDisabled("Not shown yet:");
		ImGui::BeginChild("missing");
		for (const auto& [name, count] : missing) ImGui::Text("%u %s", count, name.c_str());
		ImGui::EndChild();
	}
	ImGui::PopFont();
	ImGui::End();
	if (chosen) show(*chosen);
}

void SecondMapViewer::show(std::size_t new_index)
{
	index = new_index;
	error.clear();
	instances.clear();
	has_rock = false;
	missing.clear();
	try
	{
		map = formats::read_second_map(read_file(paths[index]));
	}
	catch (const std::exception& e)
	{
		error = e.what();
		spdlog::error("{}: {}", paths[index].string(), error);
		return;
	}
	render::TerrainAsset terrain = make_terrain(game, map);
	add_cliffs(terrain);
	renderer.set_terrain(terrain);
	const glm::vec2 size(float(map.width), float(map.height));
	camera = RtsCamera(glm::vec2(0.0f), size, glm::vec2(1.0f, 0.0f));
	camera.show_all();
	for (const formats::SecondMap::Unit& unit : map.units) add(unit.type, glm::vec2(unit.position[0], unit.position[1]), unit.angle, unit.player);
	for (std::size_t i = 0; i < map.trees.size(); i++)
	{
		const formats::SecondMap::Tree& tree = map.trees[i];
		// turned differently, so that they don't all look the same
		add(map.tree_names[tree.type], glm::vec2(tree.position[0], tree.position[1]), float(i * 7 % 63) * 0.1f, 0);
	}
}

void SecondMapViewer::add_cliffs(render::TerrainAsset& terrain)
{
	if (map.cliffs.empty()) return;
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
	if (vertices.empty() || !texture) return;
	const uint32_t vertex_count = uint32_t(vertices.size());
	rock.model.materials.push_back({.name = {}, .texture_index = 0, .ranges = {{.first = 0, .count = vertex_count / 3}}, .first_vertex = 0, .vertex_count = vertex_count, .texture_name = {}});
	rock.texture.emplace().levels.emplace_back().push_back(std::move(*texture));
	auto rock_model = rocks.find(index);
	if (rock_model == rocks.end()) rock_model = rocks.emplace(index, renderer.add_model(rock)).first;
	instances.push_back({.model_index = rock_model->second, .transform = glm::mat4(1.0f)});
	has_rock = true;
}

void SecondMapViewer::add(const std::string& type, glm::vec2 position, float angle, uint32_t player)
{
	auto look = looks.find(type);
	if (look == looks.end())
	{
		std::optional<Look> new_look;
		try
		{
			if (const std::optional<SecondGameModels::Look> found = game.load_look(type)) new_look = Look{.model_index = renderer.add_model(found->model.asset), .scale = found->scale, .turn = found->is_wall ? -0.5f * std::numbers::pi_v<float> : 0.0f};
		}
		catch (const std::exception& e)
		{
			spdlog::warn("{}: {}", type, e.what());
		}
		look = looks.emplace(type, new_look).first;
	}
	if (!look->second)
	{
		missing[type]++;
		return;
	}
	render::ModelInstance& instance = instances.emplace_back();
	instance.model_index = look->second->model_index;
	// ships and fish are at the surface
	const glm::vec3 place(position, std::max(get_height(position), 0.0f));
	instance.transform = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), place), angle + look->second->turn, glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(look->second->scale));
	if (player < player_colors.size()) instance.player_color = player_colors[player];
}

float SecondMapViewer::get_height(glm::vec2 position) const
{
	const glm::uvec2 cell(std::min(uint32_t(position.x), map.width - 1), std::min(uint32_t(position.y), map.height - 1));
	const glm::vec2 part = position - glm::vec2(cell);
	const auto get = [&](uint32_t x, uint32_t y) { return map.heights[map.get_corner(cell.x + x, cell.y + y)]; };
	return std::lerp(std::lerp(get(0, 0), get(1, 0), part.x), std::lerp(get(0, 1), get(1, 1), part.x), part.y);
}
} // namespace app
