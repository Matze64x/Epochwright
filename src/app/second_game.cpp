#include "app/second_game.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <ranges>
#include <stdexcept>
#include <tuple>

#include "app/nif_converter.hpp"
#include "formats/archive_helpers.hpp"
#include "formats/byte_reader.hpp"
#include "formats/nif.hpp"

namespace app
{
namespace
{
constexpr std::array<std::string_view, 4> look_types{"UnitModel", "CompositeModel", "WallModel", "FarmPlotModel"};
constexpr std::string_view unit_type = "UnitType";
constexpr int epoch_count = 15;
constexpr std::string_view state_table_type = "StateDatabase";
// What the tables call the scale of a model. Only the program had the numbers; that of buildings follows from their footprints, the others fit to them.
struct Scale
{
	std::string_view name;
	float cells_per_unit;
};
constexpr float building_scale = 0.036f;
constexpr std::string_view wall_scale_name = "kScaleWall";
constexpr std::array scales{Scale{"kScaleBuilding", building_scale}, Scale{"kScaleTree", building_scale}, Scale{wall_scale_name, building_scale}, Scale{"kScaleUnit", 0.08f}, Scale{"kScaleMountedUnit", 0.07f}, Scale{"kScaleLandAnimal", 0.06f}, Scale{"kScaleVehicle", 0.05f}};
// deeper than anything in the tables, but ends if something is based on itself
constexpr int max_ancestor_count = 16;
// of the two player colors from which the others follow, as in db/UI/dbcolor.csv
constexpr std::string_view blue_suffix = "a";
constexpr std::string_view red_suffix = "b";
// Many units and buildings look different in each part of the world: in the west, the middle east, the far east and America.
constexpr std::array<std::string_view, 4> region_suffixes{"_we", "_me", "_fe", "_am"};
constexpr float red_in_red = 250.0f;
constexpr float blue_in_red = 9.0f;

formats::ZipArchive open_archives(const std::filesystem::path& directory, std::string_view name)
{
	formats::ZipArchive archive(directory / std::format("{}.zip", name));
	// patches
	for (const std::string_view version : {"110", "120"})
	{
		const std::filesystem::path path = directory / std::format("{}_{}.zip", name, version);
		if (std::filesystem::exists(path)) archive.add(path);
	}
	return archive;
}

std::string_view remove_directory(std::string_view path)
{
	return path.substr(path.find_last_of('/') + 1);
}

std::string_view remove_extension(std::string_view name)
{
	return name.substr(0, name.find_last_of('.'));
}

// A texture exists in the colors of all players. The color goes into it in proportion to a brightness, so from what it looks like in
// blue and in red follow that brightness, which goes into the alpha channel, and what is there without the player's color.
formats::PixelImage separate_player_color(const formats::PixelImage& blue, const formats::PixelImage& red)
{
	formats::PixelImage image{.width = blue.width, .height = blue.height, .has_alpha = true, .pixels = std::vector<std::byte>(blue.pixels.size())};
	for (std::size_t i = 0; i < image.pixels.size(); i += 4)
	{
		const auto get = [&](const formats::PixelImage& source, std::size_t channel) { return std::to_integer<int>(source.pixels[i + channel]); };
		const float brightness = std::clamp(float(get(red, 0) - get(blue, 0)) / red_in_red, 0.0f, 1.0f);
		image.pixels[i] = blue.pixels[i];
		image.pixels[i + 1] = blue.pixels[i + 1];
		image.pixels[i + 2] = std::byte(std::max(get(red, 2) - int(std::lround(brightness * blue_in_red)), 0));
		image.pixels[i + 3] = get(blue, 3) < 128 ? std::byte(0) : std::byte(255 - std::lround(brightness * 127.0f));
	}
	return image;
}
} // namespace

SecondGameModels::SecondGameModels(const std::filesystem::path& game_directory) :
	tables(open_archives(game_directory / "zips", "db")), graphics(open_archives(game_directory / "zips", "graphics")), textures(open_archives(game_directory / "zips", "textures"))
{
	for (const formats::ZipArchive::Entry& entry : graphics.get_entries()) graphics_paths[formats::normalize_entry_name(remove_directory(entry.name))] = entry.name;
	for (const formats::ZipArchive::Entry& entry : tables.get_entries())
	{
		if (!entry.name.ends_with(".ddf")) continue;
		const std::vector<std::byte> data = tables.read(entry);
		for (formats::DdfObject& object : formats::read_ddf(std::string_view(reinterpret_cast<const char*>(data.data()), data.size())))
		{
			const bool is_state_table = formats::is_same_name(object.type, state_table_type);
			const bool is_type = formats::is_same_name(object.type, unit_type);
			if (!is_state_table && !is_type && std::ranges::none_of(look_types, [&](std::string_view type) { return formats::is_same_name(object.type, type); })) continue;
			std::string name = formats::normalize_entry_name(object.name);
			(is_state_table ? state_tables : is_type ? types : looks)[std::move(name)] = std::move(object);
		}
	}
	for (const auto& [key, look] : looks) add_entries(look);
	std::ranges::sort(entries, {}, [](const Entry& entry) { return std::tie(entry.look, entry.file_name); });
	for (const Entry& entry : entries) names.push_back(std::format("{} ({})", entry.look, remove_extension(entry.file_name)));
	if (names.empty()) throw std::runtime_error("The game's tables have no models");
}

std::size_t SecondGameModels::find(std::string_view name) const
{
	const auto it = std::ranges::find_if(entries, [&](const Entry& entry) { return formats::is_same_name(name, entry.look) || formats::is_same_name(name, remove_extension(entry.file_name)); });
	if (it == entries.end()) throw std::runtime_error(std::format("There is no model named \"{}\"", name));
	return std::size_t(it - entries.begin());
}

ModelSource::Model SecondGameModels::load(std::size_t index) const
{
	const formats::DdfObject& look = looks.at(formats::normalize_entry_name(entries.at(index).look));
	return load(look, entries[index].file_name, true);
}

std::optional<SecondGameModels::Look> SecondGameModels::load_look(std::string_view type) const
{
	std::string name = formats::normalize_entry_name(type);
	if (const auto it = types.find(name); it != types.end())
	{
		if (const formats::DdfValue* const visual_name = it->second.value.find("visualName")) name = formats::normalize_entry_name(visual_name->text);
	}
	const formats::DdfObject* look = find_look_with_model(name);
	// units look different in each epoch
	for (int epoch = 1; !look && epoch <= epoch_count; epoch++)
	{
		for (std::string epoch_name : {std::format("{}_{:02}", name, epoch), std::format("{}_{}", name, epoch)})
		{
			look = find_look_with_model(epoch_name);
			if (!look) continue;
			name = std::move(epoch_name);
			break;
		}
	}
	if (!look) return std::nullopt;
	// that of the whole counts for its parts
	const formats::DdfObject& whole = looks.at(name);
	std::optional<float> scale = find_scale(whole);
	if (!scale) scale = find_scale(*look);
	const formats::DdfValue* scale_type = find_value(whole, "ScaleType");
	if (!scale_type) scale_type = find_value(*look, "ScaleType");
	return Look{.model = load(*look, find_model_files(*look)[0], false), .scale = scale.value_or(building_scale), .is_wall = scale_type && formats::is_same_name(scale_type->text, wall_scale_name)};
}

const formats::DdfObject* SecondGameModels::find_look_with_model(std::string_view name, int depth) const
{
	const auto look = looks.find(formats::normalize_entry_name(name));
	if (look == looks.end() || depth > max_ancestor_count) return nullptr;
	if (!find_model_files(look->second).empty()) return &look->second;
	const formats::DdfValue* const parts = find_value(look->second, "ChildNames");
	if (!parts) return nullptr;
	for (const formats::DdfValue& part : parts->items)
	{
		if (const formats::DdfObject* const found = find_look_with_model(part.text, depth + 1)) return found;
	}
	return nullptr;
}

std::optional<float> SecondGameModels::find_scale(const formats::DdfObject& look) const
{
	if (const formats::DdfValue* const forced = find_value(look, "ForceScale"); forced && forced->get_number() > 0.0f) return forced->get_number();
	const formats::DdfValue* const name = find_value(look, "ScaleType");
	const auto scale = name ? std::ranges::find_if(scales, [&](const Scale& other) { return formats::is_same_name(other.name, name->text); }) : scales.end();
	return scale == scales.end() ? std::nullopt : std::optional(scale->cells_per_unit);
}

ModelSource::Model SecondGameModels::load_file(std::string_view file_name) const
{
	return load(formats::DdfObject{}, std::format("{}.nifcache", file_name), false);
}

std::vector<std::vector<std::string>> SecondGameModels::read_rows(std::string_view table) const
{
	const formats::ZipArchive::Entry* const entry = tables.find(table);
	if (!entry) return {};
	const std::string text = formats::to_utf8(tables.read(*entry));
	std::vector<std::vector<std::string>> rows;
	for (const auto line_range : text | std::views::split('\n'))
	{
		std::string_view line(line_range.begin(), line_range.end());
		if (line.ends_with('\r')) line.remove_suffix(1);
		if (line.empty() || line.starts_with("//") || line.starts_with('#')) continue;
		std::vector<std::string>& row = rows.emplace_back();
		for (const auto field_range : line | std::views::split(','))
		{
			const std::string_view field(field_range.begin(), field_range.end());
			const std::size_t start = field.find_first_not_of(' ');
			row.emplace_back(start == std::string_view::npos ? std::string_view() : field.substr(start, field.find_last_not_of(' ') + 1 - start));
		}
	}
	return rows;
}

std::optional<formats::PixelImage> SecondGameModels::load_texture(std::string_view file_name) const
{
	const std::string name = formats::normalize_entry_name(file_name);
	const formats::ZipArchive::Entry* const entry = textures.find(std::format("cache/texcache/{}.texcache", remove_extension(remove_directory(name))));
	if (!entry) return std::nullopt;
	return std::move(formats::read_nif_texture(textures.read(*entry)).levels[0][0]);
}

ModelSource::Model SecondGameModels::load(const formats::DdfObject& look, std::string_view file_name, bool has_all_states) const
{
	const formats::NifModel nif = formats::read_nif_model(read_graphics(file_name));
	std::vector<NifState> states;
	if (const formats::DdfValue* const state_list = find_value(look, "States"))
	{
		for (const formats::DdfValue& entry : state_list->items)
		{
			const formats::DdfValue* const name = entry.find("StateName");
			const formats::DdfValue* const animation = entry.find("AnimName");
			if (!name || !animation || animation->text.empty() || !graphics_paths.contains(formats::normalize_entry_name(animation->text))) continue;
			std::vector<formats::NifAnimation> animations = formats::read_nif_animations(read_graphics(animation->text));
			if (animations.empty()) continue;
			NifState& state = states.emplace_back(NifState{.name = name->text, .animation = std::move(animations[0]), .hidden_nodes = {}});
			const formats::DdfValue* const events = entry.find("TextKeys");
			if (!events && has_all_states) continue;
			if (!events) break;
			for (const formats::DdfValue& event : events->items)
			{
				const formats::DdfValue* const event_name = event.find("Name");
				const formats::DdfValue* const node = event.find("Data");
				if (event_name && node && event_name->text == "HIDE_NODE") state.hidden_nodes.push_back(node->text);
			}
			if (!has_all_states) break;
		}
	}

	ConvertedNif converted = convert_nif(nif, states);
	Model model;
	model.asset.texture.emplace().levels.emplace_back();
	for (const std::string& texture : converted.textures)
	{
		Image image = load_image(texture);
		if (image.has_player_mask) converted.model.materials[model.asset.texture->levels[0].size()].name = render::player_mask_material;
		model.asset.texture->levels[0].push_back(std::move(image.pixels));
	}
	model.asset.model = std::move(converted.model);
	for (ConvertedNif::State& state : converted.states) model.animations.push_back({.name = std::move(state.name), .first_frame = state.first_frame, .frame_count = state.frame_count});
	return model;
}

void SecondGameModels::add_entries(const formats::DdfObject& look)
{
	for (std::string& file_name : find_model_files(look)) entries.push_back(Entry{.look = look.name, .file_name = std::move(file_name)});
}

std::vector<std::string> SecondGameModels::find_model_files(const formats::DdfObject& look) const
{
	std::vector<std::string> files;
	const formats::DdfValue* model = find_value(look, "DefaultModel");
	// some have several to choose from
	const formats::DdfValue* const models = model ? nullptr : find_value(look, "DefaultModelList");
	if (models && !models->items.empty()) model = &models->items[0];
	if (!model) return files;
	const std::string name = formats::normalize_entry_name(remove_extension(model->text));
	const auto add = [&](std::string file_name)
	{
		if (graphics_paths.contains(file_name)) files.push_back(std::move(file_name));
	};
	add(std::format("{}.nifcache", name));
	for (const std::string_view suffix : region_suffixes) add(std::format("{}{}.nifcache", name, suffix));
	return files;
}

const formats::DdfValue* SecondGameModels::find_value(const formats::DdfObject& look, std::string_view name) const
{
	const formats::DdfObject* current = &look;
	for (int i = 0; i < max_ancestor_count; i++)
	{
		if (const formats::DdfValue* const value = current->value.find(name)) return value;
		if (const formats::DdfValue* const table_name = current->value.find("StateDatabaseName"))
		{
			const auto table = state_tables.find(formats::normalize_entry_name(table_name->text));
			const formats::DdfValue* const value = table == state_tables.end() ? nullptr : table->second.value.find(name);
			if (value) return value;
		}
		const formats::DdfValue* const parent = current->value.find("Parent");
		const auto it = parent ? looks.find(formats::normalize_entry_name(parent->text)) : looks.end();
		if (it == looks.end()) return nullptr;
		current = &it->second;
	}
	return nullptr;
}

std::vector<std::byte> SecondGameModels::read_graphics(std::string_view file_name) const
{
	const auto it = graphics_paths.find(formats::normalize_entry_name(file_name));
	if (it == graphics_paths.end()) throw std::runtime_error(std::format("The game has no file \"{}\"", file_name));
	return graphics.read(*graphics.find(it->second));
}

SecondGameModels::Image SecondGameModels::load_image(std::string_view file_name) const
{
	const std::string name = formats::normalize_entry_name(file_name);
	const std::string_view plain_name = remove_extension(remove_directory(name));
	const formats::ZipArchive::Entry* const entry = textures.find(std::format("cache/texcache/{}.texcache", plain_name));
	if (!entry) return Image{.pixels = {.width = 1, .height = 1, .has_alpha = false, .pixels = {std::byte(160), std::byte(160), std::byte(160), std::byte(255)}}};
	const std::vector<std::byte> data = textures.read(*entry);
	const formats::ZipArchive::Entry* const blue = textures.find(std::format("cache/pcpcache/{}{}.pcpatch", plain_name, blue_suffix));
	const formats::ZipArchive::Entry* const red = textures.find(std::format("cache/pcpcache/{}{}.pcpatch", plain_name, red_suffix));
	if (!blue || !red) return Image{.pixels = std::move(formats::read_nif_texture(data).levels[0][0])};
	return Image{.pixels = separate_player_color(formats::read_patched_nif_texture(data, textures.read(*blue)), formats::read_patched_nif_texture(data, textures.read(*red))), .has_player_mask = true};
}
} // namespace app
