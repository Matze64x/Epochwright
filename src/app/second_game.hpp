#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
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
// The units and buildings of Empire Earth II or III as they look, with what they do.
class SecondGameModels : public ModelSource
{
public:
	// the directory that the game is installed in
	explicit SecondGameModels(const std::filesystem::path& game_directory);

	const std::filesystem::path& get_directory() const { return directory; }
	// whether it is Empire Earth III
	bool is_third() const { return is_third_game; }
	const std::vector<std::string>& get_names() const override { return names; }
	std::size_t find(std::string_view name) const override;
	Model load(std::size_t index) const override;
	// the parts of the world, which build and dress differently
	static constexpr std::array<std::string_view, 4> region_names{"Western", "MiddleEast", "FarEast", "MesoAmer"};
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
	// The same with what it does in some of its states; those that it doesn't have are left out. The region is one of region_names.
	std::optional<Look> load_look(std::string_view type, std::span<const std::string_view> states, uint32_t region = 0) const;
	// a model that no table mentions, by the name of its file
	Model load_file(std::string_view file_name) const;
	// The scale of that look, without loading it. None if it has no model.
	std::optional<float> find_look_scale(std::string_view type) const;
	// the types of units, buildings, resources and so on, by their lower case names
	const std::map<std::string, formats::DdfObject>& get_types() const { return types; }
	// what the tables define besides types and looks, such as an UpgradeRefSet; nullptr if there is none with this name
	const formats::DdfObject* find_object(std::string_view type, std::string_view name) const;
	// all of a type
	std::vector<const formats::DdfObject*> find_objects(std::string_view type) const;
	// a property of a unit type or what it is based on; nullptr if there is none
	const formats::DdfValue* find_property(std::string_view type, std::string_view name) const;
	// the same for one of its abilities, such as "Attack"
	const formats::DdfValue* find_ability(std::string_view type, std::string_view name) const;
	// the names of the sounds for something that it does, such as "sndSelection"
	const formats::DdfValue* find_sound_list(std::string_view type, std::string_view name) const;
	// whether it is this type, or based on it
	bool is_a(std::string_view type, std::string_view ancestor) const;
	// what the player reads, by the names that the tables have for it
	std::map<std::string, std::string> read_texts() const;
	// a part of a texture, which the tables have a name for; none if it doesn't exist
	std::optional<formats::PixelImage> load_sprite(std::string_view name, uint32_t region = 0) const;
	struct Sound
	{
		std::string name;
		// of its file, without a directory
		std::string file_name;
		// usually up to 1
		float volume;
	};
	// everything that can be heard, except for music
	std::vector<Sound> read_sounds() const;
	// a WAV or MP3 file; none if there is no such file
	std::optional<std::vector<std::byte>> load_sound(std::string_view file_name) const;
	// The first sound of a look in one of its states, by its name. None if it is silent.
	std::optional<std::string> find_state_sound(std::string_view look, std::string_view state) const;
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

	std::filesystem::path directory;
	bool is_third_game;
	formats::ZipArchive tables;
	formats::ZipArchive graphics;
	formats::ZipArchive textures;
	formats::ZipArchive sounds;
	std::unordered_map<std::string, std::string> sound_paths;
	// from the lower case names of models and animations without their directories
	std::unordered_map<std::string, std::string> graphics_paths;
	// what the tables call a UnitModel, CompositeModel and so on, by its lower case name
	std::unordered_map<std::string, formats::DdfObject> looks;
	// the UnitTypes, by their lower case names
	std::map<std::string, formats::DdfObject> types;
	// all others, by type and name
	std::map<std::pair<std::string, std::string>, formats::DdfObject> other_objects;
	struct Sprite
	{
		std::string file_name;
		uint32_t x;
		uint32_t y;
		uint32_t width;
		uint32_t height;
	};
	std::map<std::string, Sprite> sprites;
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

	struct FoundLook
	{
		// the one with the model
		const formats::DdfObject* look;
		float scale;
		bool is_wall;
	};
	std::optional<FoundLook> find_look(std::string_view type) const;
	void read_sprites();
	// visits a type and what it is based on, until the function returns something else than nullptr
	const formats::DdfValue* find_inherited(std::string_view type, const std::function<const formats::DdfValue*(const formats::DdfObject&)>& find) const;
	// The look with this name that has a model of its own: itself, or else the first of its parts. Nullptr if there is none.
	const formats::DdfObject* find_look_with_model(std::string_view name, int depth = 0) const;
	// none if it doesn't say so
	std::optional<float> find_scale(const formats::DdfObject& look) const;
	void add_object(formats::DdfObject object);
	// how much larger the units of Empire Earth III are than their models, by their lower case names
	std::map<std::string, float> unit_scales;
	void add_entries(const formats::DdfObject& look);
	// where the model of a look can be, by region
	std::vector<std::string> find_model_files(const formats::DdfObject& look) const;
	Model load(const formats::DdfObject& look, std::string_view file_name, std::optional<std::span<const std::string_view>> wanted_states) const;
	Model load_farm(const formats::DdfObject& plot) const;
	// nullptr if neither the look nor what it is based on has it
	const formats::DdfValue* find_value(const formats::DdfObject& look, std::string_view name) const;
	std::vector<std::byte> read_graphics(std::string_view file_name) const;
	Image load_image(std::string_view file_name) const;
};
} // namespace app
