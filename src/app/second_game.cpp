#include "app/second_game.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <stdexcept>
#include <tuple>

#include "app/nif_converter.hpp"
#include "formats/archive_helpers.hpp"
#include "formats/nif.hpp"

namespace app
{
namespace
{
constexpr std::string_view look_type = "UnitModel";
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
			if (!formats::is_same_name(object.type, look_type)) continue;
			std::string name = formats::normalize_entry_name(object.name);
			looks[std::move(name)] = std::move(object);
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
	const formats::NifModel nif = formats::read_nif_model(read_graphics(entries[index].file_name));
	std::vector<NifState> states;
	if (const formats::DdfValue* const state_list = find_value(look, "States"))
	{
		for (const formats::DdfValue& entry : state_list->items)
		{
			const formats::DdfValue* const name = entry.find("StateName");
			const formats::DdfValue* const file_name = entry.find("AnimName");
			if (!name || !file_name || file_name->text.empty() || !graphics_paths.contains(formats::normalize_entry_name(file_name->text))) continue;
			std::vector<formats::NifAnimation> animations = formats::read_nif_animations(read_graphics(file_name->text));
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
	const formats::DdfValue* const model = find_value(look, "DefaultModel");
	if (!model) return;
	const std::string name = formats::normalize_entry_name(remove_extension(model->text));
	const auto add = [&](std::string file_name)
	{
		if (graphics_paths.contains(file_name)) entries.push_back(Entry{.look = look.name, .file_name = std::move(file_name)});
	};
	add(std::format("{}.nifcache", name));
	for (const std::string_view suffix : region_suffixes) add(std::format("{}{}.nifcache", name, suffix));
}

const formats::DdfValue* SecondGameModels::find_value(const formats::DdfObject& look, std::string_view name) const
{
	const formats::DdfObject* current = &look;
	for (int i = 0; i < max_ancestor_count; i++)
	{
		if (const formats::DdfValue* const value = current->value.find(name)) return value;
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
