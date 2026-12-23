#include "app/unit_stats.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <span>
#include <string_view>
#include <utility>

namespace app
{
const std::array<const char*, sim::stat_count> stat_names{"Attack", "Health", "Speed", "Range", "Shock armor", "Arrow armor", "Pierce armor", "Gun armor", "Laser armor", "Missile armor", "Training speed"};

namespace
{
// how much more damage than usual makes somebody strong against somebody else, in percent
constexpr uint64_t strong_percentage = 150;
constexpr std::size_t max_matchup_count = 4;

// the families of the game's table in the words of a player
constexpr std::array<std::pair<std::string_view, std::string_view>, 51> family_names{{
	{"Tank", "tanks"}, {"Tank - Strong", "heavy tanks"}, {"Building", "buildings"}, {"Anti Tank", "anti-tank guns"}, {"Aircraft", "fighters"}, {"Priest", "priests"},
	{"Submarine", "submarines"}, {"Hero", "heroes"}, {"Ship", "frigates and small ships"}, {"Spear Thrower", "spear throwers"}, {"Machines", "cannons"}, {"Human Musket", "gun infantry"},
	{"Human Sword", "sword infantry"}, {"Mounted Archer", "mounted spear throwers"}, {"Lancer", "sword cavalry"}, {"Helicopter", "helicopters"}, {"Animal", "animals"}, {"Fish", "fish"},
	{"Curiassier", "gun cavalry"}, {"Bomber", "bombers"}, {"Battleship", "battleships"}, {"Mines", "mines"}, {"Human", "other infantry"}, {"Aircraft Carrier Fighter", "carrier fighters"},
	{"Mech - Minotaur", "Minotaurs"}, {"Mech - Medium", "Furies"}, {"Mech - Zeus", "Zeus mechs"}, {"Mech - Cyclops", "Pandoras and Tempests"}, {"Mech - Apollo", "Ares mechs"}, {"Mech - Underwater", "Hyperions"},
	{"Human Archer", "archers"}, {"Ram", "rams"}, {"Siege", "siege weapons"}, {"Land AA", "anti-air units"}, {"Citizen", "citizens"}, {"Towers", "towers"}, {"Human Machine Gun", "machine guns"},
	{"Medieval Field Weapon", "field weapons"}, {"Human Spear", "spear infantry"}, {"Mounted Spear", "spear cavalry"}, {"Atomic Bomber", "atomic bombers"}, {"Walls", "walls"}, {"Viking", "Vikings"},
	{"AA Building", "anti-air towers"}, {"Ship Galley", "galleys"}, {"War Elephant", "war elephants"}, {"Elephant Archer", "elephant archers"}, {"Aircraft Carrier", "aircraft carriers"},
	{"Elite Guard", "elite guards"}, {"Artillery", "artillery"}, {"Cavalry Archer", "mounted archers"}
}};

float to_float(sim::Fixed value)
{
	return float(double(value.get_raw()) / double(int64_t(1) << sim::Fixed::fraction_bits));
}

float get_value(const sim::EntityType& type, std::size_t stat)
{
	switch (sim::Stat(stat))
	{
	case sim::Stat::Damage: return float(type.damage);
	case sim::Stat::HitPoints: return float(type.hit_points);
	case sim::Stat::Speed: return to_float(type.speed) * float(sim::ticks_per_second);
	case sim::Stat::Range: return type.damage > 0 || type.converts ? to_float(type.attack_range) : 0.0f;
	case sim::Stat::Training: return float(type.training_rate);
	default: return float(type.armor[stat - std::size_t(sim::Stat::Armor)]);
	}
}

std::string format_number(float value)
{
	std::string text = std::format("{:.2f}", value);
	text.erase(text.find_last_not_of('0') + 1);
	if (text.ends_with('.')) text.pop_back();
	return text;
}

// how much damage it does in percent, before the armor; 0 if it can't
uint64_t get_effect(const sim::Rules& rules, const sim::EntityType& attacker, const sim::EntityType& target)
{
	if (attacker.damage == 0 || target.hit_points == 0) return 0;
	uint64_t percentage = 100;
	if (target.family < rules.family_percentages.size() && attacker.attack_class < rules.family_percentages[target.family].size()) percentage = rules.family_percentages[target.family][attacker.attack_class];
	return percentage * rules.weapon_percentages[target.weapon][attacker.weapon] / 100;
}

std::string get_family_name(const GameData& data, uint32_t family)
{
	const std::string& name = data.families[family].name;
	const auto found = std::ranges::find(family_names, std::string_view(name), &std::pair<std::string_view, std::string_view>::first);
	return found == family_names.end() ? name : std::string(found->second);
}
} // namespace

std::string format_stat(const sim::EntityType& type, std::size_t stat)
{
	return format_number(get_value(type, stat));
}

std::string describe_stats(const sim::EntityType& type, const sim::EntityType* old_type)
{
	std::string text;
	const auto add = [&](std::string_view name, float value, float old_value, std::string_view unit)
	{
		if (value == 0.0f && (!old_type || old_value == 0.0f)) return;
		const std::string number = format_number(value);
		const std::string old_number = format_number(old_value);
		text += text.empty() ? "" : "\n";
		text += old_type && old_number != number ? std::format("{}: {}{} -> {}{}", name, old_number, unit, number, unit) : std::format("{}: {}{}", name, number, unit);
	};
	const auto get_old = [&](std::size_t stat) { return old_type ? get_value(*old_type, stat) : 0.0f; };
	const auto get_seconds = [](const sim::EntityType& t) { return t.damage > 0 ? float(t.ticks_between_attacks) / float(sim::ticks_per_second) : 0.0f; };
	// what is most important comes first
	for (const sim::Stat stat : {sim::Stat::HitPoints, sim::Stat::Damage}) add(stat_names[std::size_t(stat)], get_value(type, std::size_t(stat)), get_old(std::size_t(stat)), "");
	add("Attacks every", get_seconds(type), old_type ? get_seconds(*old_type) : 0.0f, " s");
	for (const sim::Stat stat : {sim::Stat::Range, sim::Stat::Speed}) add(stat_names[std::size_t(stat)], get_value(type, std::size_t(stat)), get_old(std::size_t(stat)), "");
	add("Sight", to_float(type.sight_range), old_type ? to_float(old_type->sight_range) : 0.0f, "");
	for (std::size_t stat = std::size_t(sim::Stat::Armor); stat < std::size_t(sim::Stat::Armor) + sim::weapon_count; stat++) add(stat_names[stat], get_value(type, stat), get_old(stat), "");
	return text;
}

Matchups find_matchups(const GameData& data, const GameRules& rules, uint32_t type_index, uint32_t epoch)
{
	const sim::EntityType& type = rules.rules.types[type_index];
	std::map<uint32_t, uint64_t> strong;
	std::map<uint32_t, uint64_t> weak;
	for (const sim::Tech& tech : rules.rules.techs)
	{
		if (!tech.type || tech.first_epoch > epoch || tech.last_epoch < epoch) continue;
		const sim::EntityType& other = rules.rules.types[*tech.type];
		if (other.family >= data.families.size()) continue;
		// they hardly ever meet
		if ((type.medium == sim::Medium::Water) != (other.medium == sim::Medium::Water) && type.medium != sim::Medium::Air && other.medium != sim::Medium::Air) continue;
		if (const uint64_t effect = get_effect(rules.rules, type, other); effect >= strong_percentage) strong[other.family] = std::max(strong[other.family], effect);
		if (const uint64_t effect = get_effect(rules.rules, other, type); effect >= strong_percentage) weak[other.family] = std::max(weak[other.family], effect);
	}
	const auto get_names = [&](const std::map<uint32_t, uint64_t>& families)
	{
		std::vector<std::pair<uint32_t, uint64_t>> sorted(families.begin(), families.end());
		std::ranges::stable_sort(sorted, std::ranges::greater(), &std::pair<uint32_t, uint64_t>::second);
		std::vector<std::string> names;
		for (const auto& [family, effect] : std::span(sorted).first(std::min(sorted.size(), max_matchup_count))) names.push_back(get_family_name(data, family));
		return names;
	};
	return {.strong_against = get_names(strong), .weak_against = get_names(weak)};
}

std::string describe_matchups(const Matchups& matchups)
{
	std::string text;
	const auto add = [&](std::string_view title, const std::vector<std::string>& names)
	{
		if (names.empty()) return;
		text += text.empty() ? "" : "\n";
		text += title;
		for (std::size_t i = 0; i < names.size(); i++) text += std::format("{}{}", i == 0 ? " " : ", ", names[i]);
	};
	add("Strong against", matchups.strong_against);
	add("Weak against", matchups.weak_against);
	return text;
}
} // namespace app
