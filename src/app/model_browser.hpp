#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "formats/ssa.hpp"
#include "render/model_renderer.hpp"

namespace app
{
// Finds the models in the game's main archive and loads them with their textures.
class ModelBrowser
{
public:
	// the directory that the game is installed in
	explicit ModelBrowser(const std::filesystem::path& game_directory);

	const std::vector<std::string>& get_names() const { return names; }
	// throws a std::runtime_error if there is no such model
	std::size_t find(std::string_view name) const;
	render::ModelAsset load(std::size_t index) const;

private:
	formats::SsaArchive archive;
	std::vector<std::string> names;
};
} // namespace app
