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
	struct Look
	{
		Model model;
		// in cells per unit of the model
		float scale;
		// walls, whose angle on maps is the direction they run in, which is to the side of their models
		bool is_wall;
	};
	// How something of this type looks where nobody has a civilization or epoch yet, in its first state: in the first epoch that has
	// it. None if it has no model.
	std::optional<Look> load_look(std::string_view type) const;
	// a model that no table mentions, by the name of its file
	Model load_file(std::string_view file_name) const;
	// by the name of its file, as artists call it; none if there is no such texture
	std::optional<formats::PixelImage> load_texture(std::string_view file_name) const;
	// the lines of one of the game's tables that are separated by commas, without comments; empty if there is no such table
	std::vector<std::vector<std::string>> read_rows(std::string_view table) const;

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
	// what the tables call a UnitModel, CompositeModel and so on, by its lower case name
	std::unordered_map<std::string, formats::DdfObject> looks;
	// the UnitTypes, by their lower case names
	std::unordered_map<std::string, formats::DdfObject> types;
	// the states of those that share them, by their lower case names
	std::unordered_map<std::string, formats::DdfObject> state_tables;
	// what can be shown: a model of a look, with the names of both
	struct Entry
	{
		std::string look;
		std::string file_name;
	};
	std::vector<Entry> entries;
	// of the entries
	std::vector<std::string> names;

	// The look with this name that has a model of its own: itself, or else the first of its parts. Nullptr if there is none.
	const formats::DdfObject* find_look_with_model(std::string_view name, int depth = 0) const;
	// none if it doesn't say so
	std::optional<float> find_scale(const formats::DdfObject& look) const;
	void add_entries(const formats::DdfObject& look);
	// where the model of a look can be, by region
	std::vector<std::string> find_model_files(const formats::DdfObject& look) const;
	Model load(const formats::DdfObject& look, std::string_view file_name, bool has_all_states) const;
	// nullptr if neither the look nor what it is based on has it
	const formats::DdfValue* find_value(const formats::DdfObject& look, std::string_view name) const;
	std::vector<std::byte> read_graphics(std::string_view file_name) const;
	Image load_image(std::string_view file_name) const;
};
} // namespace app
