#include "app/table_rules.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <ranges>
#include <stdexcept>

#include "formats/archive_helpers.hpp"

namespace app
{
namespace
{
using Row = std::vector<std::string>;

constexpr std::string_view color_table = "db/UI/dbcolor.csv";
constexpr std::string_view player_color_prefix = "playerColor_";
// far from those that the program knows from the first game
constexpr uint32_t first_sound = 10000;
// far from those that our menus ask the first game for
constexpr uint32_t first_string_id = 1000000;
// see GameData::get_epoch_name()
constexpr uint32_t first_epoch_string_id = 30145;
} // namespace

sim::Fixed to_fixed(float value)
{
	return sim::Fixed::from_raw(std::llround(double(value) * double(int64_t(1) << sim::Fixed::fraction_bits)));
}

uint32_t to_ticks(double seconds)
{
	return uint32_t(std::lround(seconds * double(sim::ticks_per_second)));
}

float parse_number(std::string_view text)
{
	float value = 0.0f;
	std::from_chars(text.data(), text.data() + text.size(), value);
	return value;
}

uint32_t parse_count(std::string_view text)
{
	return uint32_t(std::max(std::lround(parse_number(text)), 0l));
}

float get_number(const formats::DdfValue* value, float fallback)
{
	return value && value->kind == formats::DdfValue::Kind::Text ? parse_number(value->text) : fallback;
}

std::string simplify(std::string_view name)
{
	std::string simple = formats::normalize_entry_name(name);
	std::erase(simple, '_');
	return simple;
}

std::vector<std::string> split_list(std::string_view text)
{
	std::vector<std::string> words;
	for (const auto range : text | std::views::split(' '))
	{
		std::string word(range.begin(), range.end());
		std::erase_if(word, [](char c) { return c == '[' || c == ']' || c == '"'; });
		if (!word.empty()) words.push_back(std::move(word));
	}
	return words;
}

TableRules::TableRules(std::shared_ptr<const SecondGameModels> game) : tables(*game), data(std::move(game)), texts(tables.read_texts()), next_string_id(first_string_id)
{
	data.game_directory = tables.get_directory();
}

void TableRules::set_epoch_name(uint32_t epoch, std::string name)
{
	data.strings.emplace(first_epoch_string_id + epoch, std::move(name));
}

std::string TableRules::get_text(std::string_view name) const
{
	const auto text = texts.find(formats::normalize_entry_name(name));
	if (text == texts.end()) return {};
	// some have colors in them
	std::string plain;
	bool is_tag = false;
	for (const char c : text->second)
	{
		if (c == '<') is_tag = true;
		if (!is_tag) plain += c;
		if (c == '>') is_tag = false;
	}
	return plain;
}

uint32_t TableRules::add_string(std::string text)
{
	data.strings.emplace(next_string_id, std::move(text));
	return next_string_id++;
}

uint32_t TableRules::add_button(const std::string& icon)
{
	const uint32_t id = uint32_t(data.buttons.size()) + 1;
	data.buttons.push_back({.name = icon, .texture_path = icon, .id = id, .position = std::nullopt});
	return id;
}

void TableRules::read_colors()
{
	for (const Row& row : tables.read_rows(color_table))
	{
		if (!row[0].starts_with(player_color_prefix) || row.size() < 2) continue;
		formats::ColorEntry color{.name = row[0].substr(player_color_prefix.size()), .id = uint32_t(data.colors.size()), .color = {}};
		const std::vector<std::string> values = split_list(row[1]);
		for (std::size_t i = 0; i < std::min(values.size(), color.color.size()); i++) color.color[i] = parse_number(values[i]) / 255.0f;
		data.colors.push_back(std::move(color));
	}
	if (data.colors.empty()) throw std::runtime_error("The game has no colors for players");
	// as many as the first game has; the menu offers them
	constexpr std::size_t color_count = 16;
	for (std::size_t i = 0; data.colors.size() < color_count; i++) data.colors.push_back(data.colors[i]);
}

void TableRules::read_sounds()
{
	for (const SecondGameModels::Sound& sound : tables.read_sounds())
	{
		// the first game has them from 0 to 100, of which the loudest ones use half
		constexpr float full_volume = 50.0f;
		const uint32_t number = first_sound + uint32_t(data.sounds.size());
		sound_numbers.emplace(formats::normalize_entry_name(sound.name), number);
		data.sounds.push_back({.name = sound.name, .path = sound.file_name, .number = number, .is_repeated = false, .volume = uint32_t(std::lround(std::clamp(sound.volume, 0.0f, 2.0f) * full_volume))});
	}
}

std::optional<uint32_t> TableRules::find_sound(std::string_view name) const
{
	const std::string key = formats::normalize_entry_name(name);
	for (const std::string& variant : {key, key + "_01", key + "1", key + "_we"})
	{
		if (const auto sound = sound_numbers.find(variant); sound != sound_numbers.end()) return sound->second;
	}
	return std::nullopt;
}

formats::WeaponType TableRules::find_weapon(std::string_view missile)
{
	using enum formats::WeaponType;
	// parts of the names of what isn't shot with a gun
	constexpr std::array<std::pair<std::string_view, formats::WeaponType>, 11> kinds{{
		{"arrow", Arrow}, {"spear", Arrow}, {"ballista", Arrow}, {"stone", Pierce}, {"rockammo", Pierce}, {"boulder", Pierce},
		// before other rocks
		{"rocket", Missile}, {"projectilerock", Pierce}, {"missile", Missile}, {"icbm", Missile}, {"torpedo", Missile}
	}};
	const std::string name = simplify(missile);
	const auto kind = std::ranges::find_if(kinds, [&](const auto& other) { return name.contains(other.first); });
	return kind == kinds.end() ? Gun : kind->second;
}

void TableRules::add_tech(sim::Tech tech, formats::TechEntry entry, uint32_t epoch)
{
	std::vector<formats::TechEntry>& others = data.epochs[epoch].techs;
	entry.id = uint32_t(rules.techs.size()) + 1;
	entry.first_epoch = tech.first_epoch;
	entry.last_epoch = tech.last_epoch;
	entries.emplace_back(epoch, others.size());
	others.push_back(std::move(entry));
	rules.techs.push_back(std::move(tech));
}

formats::TechEntry& TableRules::entry_of(const sim::Tech& tech)
{
	const auto& [epoch, index] = entries[std::size_t(&tech - rules.techs.data())];
	return data.epochs[epoch].techs[*index];
}

std::unique_ptr<const SecondGame> TableRules::finish()
{
	std::vector<const formats::TechEntry*> techs;
	for (const auto& [epoch, index] : entries) techs.push_back(index ? &data.epochs[epoch].techs[*index] : &data.epochs[epoch].advance);
	// their addresses stay the same
	GameRules game_rules(std::move(rules), std::move(techs), std::move(predecessors), std::move(civilizations));
	for (const formats::TechEntry& power : data.unit_powers) game_rules.powers.push_back(&power);
	game_rules.crowns = std::move(crowns);
	return std::make_unique<const SecondGame>(std::move(data), std::move(game_rules));
}
} // namespace app
