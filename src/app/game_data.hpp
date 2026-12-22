#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "formats/area_effect_table.hpp"
#include "formats/button_table.hpp"
#include "formats/color_table.hpp"
#include "formats/damage_tables.hpp"
#include "formats/graphics_table.hpp"
#include "formats/music.hpp"
#include "formats/object_table.hpp"
#include "formats/sound_table.hpp"
#include "formats/ssa.hpp"
#include "formats/tech_tree.hpp"
#include "formats/terrain_table.hpp"
#include "formats/upgrade_table.hpp"

namespace app
{
// the game's archive and those of its tables that the whole program uses
struct GameData
{
	// the directory that the game is installed in; throws a std::runtime_error if something is missing
	explicit GameData(const std::filesystem::path& game_directory);

	std::filesystem::path game_directory;
	formats::SsaArchive archive;
	std::vector<formats::ObjectEntry> objects;
	std::vector<formats::GraphicsEntry> graphics;
	std::vector<formats::TechEpoch> epochs;
	std::vector<formats::FamilyEntry> families;
	std::vector<formats::WeaponTypeEntry> weapon_types;
	std::vector<formats::TerrainEntry> terrains;
	std::vector<formats::ButtonEntry> buttons;
	std::vector<formats::ColorEntry> colors;
	std::vector<formats::SoundEntry> sounds;
	std::vector<formats::UpgradeEntry> upgrades;
	std::vector<formats::MusicEntry> music;
	std::vector<formats::AreaEffectEntry> area_effects;
	std::map<uint32_t, std::string> strings;

	std::vector<std::byte> read_file(std::string_view name) const;
	// the text for the player, or the other one if there is none
	std::string get_text(uint32_t string_id, std::string_view fallback) const;
	std::string get_name(const formats::ObjectEntry& object) const { return get_text(object.name_string_id, object.name); }
	std::string get_epoch_name(uint32_t epoch) const;
};
} // namespace app
