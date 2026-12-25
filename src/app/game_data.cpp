#include "app/game_data.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <span>
#include <ranges>
#include <stdexcept>

#include "app/second_game.hpp"
#include "formats/string_table.hpp"

namespace app
{
namespace
{
constexpr uint32_t first_epoch_string_id = 30145;

std::map<uint32_t, std::string> load_strings(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file) throw std::runtime_error("Failed to open " + path.string());
	const std::vector<char> data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	return formats::read_string_table(std::as_bytes(std::span(data)));
}
} // namespace

GameData::GameData(std::shared_ptr<const SecondGameModels> game) : version(game->is_third() ? formats::GameVersion::Third : formats::GameVersion::Second), second_game(std::move(game))
{}

GameData::GameData(const std::filesystem::path& game_directory, const std::optional<std::filesystem::path>& expansion_directory) : game_directory(game_directory), expansion_directory(expansion_directory), version(expansion_directory ? formats::GameVersion::Expansion : formats::GameVersion::Original), archive(game_directory / "Data" / "data.ssa")
{
	if (expansion_directory) archive.add(*expansion_directory / "Data" / "data.ssa");
	objects = formats::read_object_table(read_file("db/dbobjects.dat"), version);
	graphics = formats::read_graphics_table(read_file("db/dbgraphics.dat"));
	epochs = formats::read_tech_tree(read_file("db/dbtechtree.dat"), version);
	families = formats::read_family_table(read_file("db/dbfamily.dat"));
	weapon_types = formats::read_weapon_type_table(read_file("db/dbweapontohit.dat"));
	terrains = formats::read_terrain_table(read_file("db/dbterrain.dat"));
	buttons = formats::read_button_table(read_file("db/dbbuttons.dat"));
	colors = formats::read_color_table(read_file("db/dbcolortable.dat"));
	sounds = formats::read_sound_table(read_file("db/dbsounds.dat"));
	upgrades = formats::read_upgrade_table(read_file("db/dbupgrade.dat"));
	music = formats::read_music_table(read_file("db/dbmusic.dat"));
	area_effects = formats::read_area_effect_table(read_file("db/dbareaeffect.dat"));
	calamities = formats::read_calamity_table(read_file("db/dbcalamity.dat"));
	events = formats::read_event_table(read_file("db/dbevents.dat"));
	effects = formats::read_effect_table(read_file("db/dbeffects.dat"), version);
	unit_sets = formats::read_unit_set_table(read_file("db/dbunitset.dat"));
	bonus_groups = formats::read_bonus_table(read_file("db/dbcivilization.dat"), version);
	premade_civilizations = formats::read_premade_civilization_table(read_file("db/dbpremadecivs.dat"));
	if (version == formats::GameVersion::Expansion) powers = formats::read_power_table(read_file("db/dbcivpowers.dat"));
	read_epoch_changes();
	strings = load_strings(game_directory / "Language.dll");
	if (!expansion_directory) return;
	for (auto& [id, text] : load_strings(*expansion_directory / "Language.dll")) strings.insert_or_assign(id, std::move(text));
}

std::vector<std::byte> GameData::read_file(std::string_view name) const
{
	const formats::SsaArchive::Entry* const entry = archive.find(name);
	if (!entry) throw std::runtime_error(std::format("The game's archive has no {}", name));
	return archive.read(*entry);
}

void GameData::read_epoch_changes()
{
	constexpr std::array<std::string_view, 15> event_names{"Epoch Paleo", "Epoch Stone", "Epoch Copper", "Epoch Bronze", "Epoch Dark", "Epoch Middle Ages", "Epoch Renaissance", "Epoch Imperial", "Epoch Industrial", "Epoch Atomic - WW1", "Epoch Atomic - WW2", "Epoch Atomic - Modern", "Epoch Digital", "Epoch Nano", "Epoch Space"};
	std::map<uint32_t, EpochChanges> changes;
	for (const std::string_view name : event_names | std::views::take(epochs.size()))
	{
		const auto event = std::ranges::find(events, name, &formats::EventEntry::name);
		if (event != events.end())
		{
			for (const uint32_t number : event->effects)
			{
				const auto effect = std::ranges::find(effects, number, &formats::EffectEntry::number);
				if (effect == effects.end() || effect->kind == formats::EffectKind::Replacement) continue;
				EpochChanges& object = changes[effect->object_id];
				switch (effect->kind)
				{
				case formats::EffectKind::Button: object.button_id = effect->value; break;
				case formats::EffectKind::Look: object.graphics_index = effect->value; break;
				case formats::EffectKind::FirstOrderSound: object.order_sounds[0] = effect->value; break;
				case formats::EffectKind::SecondOrderSound: object.order_sounds[1] = effect->value; break;
				case formats::EffectKind::FirstSelectionSound: object.selection_sounds[0] = effect->value; break;
				case formats::EffectKind::SecondSelectionSound: object.selection_sounds[1] = effect->value; break;
				case formats::EffectKind::DeathSound: object.death_sound = effect->value; break;
				case formats::EffectKind::Replacement: break;
				}
			}
		}
		epoch_changes.push_back(changes);
	}
}

const GameData::EpochChanges* GameData::find_changes(const formats::ObjectEntry& object, uint32_t epoch) const
{
	if (epoch_changes.empty()) return nullptr;
	const std::map<uint32_t, EpochChanges>& changes = epoch_changes[std::min<std::size_t>(epoch, epoch_changes.size() - 1)];
	const auto change = changes.find(object.id);
	return change == changes.end() ? nullptr : &change->second;
}

std::string GameData::get_text(uint32_t string_id, std::string_view fallback) const
{
	// 0 is for what the game has no text for; its table has something else there
	const auto string = string_id == 0 ? strings.end() : strings.find(string_id);
	return string == strings.end() ? std::string(fallback) : string->second;
}

std::string GameData::get_epoch_name(uint32_t epoch) const
{
	return get_text(first_epoch_string_id + epoch, std::format("Epoch {}", epoch + 1));
}
} // namespace app
