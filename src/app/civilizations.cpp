#include "app/civilizations.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <ranges>
#include <set>
#include <string_view>

namespace app
{
namespace
{
// by PremadeCivilizationEntry::number, from 1
constexpr std::array<std::string_view, 23> file_names{"babylon", "assyrian empire", "byzantine rome", "carthage", "classical greece", "kingdom of israel", "austria", "england", "franks", "kingdom of italy", "ottoman empire", "spain", "france", "germany", "great britain", "italy", "russia", "united states", "china", "novaya russia", "rebel forces", "japan", "korea"};

struct Period
{
	uint32_t string_id;
	uint32_t first_epoch;
	uint32_t last_epoch;
};
constexpr std::array<Period, 4> periods{{{31816, 0, 4}, {31817, 5, 8}, {31818, 9, 13}, {31819, 12, 13}}};

// the names of the bonuses follow each other in Language.dll
constexpr uint32_t first_bonus_string_id = 29717;
// those of the powers, in that of the expansion
constexpr uint32_t first_power_string_id = 32818;
constexpr uint32_t first_power_description_id = 32950;

// in formats::BonusGroupEntry::bonuses; the others have no meaning, or none here
enum class BonusKind : uint32_t
{
	Attack = 0,
	HitPoints = 1,
	AttackRate = 2,
	Armor = 3,
	Range = 4,
	Speed = 5,
	FlightTime = 6,
	SplashRadius = 7,
	Hunting = 8,
	Woodcutting = 9,
	GoldMining = 10,
	Farming = 11,
	StoneMining = 12,
	IronMining = 13,
	BuildTime = 14,
	ConversionResistance = 15,
	Fishing = 16,
	HighGround = 19,
	Population = 20,
	Costs = 22
};

std::optional<sim::Work> find_work(BonusKind kind)
{
	switch (kind)
	{
	case BonusKind::Hunting: return sim::Work::Hunting;
	case BonusKind::Woodcutting: return sim::Work::Woodcutting;
	case BonusKind::GoldMining: return sim::Work::GoldMining;
	case BonusKind::Farming: return sim::Work::Farming;
	case BonusKind::StoneMining: return sim::Work::StoneMining;
	case BonusKind::IronMining: return sim::Work::IronMining;
	case BonusKind::Fishing: return sim::Work::Fishing;
	default: return std::nullopt;
	}
}

// returns whether it makes a difference for this type
bool add_bonus(sim::Bonus& bonus, BonusKind kind, uint32_t percentage, const sim::EntityType& type)
{
	const auto add_gain = [&](sim::Stat stat) { bonus.gains[std::size_t(stat)] += percentage; };
	switch (kind)
	{
	case BonusKind::Attack: add_gain(sim::Stat::Damage); return type.damage > 0;
	case BonusKind::HitPoints: add_gain(sim::Stat::HitPoints); return type.hit_points > 0;
	case BonusKind::AttackRate: bonus.attack_rate += percentage; return type.damage > 0;
	case BonusKind::Armor:
		for (std::size_t i = 0; i < sim::weapon_count; i++) bonus.gains[std::size_t(sim::Stat::Armor) + i] += percentage;
		return type.hit_points > 0;
	case BonusKind::Range: add_gain(sim::Stat::Range); return type.attack_range > sim::Fixed() && (type.damage > 0 || type.converts);
	case BonusKind::Speed: add_gain(sim::Stat::Speed); return type.speed > sim::Fixed();
	case BonusKind::FlightTime: bonus.ammunition += percentage; return type.ammunition > 0 || type.flight_ticks > 0;
	case BonusKind::SplashRadius: bonus.splash_radius += percentage; return type.damage > 0 && type.splash_radius > sim::Fixed();
	case BonusKind::BuildTime: bonus.time_reduction = std::min(bonus.time_reduction + percentage, 100u); return true;
	case BonusKind::Costs: bonus.cost_reduction = std::min(bonus.cost_reduction + percentage, 100u); return true;
	default: return false;
	}
}

// in formats::BonusGroupEntry::bonuses after the original's; those that aren't here only bring units, or have no effect yet
enum class Power : uint32_t
{
	Slavery = 1,
	Fanaticism = 4,
	Exploration = 6,
	Insurance = 7,
	Metallurgy = 8,
	AdvancedMining = 9,
	Pathfinding = 10,
	Camouflage = 11,
	Bundeswehr = 12,
	Cloaking = 18,
	Adaptation = 19,
	Expansionism = 20,
	Conquistadors = 21,
	JustInTime = 22
};

// returns whether the power has an effect without any units
bool add_power(sim::Civilization& civilization, Power power, const GameData& data, const sim::Rules& rules)
{
	constexpr uint32_t refund = 10;
	// our own choice
	constexpr uint32_t faster_mining = 20;
	// our own choice
	constexpr uint32_t town_sight = 50;
	constexpr uint32_t rider_sight = 100;
	constexpr uint32_t conquistadors_set = 156;
	constexpr uint32_t pathfinding_set = 157;
	constexpr uint32_t camouflage_set = 162;
	constexpr uint32_t first_partisan_epoch = 8;
	constexpr uint32_t last_partisan_epoch = 11;
	constexpr uint32_t iron_per_partisan = 40;
	const auto is_infantry = [&](uint32_t type)
	{
		if (data.objects[type].family_index >= data.families.size() || rules.types[type].damage == 0 || rules.types[type].is_worker) return false;
		const std::string_view family = data.families[data.objects[type].family_index].name;
		return family.starts_with("Human") || family == "Elite Guard";
	};
	const auto change_types = [&](const auto& is_affected, const auto& change)
	{
		for (uint32_t i = 0; i < rules.types.size(); i++)
		{
			if (is_affected(rules.types[i])) change(civilization.types[i]);
		}
	};
	const auto is_center = [](const sim::EntityType& type) { return type.is_building && std::ranges::all_of(type.accepts, std::identity()); };
	switch (power)
	{
	case Power::Slavery: civilization.enslaves_workers = true; return true;
	case Power::Exploration: change_types(is_center, [](sim::Bonus& bonus) { bonus.sight += town_sight; }); return true;
	case Power::Insurance: civilization.refund = refund; return true;
	case Power::Metallurgy: civilization.swaps_gold_and_iron = true; return true;
	// more citizens fit into a mine in the original, but here, they have room for everybody
	case Power::AdvancedMining:
		for (const sim::Work work : {sim::Work::StoneMining, sim::Work::GoldMining, sim::Work::IronMining}) civilization.gathering[std::size_t(work)] += faster_mining;
		return true;
	case Power::Expansionism: change_types(is_center, [](sim::Bonus& bonus) { bonus.time_reduction = 100; }); return true;
	case Power::Fanaticism:
		for (uint32_t i = 0; i < data.objects.size(); i++)
		{
			if (is_infantry(i)) civilization.types[i].skills.ability = sim::Ability::Frenzy;
		}
		return true;
	case Power::Pathfinding:
		for (const uint32_t type : find_types_in_set(data, pathfinding_set)) civilization.types[type].skills.passes_forests = true;
		return true;
	case Power::Camouflage:
		for (const uint32_t type : find_types_in_set(data, camouflage_set)) civilization.types[type].skills.hides_when_idle = true;
		return true;
	case Power::Bundeswehr:
	{
		const auto partisan = std::ranges::find(data.objects, "Inf09 - Partisan", &formats::ObjectEntry::name);
		if (partisan == data.objects.end()) return false;
		const sim::Skills skills{.ability = sim::Ability::Draft, .ability_type = uint32_t(partisan - data.objects.begin()), .ability_costs = {0, 0, 0, 0, iron_per_partisan}, .first_ability_epoch = first_partisan_epoch, .last_ability_epoch = last_partisan_epoch};
		change_types([](const sim::EntityType& type) { return type.is_worker && type.medium == sim::Medium::Land; }, [&](sim::Bonus& bonus) { bonus.skills = skills; });
		return true;
	}
	case Power::Cloaking: change_types(is_center, [](sim::Bonus& bonus) { bonus.skills.ability = sim::Ability::Cloak; }); return true;
	case Power::Adaptation: change_types([](const sim::EntityType& type) { return type.converts && type.speed > sim::Fixed(); }, [](sim::Bonus& bonus) { bonus.skills.takes_towns = true; }); return true;
	case Power::JustInTime:
		for (const sim::Tech& tech : rules.techs)
		{
			if (!tech.type || rules.types[*tech.type].is_building) continue;
			for (const uint32_t producer : tech.producers) civilization.types[producer].skills.ability = sim::Ability::Hurry;
		}
		return true;
	case Power::Conquistadors:
		for (const uint32_t type : find_types_in_set(data, conquistadors_set)) civilization.types[type].sight += rider_sight;
		return true;
	}
	return false;
}

GameCivilization make_civilization(const GameData& data, const sim::Rules& rules, const formats::CivilizationFile& file)
{
	GameCivilization civilization{.name = file.name, .period = {}, .first_epoch = 0, .last_epoch = 0, .bonuses = {}, .descriptions = {}};
	for (const formats::CivilizationBonus& entry : file.bonuses)
	{
		if (entry.bonus < formats::original_bonus_count) continue;
		const uint32_t power = entry.bonus - uint32_t(formats::original_bonus_count);
		// most only have effects that don't exist yet
		if (!add_power(civilization.bonuses, Power(power), data, rules) && std::ranges::none_of(rules.techs, [&](const sim::Tech& tech) { return tech.power == power; })) continue;
		civilization.bonuses.power = power;
		civilization.descriptions.push_back(std::format("{}: {}", data.get_text(first_power_string_id + power, "Power"), data.get_text(first_power_description_id + power, "")));
	}
	for (uint32_t group_index = 0; group_index < data.bonus_groups.size(); group_index++)
	{
		const formats::BonusGroupEntry& group = data.bonus_groups[group_index];
		std::vector<uint32_t> types;
		std::string description;
		for (const formats::CivilizationBonus& entry : file.bonuses)
		{
			const formats::BonusGroupEntry::Bonus& bonus = group.bonuses[entry.bonus];
			if (entry.group != group_index || !(bonus.amount > 0.0f && bonus.amount <= 1.0f)) continue;
			const BonusKind kind = BonusKind(entry.bonus);
			const uint32_t percentage = uint32_t(std::lround(bonus.amount * 100.0f));
			bool has_effect = true;
			if (const std::optional<sim::Work> work = find_work(kind)) civilization.bonuses.gathering[std::size_t(*work)] += percentage;
			else if (kind == BonusKind::ConversionResistance) civilization.bonuses.conversion_resistance += percentage;
			else if (kind == BonusKind::HighGround) civilization.bonuses.high_ground += percentage;
			else if (kind == BonusKind::Population) civilization.bonuses.population += percentage;
			else
			{
				if (types.empty()) types = find_types_in_set(data, group.unit_set);
				has_effect = false;
				for (const uint32_t type : types)
				{
					const bool is_better = add_bonus(civilization.bonuses.types[type], kind, percentage, rules.types[type]);
					if (is_better && std::ranges::contains(rules.techs, std::optional(type), &sim::Tech::type)) has_effect = true;
				}
			}
			if (!has_effect) continue;
			description += std::format("{}{} {}%", description.empty() ? "" : ", ", data.get_text(first_bonus_string_id + entry.bonus, "?"), percentage);
		}
		if (description.empty()) continue;
		// such as "Civ - Economy"
		constexpr std::string_view prefix = "Civ - ";
		std::string name = data.get_text(group.name_string_id, "?");
		if (name.starts_with(prefix)) name.erase(0, prefix.size());
		civilization.descriptions.push_back(std::format("{}: {}", name, description));
	}
	return civilization;
}
} // namespace

std::vector<uint32_t> find_types_in_set(const GameData& data, uint32_t set_number)
{
	std::vector<uint32_t> types;
	std::set<uint32_t> visited;
	while (set_number != 0 && visited.insert(set_number).second)
	{
		const auto set = std::ranges::find(data.unit_sets, set_number, &formats::UnitSetEntry::number);
		if (set == data.unit_sets.end()) break;
		for (uint32_t i = 0; i < data.objects.size(); i++)
		{
			const formats::ObjectEntry& object = data.objects[i];
			if (object.name.empty()) continue;
			if (std::ranges::contains(set->families, object.family_index) || std::ranges::contains(set->object_ids, object.id)) types.push_back(i);
		}
		set_number = set->next;
	}
	return types;
}

std::vector<GameCivilization> make_civilizations(const GameData& data, const sim::Rules& rules)
{
	std::vector<GameCivilization> civilizations;
	for (const formats::PremadeCivilizationEntry& entry : data.premade_civilizations)
	{
		if (entry.number == 0 || entry.number > file_names.size()) continue;
		const std::string path = std::format("civilizations/{}.civ", file_names[entry.number - 1]);
		if (!data.archive.find(path)) continue;
		GameCivilization civilization = make_civilization(data, rules, formats::read_civilization(data.read_file(path)));
		civilization.name = data.get_text(entry.name_string_id, civilization.name);
		civilization.period = data.get_text(entry.period_string_id, "");
		const auto period = std::ranges::find(periods, entry.period_string_id, &Period::string_id);
		civilization.first_epoch = period == periods.end() ? 0 : period->first_epoch;
		civilization.last_epoch = period == periods.end() ? uint32_t(data.epochs.size()) : period->last_epoch;
		civilizations.push_back(std::move(civilization));
	}
	return civilizations;
}

std::vector<uint32_t> choose_civilizations(const std::vector<GameCivilization>& civilizations, std::span<const std::optional<uint32_t>> wishes, uint32_t epoch, uint32_t seed)
{
	std::vector<uint32_t> chosen;
	if (civilizations.empty()) return chosen;
	// also those that come later
	std::vector<uint32_t> taken;
	for (const std::optional<uint32_t>& wish : wishes)
	{
		if (wish) taken.push_back(*wish);
	}
	uint32_t state = seed;
	// the same on every machine
	const auto get_random = [&](std::size_t count)
	{
		state = state * 1664525 + 1013904223;
		return std::size_t(state >> 16) % count;
	};
	const auto is_suitable = [&](uint32_t i) { return civilizations[i].first_epoch <= epoch && epoch <= civilizations[i].last_epoch; };
	for (const std::optional<uint32_t>& wish : wishes)
	{
		if (wish)
		{
			chosen.push_back(*wish);
			continue;
		}
		std::vector<uint32_t> candidates;
		for (const bool has_to_suit : {true, false})
		{
			for (uint32_t i = 0; i < civilizations.size() && (has_to_suit || candidates.empty()); i++)
			{
				if (!std::ranges::contains(taken, i) && (!has_to_suit || is_suitable(i))) candidates.push_back(i);
			}
		}
		if (candidates.empty()) candidates.push_back(uint32_t(get_random(civilizations.size())));
		chosen.push_back(candidates[get_random(candidates.size())]);
		taken.push_back(chosen.back());
	}
	return chosen;
}
} // namespace app
