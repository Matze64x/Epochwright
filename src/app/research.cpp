#include "app/research.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "app/civilizations.hpp"

namespace app
{
namespace
{
using formats::EffectAttribute;

std::optional<sim::Work> find_work(EffectAttribute attribute)
{
	switch (attribute)
	{
	case EffectAttribute::WoodTime: return sim::Work::Woodcutting;
	case EffectAttribute::StoneTime: return sim::Work::StoneMining;
	case EffectAttribute::GoldTime: return sim::Work::GoldMining;
	case EffectAttribute::IronTime: return sim::Work::IronMining;
	// foraging always changes together with it
	case EffectAttribute::HuntingTime: return sim::Work::Hunting;
	case EffectAttribute::FarmingTime: return sim::Work::Farming;
	default: return std::nullopt;
	}
}

uint32_t to_percentage(float part)
{
	return uint32_t(std::max(std::lround(part * 100.0f), 0l));
}

sim::Fixed to_fixed(float value)
{
	return sim::Fixed::from_raw(std::llround(double(value) * double(int64_t(1) << sim::Fixed::fraction_bits)));
}

// returns whether it makes a difference for this type
bool add_change(sim::Research::Change& change, const formats::EffectEntry::Change& effect, uint32_t index, const sim::EntityType& type, const AuraMaker& make_auras)
{
	switch (effect.attribute)
	{
	case EffectAttribute::Attack: change.damage += uint32_t(std::max(std::lround(effect.amount), 0l)); return type.damage > 0;
	case EffectAttribute::Range: change.attack_range += to_fixed(effect.amount); return type.damage > 0 || type.converts;
	case EffectAttribute::Sight: change.sight_range += to_fixed(effect.amount); return true;
	case EffectAttribute::HitPoints: change.hit_points += to_percentage(effect.part); return type.hit_points > 0;
	case EffectAttribute::Speed: change.speed += to_fixed(effect.amount) * sim::Fixed::from_ratio(1, sim::ticks_per_second); return type.speed > sim::Fixed();
	case EffectAttribute::ConvertsPriests: change.converts_priests = true; return type.converts;
	case EffectAttribute::ConvertsBuildings: change.converts_buildings = true; return type.converts;
	case EffectAttribute::RechargeRate: change.recharge_rate += 20; return type.converts;
	case EffectAttribute::AreaEffect:
	{
		std::vector<sim::Aura> auras = make_auras(effect.area_effect, index);
		if (auras.empty()) return false;
		change.auras = std::move(auras);
		return true;
	}
	default: return false;
	}
}
} // namespace

std::optional<sim::Research> make_research(const GameData& data, const sim::Rules& rules, const formats::EventEntry& event, const AuraMaker& make_auras)
{
	sim::Research research;
	bool has_effect = false;
	for (const uint32_t number : event.effects)
	{
		const auto effect = std::ranges::find(data.effects, number, &formats::EffectEntry::number);
		if (effect == data.effects.end() || !effect->change) continue;
		const formats::EffectEntry::Change& change = *effect->change;
		if (const std::optional<sim::Work> work = find_work(change.attribute))
		{
			research.gathering_time_reduction[std::size_t(*work)] += to_percentage(-change.part);
			has_effect = true;
			continue;
		}
		if (change.attribute == EffectAttribute::Population)
		{
			research.population += uint32_t(std::max(std::lround(change.amount), 0l));
			has_effect = true;
			continue;
		}
		std::vector<uint32_t> types;
		if (change.unit_set) types = find_types_in_set(data, *change.unit_set);
		else
		{
			const auto object = std::ranges::find(data.objects, effect->object_id, &formats::ObjectEntry::id);
			if (object != data.objects.end()) types.push_back(uint32_t(object - data.objects.begin()));
		}
		for (const uint32_t type : types)
		{
			sim::Research::Change result = research.types.contains(type) ? research.types.at(type) : sim::Research::Change();
			if (!add_change(result, change, type, rules.types[type], make_auras)) continue;
			research.types[type] = std::move(result);
			if (std::ranges::contains(rules.techs, std::optional(type), &sim::Tech::type)) has_effect = true;
		}
	}
	return has_effect ? std::optional(std::move(research)) : std::nullopt;
}
} // namespace app
