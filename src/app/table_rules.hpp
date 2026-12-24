#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/second_game.hpp"
#include "app/second_rules.hpp"

namespace app
{
// numbers and lists of the tables of Empire Earth II and III
sim::Fixed to_fixed(float value);
uint32_t to_ticks(double seconds);
float parse_number(std::string_view text);
uint32_t parse_count(std::string_view text);
float get_number(const formats::DdfValue* value, float fallback = 0.0f);
// names without underscores, as the tables aren't sure about them
std::string simplify(std::string_view name);
// "[a b]"
std::vector<std::string> split_list(std::string_view text);

// What the rules of Empire Earth II and III have in common: they fill in the tables of the first game, with its entries for the menus.
class TableRules
{
protected:
	explicit TableRules(std::shared_ptr<const SecondGameModels> game);

	const SecondGameModels& tables;
	GameData data;
	sim::Rules rules;
	std::map<std::string, std::string> texts;
	// what the techs of the rules refer to, as the epoch and the position in it; the epoch itself without a position
	std::vector<std::pair<uint32_t, std::optional<std::size_t>>> entries;
	std::map<uint32_t, uint32_t> predecessors;
	std::vector<GameRules::Crown> crowns;
	std::vector<GameCivilization> civilizations;

	// none if the tables don't know it
	std::string get_text(std::string_view name) const;
	uint32_t add_string(std::string text);
	void set_epoch_name(uint32_t epoch, std::string name);
	uint32_t add_button(const std::string& icon);
	void read_colors();
	void read_sounds();
	std::optional<uint32_t> find_sound(std::string_view name) const;
	// it only makes a difference for how a shot looks
	static formats::WeaponType find_weapon(std::string_view missile);
	void add_tech(sim::Tech tech, formats::TechEntry entry, uint32_t epoch);
	formats::TechEntry& entry_of(const sim::Tech& tech);
	std::unique_ptr<const SecondGame> finish();

private:
	uint32_t next_string_id;
	// by their lower case names
	std::map<std::string, uint32_t> sound_numbers;
};
} // namespace app
