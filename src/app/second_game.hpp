#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "app/model_source.hpp"
#include "formats/ddf.hpp"
#include "formats/sst.hpp"
#include "formats/zip.hpp"

namespace app
{
// The units and buildings of Empire Earth II as they look, with what they do.
class SecondGameModels : public ModelSource
{
public:
	// the directory that the game is installed in
	explicit SecondGameModels(const std::filesystem::path& game_directory);

	const std::vector<std::string>& get_names() const override { return names; }
	std::size_t find(std::string_view name) const override;
	Model load(std::size_t index) const override;

private:
	struct Image
	{
		formats::PixelImage pixels;
		// whether its alpha channel has the player's color, as render::player_mask_material says
		bool has_player_mask = false;
	};

	formats::ZipArchive tables;
	formats::ZipArchive graphics;
	formats::ZipArchive textures;
	// from the lower case names of models and animations without their directories
	std::unordered_map<std::string, std::string> graphics_paths;
	// what the tables call a UnitModel, by its lower case name
	std::unordered_map<std::string, formats::DdfObject> looks;
	// what can be shown: a model of a look, with the names of both
	struct Entry
	{
		std::string look;
		std::string file_name;
	};
	std::vector<Entry> entries;
	// of the entries
	std::vector<std::string> names;

	void add_entries(const formats::DdfObject& look);
	// nullptr if neither the look nor what it is based on has it
	const formats::DdfValue* find_value(const formats::DdfObject& look, std::string_view name) const;
	std::vector<std::byte> read_graphics(std::string_view file_name) const;
	Image load_image(std::string_view file_name) const;
};
} // namespace app
