#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/model_source.hpp"
#include "formats/graphics_table.hpp"
#include "formats/ssa.hpp"
#include "formats/sst.hpp"
#include "render/model_renderer.hpp"

namespace app
{
// Finds the models in the game's main archive and loads them with their textures.
class ModelBrowser : public ModelSource
{
public:
	// the directory that the game is installed in
	explicit ModelBrowser(const std::filesystem::path& game_directory);

	const std::vector<std::string>& get_names() const override { return names; }
	std::size_t find(std::string_view name) const override;
	Model load(std::size_t index) const override;

private:
	formats::SsaArchive archive;
	std::vector<std::string> names;
	// from the lower case names of the models to the paths of their textures; the first use of a model counts
	std::map<std::string, std::string> texture_paths;

	void add_look(const formats::GraphicsEntry::Look& look);
	std::optional<formats::SstTexture> load_texture(const std::string& model_name, const formats::CemModel& model) const;
};
} // namespace app
