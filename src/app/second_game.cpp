#include "app/second_game.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <ranges>
#include <stdexcept>
#include <tuple>

#include "app/nif_converter.hpp"
#include "app/third_tables.hpp"
#include "formats/archive_helpers.hpp"
#include "formats/byte_reader.hpp"
#include "formats/nif.hpp"

namespace app
{
namespace
{
constexpr std::array<std::string_view, 4> look_types{"UnitModel", "CompositeModel", "WallModel", "FarmPlotModel"};
constexpr std::string_view unit_type = "UnitType";
constexpr std::string_view farm_plot_type = "FarmPlotModel";
// in units of its model
constexpr float farm_plot_size = 50.0f;
// of all four plots, in cells
constexpr float farm_size = 2.0f;
// what everything does as long as nothing happens
constexpr std::array<std::string_view, 1> first_state{"Idle"};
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
constexpr std::array scales{Scale{"kScaleBuilding", building_scale}, Scale{"kScaleTree", building_scale}, Scale{wall_scale_name, 0.0283f}, Scale{"kScaleUnit", 0.08f}, Scale{"kScaleMountedUnit", 0.07f}, Scale{"kScaleLandAnimal", 0.06f}, Scale{"kScaleVehicle", 0.05f}};
// deeper than anything in the tables, but ends if something is based on itself
constexpr int max_ancestor_count = 16;
// of the two player colors from which the others follow, as in db/UI/dbcolor.csv
constexpr std::string_view blue_suffix = "a";
constexpr std::string_view red_suffix = "b";
// Many units and buildings look different in each part of the world: in the west, the middle east, the far east and America.
constexpr std::array<std::string_view, 4> region_suffixes{"_we", "_me", "_fe", "_am"};
constexpr float red_in_red = 250.0f;
constexpr float blue_in_red = 9.0f;

// an archive that only the third game has, with models and textures
constexpr std::string_view third_patch_name = "patch1_1";
// models of its units have one for the distance as well
constexpr std::string_view near_suffix = "_lod_high";
// which says how large they are
constexpr std::string_view third_size_directory = "db/unitvisualsiminfo/sync/";
constexpr std::string_view third_player_color_suffix = "_pc";

formats::ZipArchive open_archives(const std::filesystem::path& directory, std::string_view name)
{
	formats::ZipArchive archive(directory / std::format("{}.zip", name));
	const auto add = [&](std::string_view other)
	{
		if (std::filesystem::path path = directory / std::format("{}.zip", other); std::filesystem::exists(path)) archive.add(path);
	};
	// patches
	for (const std::string_view version : {"110", "120"}) add(std::format("{}_{}", name, version));
	// of the third game
	if (name == "db") add("dbtext");
	if (name == "graphics" || name == "textures") add(third_patch_name);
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

// What the third game's mask has goes into the player's color.
formats::PixelImage add_player_color(formats::PixelImage image, const formats::PixelImage& mask)
{
	const bool has_holes = image.has_alpha;
	for (uint32_t y = 0; y < image.height; y++)
	{
		for (uint32_t x = 0; x < image.width; x++)
		{
			std::byte* const pixel = &image.pixels[(std::size_t(y) * image.width + x) * 4];
			const std::size_t mask_pixel = (std::size_t(y * mask.height / image.height) * mask.width + x * mask.width / image.width) * 4;
			const float part = float(std::to_integer<int>(mask.pixels[mask_pixel])) / 255.0f;
			int brightest = 0;
			for (std::size_t i = 0; i < 3; i++) brightest = std::max(brightest, std::to_integer<int>(pixel[i]));
			for (std::size_t i = 0; i < 3; i++) pixel[i] = std::byte(std::lround(float(std::to_integer<int>(pixel[i])) * (1.0f - part)));
			pixel[3] = has_holes && std::to_integer<int>(pixel[3]) < 128 ? std::byte(0) : std::byte(255 - std::lround(part * float(brightest) / 255.0f * 127.0f));
		}
	}
	image.has_alpha = true;
	return image;
}
} // namespace

SecondGameModels::SecondGameModels(const std::filesystem::path& game_directory) :
	directory(game_directory), is_third_game(std::filesystem::exists(game_directory / "zips" / std::format("{}.zip", third_patch_name))), tables(open_archives(game_directory / "zips", "db")), graphics(open_archives(game_directory / "zips", "graphics")), textures(open_archives(game_directory / "zips", "textures")), sounds(open_archives(game_directory / "zips", "sounds"))
{
	for (const formats::ZipArchive::Entry& entry : sounds.get_entries()) sound_paths[formats::normalize_entry_name(remove_directory(entry.name))] = entry.name;
	for (const formats::ZipArchive::Entry& entry : graphics.get_entries()) graphics_paths[formats::normalize_entry_name(remove_directory(entry.name))] = entry.name;
	for (const formats::ZipArchive::Entry& entry : tables.get_entries())
	{
		const std::string path = formats::normalize_entry_name(entry.name);
		const bool is_xml = path.ends_with(".xml");
		if (!path.ends_with(".ddf") && !is_xml) continue;
		const std::vector<std::byte> data = tables.read(entry);
		const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
		if (!is_xml)
		{
			for (formats::DdfObject& object : formats::read_ddf(text)) add_object(std::move(object));
			continue;
		}
		// only those of the units matter
		const bool is_size = path.starts_with(third_size_directory);
		if (path.contains("/unitvisualsiminfo/") && !is_size) continue;
		for (formats::DdfObject& object : read_third_table(text))
		{
			if (!is_size) add_object(std::move(object));
			else if (const formats::DdfValue* const scale = object.value.find("Scale")) unit_scales[formats::normalize_entry_name(object.name)] = scale->get_number();
		}
	}
	read_sprites();
	for (const auto& [key, look] : looks) add_entries(look);
	std::ranges::sort(entries, {}, [](const Entry& entry) { return std::tie(entry.look, entry.file_name); });
	for (const Entry& entry : entries) names.push_back(std::format("{} ({})", entry.look, remove_extension(entry.file_name)));
	if (names.empty()) throw std::runtime_error("The game's tables have no models");
}

void SecondGameModels::add_object(formats::DdfObject object)
{
	std::string name = formats::normalize_entry_name(object.name);
	if (formats::is_same_name(object.type, unit_type)) types[std::move(name)] = std::move(object);
	else if (formats::is_same_name(object.type, state_table_type)) state_tables[std::move(name)] = std::move(object);
	else if (std::ranges::any_of(look_types, [&](std::string_view type) { return formats::is_same_name(object.type, type); })) looks[std::move(name)] = std::move(object);
	else other_objects[{formats::normalize_entry_name(object.type), std::move(name)}] = std::move(object);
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
	return load(look, entries[index].file_name, std::nullopt);
}

std::optional<SecondGameModels::FoundLook> SecondGameModels::find_look(std::string_view type) const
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
	if (formats::is_same_name(look->type, farm_plot_type)) return FoundLook{.look = look, .scale = farm_size / (2.0f * farm_plot_size), .is_wall = false};
	return FoundLook{.look = look, .scale = scale.value_or(building_scale), .is_wall = scale_type && formats::is_same_name(scale_type->text, wall_scale_name)};
}

std::optional<SecondGameModels::Look> SecondGameModels::load_look(std::string_view type) const
{
	return load_look(type, first_state);
}

std::optional<SecondGameModels::Look> SecondGameModels::load_look(std::string_view type, std::span<const std::string_view> states, uint32_t region) const
{
	const std::optional<FoundLook> found = find_look(type);
	if (!found) return std::nullopt;
	if (formats::is_same_name(found->look->type, farm_plot_type)) return Look{.model = load_farm(*found->look), .scale = found->scale, .is_wall = false};
	const std::vector<std::string> files = find_model_files(*found->look);
	const auto file = std::ranges::find_if(files, [&](const std::string& name) { return remove_extension(name).ends_with(region_suffixes.at(region)); });
	return Look{.model = load(*found->look, file == files.end() ? files[0] : *file, states), .scale = found->scale, .is_wall = found->is_wall};
}

// four plots next to each other
ModelSource::Model SecondGameModels::load_farm(const formats::DdfObject& plot) const
{
	const std::vector<std::string> files = find_model_files(plot);
	// with everything ripe; the first one is only soil
	Model model = load(plot, files[files.size() > 1 ? 1 : 0], first_state);
	formats::CemModel& farm = model.asset.model;
	const formats::CemModel single = farm;
	const uint32_t vertex_count = uint32_t(single.frames.at(0).vertices.size());
	for (formats::CemFrame& frame : farm.frames) frame.vertices.clear();
	for (std::vector<uint32_t>& level : farm.levels) level.clear();
	farm.materials.clear();
	uint32_t copy = 0;
	for (const float x : {-0.5f, 0.5f})
	{
		for (const float y : {-0.5f, 0.5f})
		{
			for (std::size_t i = 0; i < single.frames.size(); i++)
			{
				for (formats::CemVertex vertex : single.frames[i].vertices)
				{
					vertex.position[0] += x * farm_plot_size;
					vertex.position[1] += y * farm_plot_size;
					farm.frames[i].vertices.push_back(vertex);
				}
			}
			for (formats::CemMaterial material : single.materials)
			{
				for (std::size_t level = 0; level < material.ranges.size(); level++) material.ranges[level].first += uint32_t(single.levels[level].size() / 3) * copy;
				material.first_vertex += vertex_count * copy;
				farm.materials.push_back(std::move(material));
			}
			for (std::size_t level = 0; level < single.levels.size(); level++) farm.levels[level].append_range(single.levels[level]);
			copy++;
		}
	}
	return model;
}

std::optional<float> SecondGameModels::find_look_scale(std::string_view type) const
{
	const std::optional<FoundLook> found = find_look(type);
	return found ? std::optional(found->scale) : std::nullopt;
}

const formats::DdfObject* SecondGameModels::find_object(std::string_view type, std::string_view name) const
{
	const auto object = other_objects.find({formats::normalize_entry_name(type), formats::normalize_entry_name(name)});
	return object == other_objects.end() ? nullptr : &object->second;
}

std::vector<const formats::DdfObject*> SecondGameModels::find_objects(std::string_view type) const
{
	std::vector<const formats::DdfObject*> found;
	const std::string key = formats::normalize_entry_name(type);
	for (auto object = other_objects.lower_bound({key, {}}); object != other_objects.end() && object->first.first == key; ++object) found.push_back(&object->second);
	return found;
}

const formats::DdfValue* SecondGameModels::find_inherited(std::string_view type, const std::function<const formats::DdfValue*(const formats::DdfObject&)>& find) const
{
	auto current = types.find(formats::normalize_entry_name(type));
	for (int i = 0; i < max_ancestor_count && current != types.end(); i++)
	{
		if (const formats::DdfValue* const value = find(current->second)) return value;
		const formats::DdfValue* const parent = current->second.value.find("Parent");
		if (!parent) return nullptr;
		current = types.find(formats::normalize_entry_name(parent->text));
	}
	return nullptr;
}

const formats::DdfValue* SecondGameModels::find_property(std::string_view type, std::string_view name) const
{
	return find_inherited(type, [&](const formats::DdfObject& object)
	{
		const formats::DdfValue* const properties = object.value.find("properties");
		return properties ? properties->find(name) : nullptr;
	});
}

const formats::DdfValue* SecondGameModels::find_ability(std::string_view type, std::string_view name) const
{
	return find_inherited(type, [&](const formats::DdfObject& object) -> const formats::DdfValue*
	{
		const formats::DdfValue* const abilities = object.value.find("abilities");
		if (!abilities) return nullptr;
		const auto ability = std::ranges::find_if(abilities->items, [&](const formats::DdfValue& item) { return formats::is_same_name(item.text, name); });
		return ability == abilities->items.end() ? nullptr : &*ability;
	});
}

const formats::DdfValue* SecondGameModels::find_sound_list(std::string_view type, std::string_view name) const
{
	return find_inherited(type, [&](const formats::DdfObject& object)
	{
		const formats::DdfValue* const lists = object.value.find("sounds");
		return lists ? lists->find(name) : nullptr;
	});
}

bool SecondGameModels::is_a(std::string_view type, std::string_view ancestor) const
{
	bool is_found = false;
	find_inherited(type, [&](const formats::DdfObject& object) -> const formats::DdfValue*
	{
		is_found |= formats::is_same_name(object.name, ancestor);
		return nullptr;
	});
	return is_found;
}

std::map<std::string, std::string> SecondGameModels::read_texts() const
{
	constexpr std::string_view quotes = "\"\"\"";
	std::map<std::string, std::string> texts;
	for (const formats::ZipArchive::Entry& entry : tables.get_entries())
	{
		if (!formats::normalize_entry_name(entry.name).contains("/text/") || !entry.name.ends_with(".utf8")) continue;
		const std::vector<std::byte> data = tables.read(entry);
		const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
		for (const auto line_range : text | std::views::split('\n'))
		{
			// name,"""text"""
			const std::string_view line(line_range.begin(), line_range.end());
			const std::size_t comma = line.find(',');
			if (comma == std::string_view::npos || line.starts_with("//")) continue;
			std::string_view value = line.substr(comma + 1);
			const std::size_t start = value.find(quotes);
			const std::size_t end = value.rfind(quotes);
			if (start == std::string_view::npos || end <= start) continue;
			texts[formats::normalize_entry_name(line.substr(0, comma))] = std::string(value.substr(start + quotes.size(), end - start - quotes.size()));
		}
	}
	return texts;
}

std::vector<SecondGameModels::Sound> SecondGameModels::read_sounds() const
{
	std::vector<Sound> found;
	for (const std::string_view table : {"db/Audio/dbsound.csv", "db/Audio/dbsound_ambient.csv"})
	{
		for (const std::vector<std::string>& row : read_rows(table))
		{
			if (row.size() < 3 || row[0].empty() || !sound_paths.contains(formats::normalize_entry_name(row[1]))) continue;
			Sound sound{.name = row[0], .file_name = row[1], .volume = 1.0f};
			std::from_chars(row[2].data(), row[2].data() + row[2].size(), sound.volume);
			found.push_back(std::move(sound));
		}
	}
	return found;
}

std::optional<std::vector<std::byte>> SecondGameModels::load_sound(std::string_view file_name) const
{
	const auto path = sound_paths.find(formats::normalize_entry_name(file_name));
	const formats::ZipArchive::Entry* const entry = path == sound_paths.end() ? nullptr : sounds.find(path->second);
	return entry ? std::optional(sounds.read(*entry)) : std::nullopt;
}

std::optional<std::string> SecondGameModels::find_state_sound(std::string_view type, std::string_view state) const
{
	const std::optional<FoundLook> found = find_look(type);
	const formats::DdfValue* const states = found ? find_value(*found->look, "States") : nullptr;
	if (!states) return std::nullopt;
	for (const formats::DdfValue& entry : states->items)
	{
		const formats::DdfValue* const name = entry.find("StateName");
		const formats::DdfValue* const events = entry.find("TextKeys");
		if (!name || !events || !formats::is_same_name(name->text, state)) continue;
		for (const formats::DdfValue& event : events->items)
		{
			// also those that go on
			const formats::DdfValue* const event_name = event.find("Name");
			const formats::DdfValue* const sound = event.find("Data");
			if (event_name && sound && (event_name->text == "PLAY_SOUND" || event_name->text.starts_with("START_SOUND"))) return sound->text;
		}
	}
	return std::nullopt;
}

void SecondGameModels::read_sprites()
{
	const auto parse = [](const std::string& text)
	{
		uint32_t value = 0;
		std::from_chars(text.data(), text.data() + text.size(), value);
		return value;
	};
	for (const formats::ZipArchive::Entry& entry : tables.get_entries())
	{
		const bool is_packed = entry.name.contains("/PackedSprites/");
		if ((!is_packed && !entry.name.contains("/UnpackedSprites/")) || !entry.name.ends_with(".csv")) continue;
		for (const std::vector<std::string>& row : read_rows(entry.name))
		{
			constexpr std::size_t field_count = 6;
			if (row.size() < field_count) continue;
			std::string file_name = row[1];
			std::erase(file_name, '"');
			// some are only in one of the two
			if (!textures.find(std::format("cache/texcache/{}.texcache", remove_extension(remove_directory(formats::normalize_entry_name(file_name)))))) continue;
			Sprite sprite{.file_name = std::move(file_name), .x = parse(row[2]), .y = parse(row[3]), .width = parse(row[4]), .height = parse(row[5])};
			sprites.insert_or_assign(formats::normalize_entry_name(row[0]), std::move(sprite));
		}
	}
}

std::optional<formats::PixelImage> SecondGameModels::load_sprite(std::string_view name, uint32_t region) const
{
	// each part of the world has its own of some
	const std::string key = formats::normalize_entry_name(name);
	auto sprite = sprites.find(key);
	for (const std::string_view suffix : {region_suffixes.at(region), region_suffixes[0]})
	{
		if (sprite == sprites.end()) sprite = sprites.find(key + std::string(suffix));
	}
	if (sprite == sprites.end()) return std::nullopt;
	const std::optional<formats::PixelImage> image = load_texture(sprite->second.file_name);
	const auto& [file_name, x, y, width, height] = sprite->second;
	if (!image || width == 0 || height == 0 || x >= image->width || y >= image->height) return std::nullopt;
	formats::PixelImage part{.width = std::min(width, image->width - x), .height = std::min(height, image->height - y), .has_alpha = image->has_alpha, .pixels = {}};
	for (uint32_t row = 0; row < part.height; row++)
	{
		const auto start = image->pixels.begin() + std::ptrdiff_t((std::size_t(y + row) * image->width + x) * 4);
		part.pixels.insert(part.pixels.end(), start, start + std::ptrdiff_t(part.width * 4));
	}
	return part;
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
	// its models are in cells already
	if (is_third_game)
	{
		const auto unit_scale = unit_scales.find(formats::normalize_entry_name(look.name));
		return unit_scale == unit_scales.end() ? 1.0f : unit_scale->second;
	}
	if (const formats::DdfValue* const forced = find_value(look, "ForceScale"); forced && forced->get_number() > 0.0f)
	{
		// Leaders have one for models that are smaller than theirs. They only stand out a little.
		constexpr float largest_person = 0.1f;
		const formats::DdfValue* const parent = look.value.find("Parent");
		return parent && formats::is_same_name(parent->text, "BaseHuman") ? std::min(forced->get_number(), largest_person) : forced->get_number();
	}
	const formats::DdfValue* const name = find_value(look, "ScaleType");
	const auto scale = name ? std::ranges::find_if(scales, [&](const Scale& other) { return formats::is_same_name(other.name, name->text); }) : scales.end();
	return scale == scales.end() ? std::nullopt : std::optional(scale->cells_per_unit);
}

ModelSource::Model SecondGameModels::load_file(std::string_view file_name) const
{
	return load(formats::DdfObject{}, std::format("{}.nifcache", file_name), first_state);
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

ModelSource::Model SecondGameModels::load(const formats::DdfObject& look, std::string_view file_name, std::optional<std::span<const std::string_view>> wanted_states) const
{
	const formats::NifModel nif = formats::read_nif_model(read_graphics(file_name));
	std::vector<NifState> states;
	if (const formats::DdfValue* const state_list = find_value(look, "States"))
	{
		for (const formats::DdfValue& entry : state_list->items)
		{
			const formats::DdfValue* const name = entry.find("StateName");
			const formats::DdfValue* const animation = entry.find("AnimName");
			const auto is_wanted = [&] { return !wanted_states || std::ranges::any_of(*wanted_states, [&](std::string_view wanted) { return formats::is_same_name(name->text, wanted); }); };
			if (!name || !is_wanted() || !animation || animation->text.empty() || !graphics_paths.contains(formats::normalize_entry_name(animation->text))) continue;
			std::vector<formats::NifAnimation> animations = formats::read_nif_animations(read_graphics(animation->text));
			if (animations.empty()) continue;
			NifState& state = states.emplace_back(NifState{.name = name->text, .animation = std::move(animations[0]), .hidden_nodes = {}});
			const formats::DdfValue* const events = entry.find("TextKeys");
			if (!events) continue;
			for (const formats::DdfValue& event : events->items)
			{
				const formats::DdfValue* const event_name = event.find("Name");
				const formats::DdfValue* const node = event.find("Data");
				if (event_name && node && event_name->text == "HIDE_NODE") state.hidden_nodes.push_back(node->text);
			}
		}
	}

	ConvertedNif converted = convert_nif(nif, states);
	if (is_third_game && file_name.starts_with("tree_"))
	{
		// most of their leaves look away from the sun, and would be almost black
		for (formats::CemFrame& frame : converted.model.frames)
		{
			for (formats::CemVertex& vertex : frame.vertices) vertex.normal = {vertex.normal[0] * 0.5f, vertex.normal[1] * 0.5f, std::abs(vertex.normal[2]) * 0.5f + 0.75f};
		}
	}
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
	const auto add = [&](std::string file_name)
	{
		if (graphics_paths.contains(file_name)) files.push_back(std::move(file_name));
	};
	// farms have a model for each state, from the seeds to the harvest
	const formats::DdfValue* const states = model || !formats::is_same_name(look.type, farm_plot_type) ? nullptr : find_value(look, "States");
	for (std::size_t i = 0; states && i < states->items.size(); i++)
	{
		if (const formats::DdfValue* const state_model = states->items[i].find("ModelName")) add(std::format("{}.nifcache", formats::normalize_entry_name(remove_extension(state_model->text))));
	}
	if (!model) return files;
	const std::string name = formats::normalize_entry_name(remove_extension(model->text));
	add(std::format("{}.nifcache", name));
	if (is_third_game && files.empty()) add(std::format("{}{}.nifcache", name, near_suffix));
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
	if (is_third_game)
	{
		formats::PixelImage pixels = std::move(formats::read_nif_texture(data).levels[0][0]);
		const formats::ZipArchive::Entry* const mask = textures.find(std::format("cache/texcache/{}{}.texcache", plain_name, third_player_color_suffix));
		if (!mask) return Image{.pixels = std::move(pixels)};
		return Image{.pixels = add_player_color(std::move(pixels), formats::read_nif_texture(textures.read(*mask)).levels[0][0]), .has_player_mask = true};
	}
	const formats::ZipArchive::Entry* const blue = textures.find(std::format("cache/pcpcache/{}{}.pcpatch", plain_name, blue_suffix));
	const formats::ZipArchive::Entry* const red = textures.find(std::format("cache/pcpcache/{}{}.pcpatch", plain_name, red_suffix));
	if (!blue || !red) return Image{.pixels = std::move(formats::read_nif_texture(data).levels[0][0])};
	return Image{.pixels = separate_player_color(formats::read_patched_nif_texture(data, textures.read(*blue)), formats::read_patched_nif_texture(data, textures.read(*red))), .has_player_mask = true};
}
} // namespace app
