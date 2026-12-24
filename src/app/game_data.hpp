#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "formats/area_effect_table.hpp"
#include "formats/calamity_table.hpp"
#include "formats/button_table.hpp"
#include "formats/civilization_tables.hpp"
#include "formats/color_table.hpp"
#include "formats/damage_tables.hpp"
#include "formats/effect_tables.hpp"
#include "formats/game_version.hpp"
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
class SecondGameModels;

// the game's archive and those of its tables that the whole program uses
struct GameData
{
	// The directory that the game is installed in, and for the expansion that as well. Throws a std::runtime_error if something is
	// missing.
	GameData(const std::filesystem::path& game_directory, const std::optional<std::filesystem::path>& expansion_directory);

	// for Empire Earth II, whose tables are filled in by load_second_game()
	explicit GameData(std::shared_ptr<const SecondGameModels> second_game) : version(formats::GameVersion::Second), second_game(std::move(second_game)) {}

	std::filesystem::path game_directory;
	std::optional<std::filesystem::path> expansion_directory;
	formats::GameVersion version;
	// where the models and pictures come from then, instead of the archive
	std::shared_ptr<const SecondGameModels> second_game;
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
	std::vector<formats::CalamityEntry> calamities;
	std::vector<formats::EventEntry> events;
	std::vector<formats::EffectEntry> effects;
	std::vector<formats::UnitSetEntry> unit_sets;
	std::vector<formats::BonusGroupEntry> bonus_groups;
	std::vector<formats::PremadeCivilizationEntry> premade_civilizations;
	// only in the expansion
	std::vector<formats::PowerEntry> powers;
	// only in the second game: names and pictures of what its leaders and spies can do, for sim::Rules::powers
	std::vector<formats::TechEntry> unit_powers;
	// What is different about an object from an epoch on, if anything. The rest is as in the object table.
	struct EpochChanges
	{
		// as ObjectEntry has them
		std::optional<uint32_t> graphics_index;
		// ButtonEntry::id
		std::optional<uint32_t> button_id;
		std::array<std::optional<uint32_t>, 2> order_sounds;
		std::array<std::optional<uint32_t>, 2> selection_sounds;
		std::optional<uint32_t> death_sound;
	};
	// by epoch and ObjectEntry::id
	std::vector<std::map<uint32_t, EpochChanges>> epoch_changes;
	std::map<uint32_t, std::string> strings;

	std::vector<std::byte> read_file(std::string_view name) const;
	// the text for the player, or the other one if there is none
	std::string get_text(uint32_t string_id, std::string_view fallback) const;
	std::string get_name(const formats::ObjectEntry& object) const { return get_text(object.name_string_id, object.name); }
	std::string get_epoch_name(uint32_t epoch) const;
	// null if it is as in the object table
	const EpochChanges* find_changes(const formats::ObjectEntry& object, uint32_t epoch) const;

private:
	void read_epoch_changes();
};
} // namespace app
