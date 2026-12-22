#include "app/model_browser.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <stdexcept>

namespace app
{
namespace
{
constexpr std::string_view model_directory = "models/";
constexpr std::string_view model_extension = ".cem";

void add_textures(const formats::SsaArchive& archive, const std::string& model_name, const formats::CemModel& model, render::ModelAsset& asset)
{
	for (const formats::CemMaterial& material : model.materials)
	{
		if (asset.texture_indices.contains(material.texture_name)) continue;
		// The game's tables tell which textures an object uses. Until they are read, the names have to do: the one in the
		// model is often outdated, but most textures are named after their model.
		for (const std::string& name : {material.texture_name, model_name + "t"})
		{
			const formats::SsaArchive::Entry* const entry = archive.find(std::format("textures/{}.sst", name));
			if (!entry) continue;
			asset.texture_indices[material.texture_name] = asset.textures.size();
			asset.textures.push_back(formats::read_sst(archive.read(*entry)));
			break;
		}
	}
	for (const formats::CemModel& part : model.parts) add_textures(archive, model_name, part, asset);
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
}

std::size_t ModelBrowser::find(std::string_view name) const
{
	const auto it = std::ranges::find(names, name);
	if (it == names.end()) throw std::runtime_error(std::format("There is no model named \"{}\"", name));
	return std::size_t(it - names.begin());
}

render::ModelAsset ModelBrowser::load(std::size_t index) const
{
	const std::string& name = names.at(index);
	render::ModelAsset asset;
	asset.model = formats::read_cem(archive.read(*archive.find(std::format("{}{}{}", model_directory, name, model_extension))));
	add_textures(archive, name, asset.model, asset);
	return asset;
}
} // namespace app
