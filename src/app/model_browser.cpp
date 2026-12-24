#include "app/model_browser.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace app
{
namespace
{
constexpr std::string_view model_directory = "models/";
constexpr std::string_view model_extension = ".cem";

constexpr std::string_view graphics_table_name = "db/dbgraphics.dat";

std::string to_lower_case(std::string_view text)
{
	std::string lower_case(text);
	for (char& c : lower_case)
	{
		if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return lower_case;
}

void add_material_texture_paths(const formats::CemModel& model, std::vector<std::string>& paths)
{
	for (const formats::CemMaterial& material : model.materials) paths.push_back("textures/" + material.texture_name);
	for (const formats::CemModel& part : model.parts) add_material_texture_paths(part, paths);
}
} // namespace

ModelBrowser::ModelBrowser(const std::filesystem::path& game_directory) : archive(game_directory / "Data" / "data.ssa")
{
	for (const formats::SsaArchive::Entry& entry : archive.get_entries())
	{
		if (!entry.name.starts_with(model_directory) || !entry.name.ends_with(model_extension)) continue;
		names.push_back(entry.name.substr(model_directory.size(), entry.name.size() - model_directory.size() - model_extension.size()));
	}
	std::ranges::sort(names);
	if (names.empty()) throw std::runtime_error("The game's archive has no models");

	const formats::SsaArchive::Entry* const graphics_table = archive.find(graphics_table_name);
	if (!graphics_table) throw std::runtime_error(std::format("The game's archive has no {}", graphics_table_name));
	const std::vector<formats::GraphicsEntry> graphics = formats::read_graphics_table(archive.read(*graphics_table));
	for (const formats::GraphicsEntry& entry : graphics) add_look(entry.look);
	for (const formats::GraphicsEntry& entry : graphics)
	{
		for (const formats::GraphicsEntry::Look& look : entry.alternative_looks) add_look(look);
	}
}

std::size_t ModelBrowser::find(std::string_view name) const
{
	const auto it = std::ranges::find(names, name);
	if (it == names.end()) throw std::runtime_error(std::format("There is no model named \"{}\"", name));
	return std::size_t(it - names.begin());
}

ModelSource::Model ModelBrowser::load(std::size_t index) const
{
	const std::string& name = names.at(index);
	Model loaded;
	render::ModelAsset& asset = loaded.asset;
	asset.model = formats::read_cem(archive.read(*archive.find(std::format("{}{}{}", model_directory, name, model_extension))));
	asset.texture = load_texture(name, asset.model);
	loaded.animations.push_back({.name = "all frames", .first_frame = 0, .frame_count = uint32_t(asset.model.frames.size())});
	return loaded;
}

void ModelBrowser::add_look(const formats::GraphicsEntry::Look& look)
{
	if (look.model_path.empty() || look.texture_path.empty()) return;
	const std::size_t separator = look.model_path.find_last_of('\\');
	texture_paths.emplace(to_lower_case(separator == std::string::npos ? look.model_path : look.model_path.substr(separator + 1)), look.texture_path);
}

std::optional<formats::SstTexture> ModelBrowser::load_texture(const std::string& model_name, const formats::CemModel& model) const
{
	std::vector<std::string> paths;
	const auto texture_path = texture_paths.find(to_lower_case(model_name));
	if (texture_path != texture_paths.end()) paths.push_back(texture_path->second);
	// models that the table doesn't mention are often named like their texture
	add_material_texture_paths(model, paths);
	paths.push_back(std::format("textures/{}t", model_name));
	for (const std::string& path : paths)
	{
		if (std::optional<formats::SstTexture> texture = formats::find_texture(archive, path)) return texture;
	}
	return std::nullopt;
}
} // namespace app
