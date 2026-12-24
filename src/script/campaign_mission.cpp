#include "script/campaign_mission.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <unordered_map>

#include "sim/hash.hpp"

namespace script
{
namespace
{
using sim::EntityId;
using sim::Fixed;
using sim::PlayerId;
using sim::Resource;
using sim::Vec2;
using Kind = MissionEvent::Kind;
using State = MissionObjective::State;

constexpr float seconds_per_tick = 1.0f / float(sim::ticks_per_second);
// more would only happen by mistake
constexpr std::size_t max_event_count = 100'000;
constexpr std::size_t max_list_size = 1000;
// in the order in which the missions count them, after all of them together
constexpr std::array natural_resources{Resource::Food, Resource::Wood, Resource::Stone, Resource::Gold, Resource::Tin, Resource::Iron, Resource::Saltpeter, Resource::Oil, Resource::Uranium};

enum class PlayerMode : int32_t
{
	Anybody,
	Self,
	Allies,
	SelfAndAllies,
	Enemies,
	NonSelf,
	World,
	NotTheWorld
};

enum class DiplomaticState : int32_t
{
	Hostile,
	Neutral,
	Allied
};

float to_float(Fixed value)
{
	return float(value.get_raw()) / float(1 << Fixed::fraction_bits);
}

// far places are as good as any others outside of the map
Fixed to_fixed(float value)
{
	constexpr float largest = 10'000.0f;
	return std::isfinite(value) ? Fixed::from_raw(std::llround(std::clamp(value, -largest, largest) * float(1 << Fixed::fraction_bits))) : Fixed();
}

Vec2 to_vec2(std::array<float, 2> position)
{
	return {to_fixed(position[0]), to_fixed(position[1])};
}

uint32_t to_amount(int32_t amount)
{
	return uint32_t(std::clamp(amount, 0, int32_t(sim::max_resources)));
}

std::optional<std::size_t> find_resource(int32_t number)
{
	return number >= 1 && number <= int32_t(natural_resources.size()) ? std::optional(std::size_t(natural_resources[std::size_t(number) - 1])) : std::nullopt;
}

template<typename Value>
void add_all(std::vector<Value>& to, std::span<const Value> from)
{
	for (const Value& value : from)
	{
		if (!std::ranges::contains(to, value)) to.push_back(value);
	}
}
} // namespace

std::string to_lower(std::string_view text)
{
	std::string lower(text);
	for (char& c : lower)
	{
		if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return lower;
}

// What each function does, by its name. The ones that aren't here do nothing in our game.
struct MissionFunctions
{
	using Mission = CampaignMission;
	using Function = std::function<double(Mission&, const Arguments&)>;
	static const std::unordered_map<std::string_view, Function> all;
	static const std::set<std::string_view> ignored;

	// 0 is nature
	static PlayerId get_player(const Mission& mission, const Arguments& arguments, uint32_t index)
	{
		const int32_t player = arguments.get_int(index);
		// one that isn't there has nothing
		return player >= 0 && std::size_t(player) < mission.get_world().get_players().size() ? PlayerId(player) : PlayerId(0);
	}

	static double create(Mission& mission, const Arguments& arguments, uint32_t special_index, std::optional<Vec2> position, float angle, std::string_view group, std::string_view name, std::optional<EntityId> carrier = std::nullopt)
	{
		if (!position) return 0.0;
		const std::optional<EntityId> id = mission.create(get_player(mission, arguments, 0), arguments.get_text(1), arguments.get_bool(special_index), *position, angle, carrier);
		if (!id) return 0.0;
		if (!group.empty()) mission.groups[to_lower(group)].push_back(*id);
		if (!name.empty()) mission.units[to_lower(name)] = *id;
		return 0.0;
	}

	enum class Where : uint8_t
	{
		Place,
		Area,
		Territory,
		Unit
	};
	enum class Called : uint8_t
	{
		Nothing,
		Unit,
		Group
	};
	template<Where where, Called called>
	static double create(Mission& mission, const Arguments& arguments)
	{
		const uint32_t special = called == Called::Nothing ? 2 : 3;
		const std::string name = called == Called::Nothing ? std::string() : arguments.get_text(2);
		const std::string group = called == Called::Group ? name : std::string();
		const std::string unit = called == Called::Unit ? name : std::string();
		if constexpr (where == Where::Place) return create(mission, arguments, special, to_vec2({arguments.get_float(special + 1), arguments.get_float(special + 2)}), arguments.get_float(special + 3), group, unit);
		else
		{
			const std::string place = arguments.get_text(special + 1);
			if constexpr (where == Where::Area) return create(mission, arguments, special, mission.find_area_center(place), mission.placement_angle, group, unit);
			else if constexpr (where == Where::Territory) return create(mission, arguments, special, mission.find_territory_center(place), mission.placement_angle, group, unit);
			else
			{
				const std::optional<EntityId> carrier = mission.find_unit(place);
				if (!carrier || !mission.is_there(*carrier)) return 0.0;
				return create(mission, arguments, special, mission.get_position(*carrier), 0.0f, group, unit, carrier);
			}
		}
	}

	template<bool is_attribute, bool is_territory, bool is_added>
	static double change_group(Mission& mission, const Arguments& arguments)
	{
		const std::vector<bool> types = mission.find_types(arguments.get_text(1), is_attribute);
		const PlayerId player = get_player(mission, arguments, 2);
		const int32_t mode = arguments.get_int(3);
		const std::string place = arguments.get_text(4);
		const formats::SecondMap::Area* const area = is_territory || place.empty() ? nullptr : mission.find_area(place);
		std::vector<EntityId>& group = mission.groups[to_lower(arguments.get_text(0))];
		if (types.empty() || (!is_territory && !place.empty() && !area)) return 1.0;
		const std::span<const sim::Entity> entities = mission.get_world().get_entities();
		const auto fits = [&](EntityId id)
		{
			const sim::Entity& entity = entities[id];
			if (!entity.is_alive || !types[entity.type] || !mission.fits_mode(entity.player, player, mode)) return false;
			if (area) return Mission::is_in(*area, mission.get_position(id));
			return !is_territory || mission.is_in_territory(place, mission.get_position(id));
		};
		if constexpr (is_added)
		{
			std::set<EntityId> known(group.begin(), group.end());
			for (EntityId id = 0; id < entities.size(); id++)
			{
				if (fits(id) && known.insert(id).second) group.push_back(id);
			}
		}
		else std::erase_if(group, fits);
		return 1.0;
	}

	static double count(const std::map<std::pair<PlayerId, uint32_t>, uint32_t>& counts, PlayerId player, const std::vector<bool>& types)
	{
		uint32_t total = 0;
		for (const auto& [key, amount] : counts)
		{
			if (key.first == player && key.second < types.size() && types[key.second]) total += amount;
		}
		return total;
	}

	using Losses = std::map<std::tuple<PlayerId, PlayerId, uint32_t>, uint32_t>;
	// what a player has lost to another one, or to anybody
	static double count_losses(const Losses& losses, PlayerId loser, std::optional<PlayerId> winner, const std::vector<bool>& types)
	{
		uint32_t total = 0;
		for (const auto& [key, amount] : losses)
		{
			const auto& [to, from, type] = key;
			if (from == loser && (!winner || *winner == to) && type < types.size() && types[type]) total += amount;
		}
		return total;
	}
	template<Losses Mission::* losses, bool is_attribute>
	static double count_lost_to(Mission& mission, const Arguments& arguments)
	{
		return count_losses(mission.*losses, get_player(mission, arguments, 0), get_player(mission, arguments, 1), mission.find_types(arguments.get_text(2), is_attribute));
	}
	template<Losses Mission::* losses, bool is_attribute>
	static double count_lost(Mission& mission, const Arguments& arguments)
	{
		return count_losses(mission.*losses, get_player(mission, arguments, 0), std::nullopt, mission.find_types(arguments.get_text(1), is_attribute));
	}

	template<bool is_attribute>
	static double add_dead(Mission& mission, const Arguments& arguments)
	{
		const std::vector<bool> types = mission.find_types(arguments.get_text(1), is_attribute);
		const std::string place = arguments.get_text(4);
		const formats::SecondMap::Area* const area = place.empty() ? nullptr : mission.find_area(place);
		if (types.empty() || (!place.empty() && !area)) return 1.0;
		mission.dead_counts[to_lower(arguments.get_text(0))] += uint32_t(std::ranges::count_if(mission.bodies, [&](const Mission::Body& body) { return types[body.type] && mission.fits_mode(body.player, get_player(mission, arguments, 2), arguments.get_int(3)) && (!area || Mission::is_in(*area, body.position)); }));
		return 1.0;
	}

	static double attach(Mission& mission, std::string_view effect, std::span<const EntityId> ids)
	{
		if (mission.effects.size() >= max_list_size) return 0.0;
		const std::string name = to_lower(effect);
		std::vector<EntityId>& affected = mission.effects.emplace_back();
		if (name == "invincibility")
		{
			affected.assign(ids.begin(), ids.end());
			for (const EntityId id : ids) mission.control->set_invincible(id, true);
		}
		else if (name == "immunetocapture") mission.uncapturable.insert(ids.begin(), ids.end());
		return double(mission.effects.size());
	}

	static double set_factor(Mission& mission, const Arguments& arguments, uint32_t Mission::Factors::* factor)
	{
		const PlayerId player = get_player(mission, arguments, 0);
		Mission::Factors& factors = mission.factors[player];
		factors.*factor = uint32_t(std::lround(std::clamp(arguments.get_float(1), 0.0f, 100.0f) * 100.0f));
		mission.control->set_factors(player, factors.damage, factors.time, factors.costs);
		return 0.0;
	}

	template<bool is_attribute>
	static double count_trained(Mission& mission, const Arguments& arguments)
	{
		return count(mission.trained, get_player(mission, arguments, 0), mission.find_types(arguments.get_text(1), is_attribute));
	}

	static double move(Mission& mission, std::optional<Vec2> place, bool attacks)
	{
		const std::vector<EntityId> ids = mission.take_selection();
		if (place) mission.control->move(ids, *place, attacks, mission.formation);
		mission.formation = {};
		return 0.0;
	}

	// what is closest to each of them; none are left alone
	static void attack(Mission& mission, std::span<const EntityId> ids, std::span<const EntityId> targets)
	{
		if (targets.empty()) return;
		for (const EntityId id : ids)
		{
			const auto closest = std::ranges::min_element(targets, {}, [&](EntityId target) { return sim::get_length(mission.get_position(target) - mission.get_position(id)); });
			mission.control->interact(std::array{id}, *closest);
		}
	}

	static double change_resource(Mission& mission, const Arguments& arguments, int sign)
	{
		const PlayerId player = get_player(mission, arguments, 0);
		const uint32_t amount = to_amount(arguments.get_int(2));
		for (int32_t number = 1; number <= int32_t(natural_resources.size()); number++)
		{
			// 0 is all of them
			if (arguments.get_int(1) != 0 && arguments.get_int(1) != number) continue;
			const std::size_t resource = *find_resource(number);
			const uint32_t old = mission.get_world().get_players()[player].resources[resource];
			mission.control->set_resource(player, resource, sign == 0 ? amount : sign > 0 ? old + amount : old - std::min(old, amount));
		}
		return 0.0;
	}

	static double sum_resources(const Arguments& arguments, uint32_t index, const auto& amounts)
	{
		if (const std::optional<std::size_t> resource = find_resource(arguments.get_int(index))) return double(amounts[*resource]);
		double total = 0.0;
		for (const auto amount : amounts) total += double(amount);
		return total;
	}

	static double set_diplomacy(Mission& mission, const Arguments& arguments)
	{
		const PlayerId a = get_player(mission, arguments, 0);
		const PlayerId b = get_player(mission, arguments, 1);
		if (a == 0 || b == 0) return 0.0;
		const DiplomaticState state = DiplomaticState(arguments.get_int(2));
		if (state == DiplomaticState::Allied)
		{
			mission.make_alliance(a, b);
			return 0.0;
		}
		mission.control->set_allies(a, b, false);
		mission.control->set_enemies(a, b, state == DiplomaticState::Hostile);
		// a war has two sides
		if (state == DiplomaticState::Hostile) mission.control->set_enemies(b, a, true);
		return 0.0;
	}

	static double create_battalion(Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> ids = mission.get_group(arguments.get_text(1));
		const std::vector<EntityId> others = mission.get_group(arguments.get_text(2));
		const PlayerId player = get_player(mission, arguments, 0);
		if (const std::optional<Vec2> center = mission.find_territory_center(arguments.get_text(3))) mission.control->move(ids, *center, true);
		else if (!others.empty())
		{
			// against others, or to where the own ones are
			const std::span<const sim::Entity> entities = mission.get_world().get_entities();
			const bool attacks = mission.get_world().are_enemies(player, entities[others[0]].player);
			if (attacks) mission.control->move(ids, mission.get_position(others[0]), true);
			else mission.control->move(ids, mission.get_position(others[0]), true);
		}
		return 0.0;
	}

	static bool is_alive(const Mission& mission, PlayerId player)
	{
		if (mission.surrendered.contains(player)) return false;
		return std::ranges::any_of(mission.get_world().get_entities(), [&](const sim::Entity& entity)
		{
			if (!entity.is_alive || entity.player != player || entity.ticks_to_build > 0) return false;
			const sim::EntityType& type = mission.get_world().get_type(entity);
			return type.is_worker || type.damage > 0 || (type.is_building && type.claims_territory);
		});
	}

	static double add_target(Mission& mission, const Arguments& arguments, std::vector<std::string> MissionObjective::* list, bool is_alone)
	{
		MissionObjective* const objective = mission.find_objective(arguments.get_text(0));
		if (!objective) return 0.0;
		if (is_alone) (objective->*list).clear();
		if ((objective->*list).size() < max_list_size) (objective->*list).push_back(to_lower(arguments.get_text(1)));
		return 0.0;
	}

	static bool are_all(const Mission& mission, MissionObjective::Kind kind, State state)
	{
		return std::ranges::all_of(mission.objectives, [&](const MissionObjective& objective) { return objective.kind != kind || objective.state == state; });
	}
	static bool is_any(const Mission& mission, MissionObjective::Kind kind, State state)
	{
		return std::ranges::any_of(mission.objectives, [&](const MissionObjective& objective) { return objective.kind == kind && objective.state == state; });
	}
	static double has_state(Mission& mission, const Arguments& arguments, State state)
	{
		const MissionObjective* const objective = mission.find_objective(arguments.get_text(0));
		return objective && objective->state == state;
	}

	static Mission::Timer* find_timer(Mission& mission, const Arguments& arguments)
	{
		const int32_t index = arguments.get_int(0) - 1;
		return index >= 0 && std::size_t(index) < mission.timers.size() ? &mission.timers[std::size_t(index)] : nullptr;
	}
	static double add_timer(Mission& mission, MissionText text, float seconds)
	{
		if (mission.timers.size() >= max_list_size) return 0.0;
		mission.timers.push_back({.text = std::move(text), .seconds = seconds});
		return double(mission.timers.size());
	}

	static double add_argument(Mission& mission, const Arguments& arguments, MissionText::Argument argument)
	{
		argument.name = arguments.get_text(0);
		if (mission.format.arguments.size() < max_list_size) mission.format.arguments.push_back(std::move(argument));
		return 0.0;
	}

	static double play(Mission& mission, const Arguments& arguments, Kind kind)
	{
		mission.add_event({.kind = kind, .name = arguments.get_text(0)});
		return double(++mission.sound_count);
	}

	static double show(Mission& mission, MissionEvent event)
	{
		mission.add_event(std::move(event));
		return 0.0;
	}

	static double look_at(Mission& mission, std::optional<Vec2> place, bool is_small)
	{
		// there is no picture in the picture
		if (place && !is_small) mission.add_event({.kind = Kind::LookAt, .numbers = {double(to_float(place->x)), double(to_float(place->y))}});
		return 0.0;
	}

	static double has_researched(Mission& mission, const Arguments& arguments)
	{
		const auto techs = mission.data->techs.find(to_lower(arguments.get_text(1)));
		if (techs == mission.data->techs.end()) return 0.0;
		const sim::Player& player = mission.get_world().get_players()[get_player(mission, arguments, 0)];
		return double(std::ranges::any_of(techs->second, [&](uint32_t index)
		{
			const sim::Tech& tech = mission.get_world().get_rules().techs[index];
			return tech.research ? player.research.contains(*tech.research) : tech.advances_epoch() && player.epoch > tech.first_epoch;
		}));
	}

	// how many of the first one's traders go to a market of the other one
	static double count_routes(Mission& mission, PlayerId player, PlayerId other)
	{
		const std::span<const sim::Entity> entities = mission.get_world().get_entities();
		return double(std::ranges::count_if(entities, [&](const sim::Entity& entity)
		{
			if (!entity.is_on_map() || entity.player != player || entity.order != sim::Order::Trade || !entity.trade_partner) return false;
			return entities[*entity.trade_partner].player == other || entities[entity.target].player == other;
		}));
	}

	static double prefer(Mission& mission, const Arguments& arguments, std::optional<Vec2> place)
	{
		// they are added to priorities of about 10
		constexpr float cells_per_point = 10.0f;
		if (place) mission.control->add_goal(get_player(mission, arguments, 0), *place, to_fixed(arguments.get_float(2) * cells_per_point));
		return 0.0;
	}

	static double unite(Mission& mission, const Arguments& arguments)
	{
		mission.make_alliance(get_player(mission, arguments, 0), get_player(mission, arguments, 1));
		return 0.0;
	}
};

const std::unordered_map<std::string_view, MissionFunctions::Function> MissionFunctions::all{
	// what is new
	{"CreateUnitAtLocation", create<Where::Place, Called::Nothing>},
	{"CreateNamedUnitAtLocation", create<Where::Place, Called::Unit>},
	{"CreateGroupedUnitAtLocation", create<Where::Place, Called::Group>},
	{"CreateUnitInArea", create<Where::Area, Called::Nothing>},
	{"CreateNamedUnitInArea", create<Where::Area, Called::Unit>},
	{"CreateGroupedUnitInArea", create<Where::Area, Called::Group>},
	{"CreateUnitInTerritory", create<Where::Territory, Called::Nothing>},
	{"CreateNamedUnitInTerritory", create<Where::Territory, Called::Unit>},
	{"CreateGroupedUnitInTerritory", create<Where::Territory, Called::Group>},
	{"CreateUnitInUnit", create<Where::Unit, Called::Nothing>},
	{"CreateNamedUnitInUnit", create<Where::Unit, Called::Unit>},
	{"CreateGroupedUnitInUnit", create<Where::Unit, Called::Group>},
	{"SetUnitPlacementAngle", [](Mission& mission, const Arguments& arguments)
	{
		mission.placement_angle = arguments.get_float(0);
		return 0.0;
	}},
	{"SetUnitDisplayName", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return id ? show(mission, {.kind = Kind::UnitTitle, .text = {.key = arguments.get_text(1)}, .numbers = {double(*id)}}) : 0.0;
	}},

	// groups
	{"CreateNamedGroup", [](Mission& mission, const Arguments& arguments)
	{
		mission.groups[to_lower(arguments.get_text(0))].clear();
		mission.dead_counts.erase(to_lower(arguments.get_text(0)));
		return 1.0;
	}},
	{"AddUnitToGroup", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(1));
		if (id) add_all<EntityId>(mission.groups[to_lower(arguments.get_text(0))], std::array{*id});
		return 1.0;
	}},
	{"RemoveUnitFromGroup", [](Mission& mission, const Arguments& arguments)
	{
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(1))) std::erase(mission.groups[to_lower(arguments.get_text(0))], *id);
		return 1.0;
	}},
	{"AddGroupToGroup", [](Mission& mission, const Arguments& arguments)
	{
		add_all<EntityId>(mission.groups[to_lower(arguments.get_text(0))], mission.get_group(arguments.get_text(1)));
		return 1.0;
	}},
	{"RemoveGroupFromGroup", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> others = mission.get_group(arguments.get_text(1));
		std::erase_if(mission.groups[to_lower(arguments.get_text(0))], [&](EntityId id) { return std::ranges::contains(others, id); });
		return 1.0;
	}},
	{"AddUnitsByAttributeToGroup", change_group<true, false, true>},
	{"RemoveUnitsByAttributeFromGroup", change_group<true, false, false>},
	{"AddUnitsByTypeToGroup", change_group<false, false, true>},
	{"RemoveUnitsByTypeFromGroup", change_group<false, false, false>},
	{"AddUnitsByAttributeToGroupFromTerritory", change_group<true, true, true>},
	{"RemoveUnitsByAttributeFromGroupFromTerritory", change_group<true, true, false>},
	{"AddUnitsByTypeToGroupFromTerritory", change_group<false, true, true>},
	{"RemoveUnitsByTypeFromGroupFromTerritory", change_group<false, true, false>},
	{"AddUnitsByAttributeInLOSToGroup", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<bool> types = mission.find_types(arguments.get_text(2), true);
		const PlayerId watcher = get_player(mission, arguments, 0);
		const PlayerId owner = get_player(mission, arguments, 3);
		const std::span<const sim::Entity> entities = mission.get_world().get_entities();
		std::vector<EntityId> watchers;
		std::vector<EntityId>& group = mission.groups[to_lower(arguments.get_text(1))];
		for (EntityId id = 0; id < entities.size(); id++)
		{
			if (entities[id].is_alive && entities[id].player == watcher) watchers.push_back(id);
		}
		for (EntityId id = 0; id < entities.size(); id++)
		{
			if (entities[id].is_alive && entities[id].player == owner && !types.empty() && types[entities[id].type] && !std::ranges::contains(group, id) && mission.sees_any(watchers, std::array{id})) group.push_back(id);
		}
		return 1.0;
	}},
	{"RemoveGarrisonedUnitsFromGroup", [](Mission& mission, const Arguments& arguments)
	{
		std::erase_if(mission.groups[to_lower(arguments.get_text(0))], [&](EntityId id) { return !mission.get_world().get_entities()[id].is_on_map(); });
		return 1.0;
	}},
	{"AddDeadUnitsByTypeToGroup", add_dead<false>},
	{"AddDeadUnitsByAttributeToGroup", add_dead<true>},
	{"NumUnitsInGroup", [](Mission& mission, const Arguments& arguments)
	{
		const auto dead = mission.dead_counts.find(to_lower(arguments.get_text(0)));
		return double(mission.get_group(arguments.get_text(0)).size() + (dead == mission.dead_counts.end() ? 0 : dead->second));
	}},
	{"IsGroupOwnedBy", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> group = mission.get_group(arguments.get_text(0));
		return double(!group.empty() && std::ranges::all_of(group, [&](EntityId id) { return int32_t(mission.get_world().get_entities()[id].player) == arguments.get_int(1); }));
	}},
	{"IsUnitGarrisoned", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return double(id && mission.is_there(*id) && mission.get_world().get_entities()[*id].carrier.has_value());
	}},
	{"NumUnitsInGroupNotDead", [](Mission& mission, const Arguments& arguments) { return double(mission.get_group(arguments.get_text(0)).size()); }},
	{"CountUnitsGarrisonedInGroup", [](Mission& mission, const Arguments& arguments)
	{
		std::size_t total = 0;
		for (const EntityId id : mission.get_group(arguments.get_text(0))) total += mission.get_world().get_entities()[id].passengers.size();
		return double(total);
	}},
	{"NameRandomUnitInGroup", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> group = mission.get_group(arguments.get_text(0));
		if (!group.empty()) mission.units[to_lower(arguments.get_text(1))] = group[mission.get_random(uint32_t(group.size()))];
		return double(!group.empty());
	}},
	{"GetGroupOwnerID", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> group = mission.get_group(arguments.get_text(0));
		return group.empty() ? -1.0 : double(mission.get_world().get_entities()[group[0]].player);
	}},
	{"SetControlGroupFromGroup", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::ControlGroup, .numbers = {double(arguments.get_int(1)), double(arguments.get_int(2))}, .units = mission.get_group(arguments.get_text(0))}); }},

	// questions about units
	{"DoesUnitExist", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return double(id && mission.is_there(*id));
	}},
	{"GetUnitHealth", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		if (!id || !mission.is_there(*id)) return 0.0;
		const sim::Entity& entity = mission.get_world().get_entities()[*id];
		return double(entity.hit_points) / double(std::max(mission.get_world().get_type(entity).hit_points, 1u));
	}},
	{"GetOwningPlayerID", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return id && mission.is_there(*id) ? double(mission.get_world().get_entities()[*id].player) : -1.0;
	}},
	{"NamedUnitIsInArea", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		const formats::SecondMap::Area* const area = mission.find_area(arguments.get_text(1));
		return double(id && area && mission.is_there(*id) && Mission::is_in(*area, mission.get_position(*id)));
	}},
	{"NamedUnitIsInTerritory", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return double(id && mission.is_there(*id) && mission.is_in_territory(arguments.get_text(1), mission.get_position(*id)));
	}},
	{"AnyoneFromGroupIsInArea", [](Mission& mission, const Arguments& arguments)
	{
		const formats::SecondMap::Area* const area = mission.find_area(arguments.get_text(1));
		return double(area && std::ranges::any_of(mission.get_group(arguments.get_text(0)), [&](EntityId id) { return Mission::is_in(*area, mission.get_position(id)); }));
	}},
	{"AnyoneFromGroupIsInTerritory", [](Mission& mission, const Arguments& arguments)
	{
		const std::string territory = arguments.get_text(1);
		return double(std::ranges::any_of(mission.get_group(arguments.get_text(0)), [&](EntityId id) { return mission.is_in_territory(territory, mission.get_position(id)); }));
	}},
	{"PlayerHasLOSToAnyoneInGroup", [](Mission& mission, const Arguments& arguments)
	{
		const PlayerId player = get_player(mission, arguments, 0);
		const std::span<const sim::Entity> entities = mission.get_world().get_entities();
		std::vector<EntityId> watchers;
		for (EntityId id = 0; id < entities.size(); id++)
		{
			if (entities[id].is_alive && entities[id].player == player) watchers.push_back(id);
		}
		return double(mission.sees_any(watchers, mission.get_group(arguments.get_text(1))));
	}},
	{"GroupHasLOSToAnyoneInGroup", [](Mission& mission, const Arguments& arguments) { return double(mission.sees_any(mission.get_group(arguments.get_text(0)), mission.get_group(arguments.get_text(1)))); }},
	{"IsAnyoneInGroupPatrolling", [](Mission& mission, const Arguments& arguments)
	{
		return double(std::ranges::any_of(mission.get_group(arguments.get_text(0)), [&](EntityId id) { return std::ranges::contains(mission.get_world().get_entities()[id].orders, sim::QueuedOrder::Kind::Patrol, &sim::QueuedOrder::kind); }));
	}},
	{"IsUnitSelectedUI", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return double(id && std::ranges::contains(mission.get_world().get_script_state().players[mission.data->human].selection, *id));
	}},
	{"IsGroupSelectedUI", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> group = mission.get_group(arguments.get_text(0));
		const std::vector<EntityId>& selected = mission.get_world().get_script_state().players[mission.data->human].selection;
		return double(!group.empty() && std::ranges::all_of(group, [&](EntityId id) { return std::ranges::contains(selected, id); }));
	}},

	// the selection, which each of these uses up
	{"SelectUnit", [](Mission& mission, const Arguments& arguments)
	{
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) add_all<EntityId>(mission.selection, std::array{*id});
		return 1.0;
	}},
	{"SelectGroup", [](Mission& mission, const Arguments& arguments)
	{
		add_all<EntityId>(mission.selection, mission.get_group(arguments.get_text(0)));
		return 1.0;
	}},
	{"SelectGroupForPlayer", [](Mission& mission, const Arguments& arguments)
	{
		std::vector<EntityId> group = mission.get_group(arguments.get_text(0));
		const PlayerId player = get_player(mission, arguments, 1);
		std::erase_if(group, [&](EntityId id) { return mission.get_world().get_entities()[id].player != player; });
		add_all<EntityId>(mission.selection, group);
		return 1.0;
	}},
	{"ClearSelection", [](Mission& mission, const Arguments&)
	{
		mission.selection.clear();
		return 1.0;
	}},
	{"MoveSelection", [](Mission& mission, const Arguments& arguments) { return move(mission, to_vec2({arguments.get_float(0), arguments.get_float(1)}), false); }},
	{"MoveSelectionToArea", [](Mission& mission, const Arguments& arguments) { return move(mission, mission.find_area_center(arguments.get_text(0)), false); }},
	{"MoveSelectionToTerritory", [](Mission& mission, const Arguments& arguments) { return move(mission, mission.find_territory_center(arguments.get_text(0)), false); }},
	{"MoveSelectionToAreaWithAttack", [](Mission& mission, const Arguments& arguments) { return move(mission, mission.find_area_center(arguments.get_text(0)), true); }},
	{"MoveSelectionToTerritoryWithAttack", [](Mission& mission, const Arguments& arguments) { return move(mission, mission.find_territory_center(arguments.get_text(0)), true); }},
	{"InstantMoveSelectionToArea", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<Vec2> place = mission.find_area_center(arguments.get_text(0));
		for (const EntityId id : mission.take_selection())
		{
			if (place) mission.control->teleport(id, *place);
		}
		return 0.0;
	}},
	{"PatrolWithSelection", [](Mission& mission, const Arguments& arguments)
	{
		constexpr uint32_t point_count = 8;
		std::vector<Vec2> points;
		for (uint32_t i = 0; i < point_count; i++)
		{
			if (const std::optional<Vec2> place = mission.find_area_center(arguments.get_text(i))) points.push_back(*place);
		}
		mission.control->patrol(mission.take_selection(), points);
		return 0.0;
	}},
	{"SetSelectionFormation", [](Mission& mission, const Arguments& arguments)
	{
		const std::string name = to_lower(arguments.get_text(0));
		using Shape = sim::Formation::Shape;
		mission.formation = {.shape = name == "wedge" ? Shape::Wedge : name == "column" ? Shape::Column : name == "line" ? Shape::Line : Shape::Box, .keeps_pace = true};
		return 0.0;
	}},
	{"SetSelectionStance", [](Mission& mission, const Arguments& arguments)
	{
		constexpr std::array stances{sim::Stance::Aggressive, sim::Stance::Guard, sim::Stance::Hold, sim::Stance::Peaceful};
		const int32_t stance = arguments.get_int(0);
		const std::vector<EntityId> ids = mission.take_selection();
		if (stance >= 0 && std::size_t(stance) < stances.size()) mission.control->set_stance(ids, stances[std::size_t(stance)]);
		return 0.0;
	}},
	{"AttackWithSelection", [](Mission& mission, const Arguments& arguments)
	{
		std::vector<EntityId> targets = mission.get_group(arguments.get_text(0));
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0)); id && mission.is_there(*id)) targets.push_back(*id);
		attack(mission, mission.take_selection(), targets);
		return 0.0;
	}},
	{"AttackGroupWithSelection", [](Mission& mission, const Arguments& arguments)
	{
		attack(mission, mission.take_selection(), mission.get_group(arguments.get_text(0)));
		return 0.0;
	}},
	{"CaptureWithSelection", [](Mission& mission, const Arguments& arguments)
	{
		std::vector<EntityId> targets = mission.get_group(arguments.get_text(0));
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0)); id && mission.is_there(*id)) targets.push_back(*id);
		attack(mission, mission.take_selection(), targets);
		return 0.0;
	}},
	{"AttackAreaWithSelection", [](Mission& mission, const Arguments& arguments) { return move(mission, mission.find_area_center(arguments.get_text(0)), true); }},
	{"SearchAndDestroyWithSelection", [](Mission& mission, const Arguments&)
	{
		const std::vector<EntityId> ids = mission.take_selection();
		const std::span<const sim::Entity> entities = mission.get_world().get_entities();
		for (const EntityId id : ids)
		{
			std::optional<EntityId> closest;
			Fixed distance;
			for (EntityId other = 0; other < entities.size(); other++)
			{
				if (!entities[other].is_on_map() || !mission.get_world().are_enemies(entities[id].player, entities[other].player)) continue;
				const Fixed length = sim::get_length(entities[other].position - mission.get_position(id));
				if (closest && length >= distance) continue;
				closest = other;
				distance = length;
			}
			if (closest) mission.control->move(std::array{id}, entities[*closest].position, true);
		}
		return 0.0;
	}},
	{"GatherFromNamedUnitWithSelection", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> ids = mission.take_selection();
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) mission.control->interact(ids, *id);
		return 0.0;
	}},
	{"GuardWithSelection", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> ids = mission.take_selection();
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) mission.control->guard(ids, *id);
		return 0.0;
	}},
	{"GarrisonSelection", [](Mission& mission, const Arguments& arguments)
	{
		const std::vector<EntityId> ids = mission.take_selection();
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) mission.control->interact(ids, *id);
		return 0.0;
	}},
	{"UngarrisonSelection", [](Mission& mission, const Arguments&)
	{
		mission.control->unload(mission.take_selection());
		return 0.0;
	}},
	{"KillSelection", [](Mission& mission, const Arguments&)
	{
		for (const EntityId id : mission.take_selection()) mission.control->remove(id);
		return 0.0;
	}},
	{"RemoveSelection", [](Mission& mission, const Arguments&)
	{
		for (const EntityId id : mission.take_selection()) mission.control->remove(id);
		return 0.0;
	}},
	{"RechargePowerReserve", [](Mission& mission, const Arguments&)
	{
		for (const EntityId id : mission.take_selection()) mission.control->fill_energy(id);
		return 0.0;
	}},

	// what happens to units
	{"HealUnit", [](Mission& mission, const Arguments& arguments)
	{
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) mission.control->heal(*id);
		return 0.0;
	}},
	{"DamageGroup", [](Mission& mission, const Arguments& arguments)
	{
		const float amount = std::clamp(arguments.get_float(1), 0.0f, 1'000'000.0f);
		for (const EntityId id : mission.get_group(arguments.get_text(0))) mission.control->harm(id, uint32_t(amount));
		return 0.0;
	}},
	{"SetUnitOwnedBy", [](Mission& mission, const Arguments& arguments)
	{
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) mission.control->change_owner(*id, get_player(mission, arguments, 1));
		return 0.0;
	}},
	{"SetGroupOwnedBy", [](Mission& mission, const Arguments& arguments)
	{
		for (const EntityId id : mission.get_group(arguments.get_text(0))) mission.control->change_owner(id, get_player(mission, arguments, 1));
		return 0.0;
	}},
	{"SetUnitSpecialForces", [](Mission& mission, const Arguments& arguments)
	{
		if (const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0))) mission.control->set_reserved(*id, arguments.get_bool(1));
		return 0.0;
	}},
	{"AttachEffectToUnit", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<EntityId> id = mission.find_unit(arguments.get_text(0));
		return id ? attach(mission, arguments.get_text(1), std::array{*id}) : 0.0;
	}},
	{"AttachEffectToGroup", [](Mission& mission, const Arguments& arguments) { return attach(mission, arguments.get_text(1), mission.get_group(arguments.get_text(0))); }},
	{"CancelEffect", [](Mission& mission, const Arguments& arguments)
	{
		const int32_t index = arguments.get_int(0) - 1;
		if (index < 0 || std::size_t(index) >= mission.effects.size()) return 0.0;
		for (const EntityId id : std::exchange(mission.effects[std::size_t(index)], {})) mission.control->set_invincible(id, false);
		return 0.0;
	}},
	{"SetGroupSpecialForces", [](Mission& mission, const Arguments& arguments)
	{
		for (const EntityId id : mission.get_group(arguments.get_text(0))) mission.control->set_reserved(id, arguments.get_bool(1));
		return 0.0;
	}},

	// computer players
	{"PausePlayerAI", [](Mission& mission, const Arguments& arguments)
	{
		mission.control->set_active(get_player(mission, arguments, 0), !arguments.get_bool(1));
		return 0.0;
	}},
	{"AI_ChangePersonality", [](Mission& mission, const Arguments& arguments)
	{
		// the only one that never attacks
		mission.control->set_peaceful(get_player(mission, arguments, 0), to_lower(arguments.get_text(1)).contains("lookbusy"));
		return 0.0;
	}},
	{"AI_CreateBattalion", create_battalion},
	{"GiveAttackBasePreference", [](Mission& mission, const Arguments& arguments) { return prefer(mission, arguments, mission.find_area_center(arguments.get_text(1))); }},
	{"GiveCaptureTerritoryPreference", [](Mission& mission, const Arguments& arguments) { return prefer(mission, arguments, mission.find_territory_center(arguments.get_text(1))); }},
	{"AI_SetAttackFactor", [](Mission& mission, const Arguments& arguments) { return set_factor(mission, arguments, &Mission::Factors::damage); }},
	{"AI_SetBuildTimeFactor", [](Mission& mission, const Arguments& arguments) { return set_factor(mission, arguments, &Mission::Factors::time); }},
	{"AI_SetBuildCostFactor", [](Mission& mission, const Arguments& arguments) { return set_factor(mission, arguments, &Mission::Factors::costs); }},
	{"ForceSurrenderOffer", [](Mission& mission, const Arguments& arguments)
	{
		const PlayerId loser = get_player(mission, arguments, 0);
		const PlayerId winner = get_player(mission, arguments, 1);
		if (loser == 0 || winner == 0) return 0.0;
		mission.surrendered.insert(loser);
		mission.control->set_active(loser, false);
		mission.control->set_enemies(loser, winner, false);
		mission.control->set_enemies(winner, loser, false);
		return show(mission, {.kind = Kind::Alliance, .numbers = {double(loser), double(winner), 1.0}});
	}},

	// what players have
	{"SetPlayerResource", [](Mission& mission, const Arguments& arguments) { return change_resource(mission, arguments, 0); }},
	{"AddPlayerResource", [](Mission& mission, const Arguments& arguments) { return change_resource(mission, arguments, 1); }},
	{"RemovePlayerResource", [](Mission& mission, const Arguments& arguments) { return change_resource(mission, arguments, -1); }},
	{"GetPlayerResource", [](Mission& mission, const Arguments& arguments) { return sum_resources(arguments, 1, mission.get_world().get_players()[get_player(mission, arguments, 0)].resources); }},
	{"GetAmountOfResourcesCollected", [](Mission& mission, const Arguments& arguments) { return sum_resources(arguments, 1, mission.get_world().get_players()[get_player(mission, arguments, 0)].statistics.gathered); }},
	{"GetAmountOfTribute", [](Mission& mission, const Arguments& arguments) { return sum_resources(arguments, 2, mission.get_world().get_script_state().players[get_player(mission, arguments, 1)].tribute); }},
	{"TributeResource", [](Mission& mission, const Arguments& arguments)
	{
		const std::optional<std::size_t> resource = find_resource(arguments.get_int(2));
		const PlayerId from = get_player(mission, arguments, 0);
		const PlayerId to = get_player(mission, arguments, 1);
		if (!resource || from == 0 || to == 0) return 0.0;
		const uint32_t amount = std::min(to_amount(arguments.get_int(3)), mission.get_world().get_players()[from].resources[*resource]);
		mission.control->set_resource(from, *resource, mission.get_world().get_players()[from].resources[*resource] - amount);
		mission.control->set_resource(to, *resource, mission.get_world().get_players()[to].resources[*resource] + amount);
		return 0.0;
	}},
	{"SetMaxPopCapacity", [](Mission& mission, const Arguments& arguments)
	{
		mission.control->limit_population(get_player(mission, arguments, 0), uint32_t(std::max(arguments.get_int(1), 0)));
		return 0.0;
	}},
	{"GetPlayerPopulation", [](Mission& mission, const Arguments& arguments) { return double(mission.get_world().get_players()[get_player(mission, arguments, 0)].population); }},
	{"SetTechEnabled", [](Mission& mission, const Arguments& arguments)
	{
		const auto techs = mission.data->techs.find(to_lower(arguments.get_text(1)));
		if (techs == mission.data->techs.end()) return 0.0;
		for (const uint32_t tech : techs->second) mission.control->allow(get_player(mission, arguments, 0), tech, arguments.get_bool(2));
		return 0.0;
	}},
	{"AwardTech", [](Mission& mission, const Arguments& arguments)
	{
		const auto techs = mission.data->techs.find(to_lower(arguments.get_text(1)));
		if (techs == mission.data->techs.end()) return 0.0;
		for (const uint32_t tech : techs->second) mission.control->award(get_player(mission, arguments, 0), tech);
		return 0.0;
	}},
	{"HasPlayerResearchedTech", has_researched},
	{"PlayerHasResearchedTech", has_researched},
	{"GetOwningPlayerForTerritory", [](Mission& mission, const Arguments& arguments)
	{
		const auto territory = mission.territories.find(to_lower(arguments.get_text(0)));
		const std::span<const PlayerId> owners = mission.get_world().get_territory_owners();
		if (territory == mission.territories.end() || territory->second >= owners.size() || owners[territory->second] == 0) return -1.0;
		return double(owners[territory->second]);
	}},
	{"GetNumTerritoriesForPlayer", [](Mission& mission, const Arguments& arguments) { return double(std::ranges::count(mission.get_world().get_territory_owners(), get_player(mission, arguments, 0))); }},
	{"ChangeTerritoryOwner", [](Mission& mission, const Arguments& arguments)
	{
		const auto territory = mission.territories.find(to_lower(arguments.get_text(0)));
		if (territory != mission.territories.end()) mission.control->give_territory(territory->second, get_player(mission, arguments, 1));
		return 0.0;
	}},
	{"PlayerInGame", [](Mission& mission, const Arguments& arguments) { return double(is_alive(mission, get_player(mission, arguments, 0))); }},
	{"IsPlayerHumanControlled", [](Mission& mission, const Arguments& arguments) { return double(arguments.get_int(0) == int32_t(mission.data->human)); }},
	{"GetNumProducedUnitsOfType", count_trained<false>},
	{"GetNumProducedUnitsByAttribute", count_trained<true>},
	{"GetNumKilledUnitsFromPlayerOfType", count_lost_to<&Mission::killed, false>},
	{"GetNumKilledUnitsFromPlayerByAttribute", count_lost_to<&Mission::killed, true>},
	{"HavePlayersTradedRecently", [](Mission& mission, const Arguments& arguments)
	{
		const auto trade = mission.trades.find({get_player(mission, arguments, 0), get_player(mission, arguments, 1)});
		return double(trade != mission.trades.end() && float(mission.now - trade->second) * seconds_per_tick <= arguments.get_float(2));
	}},
	{"GetAllTradeRoutesBetweenPlayers", [](Mission& mission, const Arguments& arguments) { return count_routes(mission, get_player(mission, arguments, 0), get_player(mission, arguments, 1)); }},
	{"GetLandTradeRoutesBetweenPlayers", [](Mission& mission, const Arguments& arguments) { return count_routes(mission, get_player(mission, arguments, 0), get_player(mission, arguments, 1)); }},
	{"GetNumDeadUnits", [](Mission& mission, const Arguments& arguments) { return count_losses(mission.killed, get_player(mission, arguments, 0), std::nullopt, std::vector<bool>(mission.get_world().get_rules().types.size(), true)); }},
	{"GetNumDeadUnitsOfType", count_lost<&Mission::killed, false>},
	{"GetNumDeadUnitsByAttribute", count_lost<&Mission::killed, true>},
	{"GetNumConvertedUnitsFromPlayerOfType", count_lost_to<&Mission::converted, false>},
	{"GetNumConvertedUnitsFromPlayerByAttribute", count_lost_to<&Mission::converted, true>},
	{"GetNumConvertedAwayUnitsOfType", count_lost<&Mission::converted, false>},
	{"GetNumConvertedAwayUnitsByAttribute", count_lost<&Mission::converted, true>},

	// diplomacy
	{"SetDiplomaticState", set_diplomacy},
	{"GetDiplomaticState", [](Mission& mission, const Arguments& arguments)
	{
		const PlayerId a = get_player(mission, arguments, 0);
		const PlayerId b = get_player(mission, arguments, 1);
		return double(mission.get_world().are_enemies(a, b) ? DiplomaticState::Hostile : mission.get_world().are_friends(a, b) ? DiplomaticState::Allied : DiplomaticState::Neutral);
	}},
	{"LockDiplomaticState", [](Mission& mission, const Arguments& arguments)
	{
		mission.locked_diplomacy.insert(std::minmax({get_player(mission, arguments, 0), get_player(mission, arguments, 1)}));
		return 0.0;
	}},
	{"UnlockDiplomaticState", [](Mission& mission, const Arguments& arguments)
	{
		mission.locked_diplomacy.erase(std::minmax({get_player(mission, arguments, 0), get_player(mission, arguments, 1)}));
		return 0.0;
	}},
	{"IsDiplomaticStateLocked", [](Mission& mission, const Arguments& arguments) { return double(mission.locked_diplomacy.contains(std::minmax({get_player(mission, arguments, 0), get_player(mission, arguments, 1)}))); }},
	{"ForceAlliance", unite},
	{"EnterAllianceProposal", unite},
	{"StartAllianceProposal", [](Mission& mission, const Arguments& arguments)
	{
		mission.proposal = {get_player(mission, arguments, 0), get_player(mission, arguments, 1)};
		return 0.0;
	}},
	{"SendAllianceProposal", [](Mission& mission, const Arguments&)
	{
		// whoever is asked agrees
		if (mission.proposal) mission.make_alliance(mission.proposal->first, mission.proposal->second);
		mission.proposal.reset();
		return 0.0;
	}},

	// objectives
	{"IsObjectiveCompleted", [](Mission& mission, const Arguments& arguments) { return has_state(mission, arguments, State::Completed); }},
	{"IsObjectiveFailed", [](Mission& mission, const Arguments& arguments) { return has_state(mission, arguments, State::Failed); }},
	// once it was shown, it stays that way
	{"IsObjectiveUnlocked", [](Mission& mission, const Arguments& arguments) { return has_state(mission, arguments, State::Open); }},
	{"AllPrimaryObjectivesCompleted", [](Mission& mission, const Arguments&) { return double(are_all(mission, MissionObjective::Kind::Primary, State::Completed)); }},
	{"AllSecondaryObjectivesCompleted", [](Mission& mission, const Arguments&) { return double(are_all(mission, MissionObjective::Kind::Secondary, State::Completed)); }},
	{"AnyPrimaryObjectivesFailed", [](Mission& mission, const Arguments&) { return double(is_any(mission, MissionObjective::Kind::Primary, State::Failed)); }},
	{"AnyLoseConditionsFailed", [](Mission& mission, const Arguments&) { return double(is_any(mission, MissionObjective::Kind::Lose, State::Failed)); }},
	{"SetObjectiveUnlocked", [](Mission& mission, const Arguments& arguments)
	{
		mission.set_state(arguments.get_text(0), State::Open);
		return 0.0;
	}},
	{"SetObjectiveLocked", [](Mission& mission, const Arguments& arguments)
	{
		mission.set_state(arguments.get_text(0), State::Hidden);
		return 0.0;
	}},
	{"SetObjectiveCompleted", [](Mission& mission, const Arguments& arguments)
	{
		mission.set_state(arguments.get_text(0), State::Completed);
		return 0.0;
	}},
	{"SetObjectiveNotCompleted", [](Mission& mission, const Arguments& arguments)
	{
		mission.set_state(arguments.get_text(0), State::Open);
		return 0.0;
	}},
	{"SetObjectiveFailed", [](Mission& mission, const Arguments& arguments)
	{
		mission.set_state(arguments.get_text(0), State::Failed);
		return 0.0;
	}},
	{"ChangeObjectiveDescription", [](Mission& mission, const Arguments& arguments)
	{
		if (MissionObjective* const objective = mission.find_objective(arguments.get_text(0))) objective->description = arguments.get_text(1);
		return 0.0;
	}},
	{"ObjectiveSetTargetUnit", [](Mission& mission, const Arguments& arguments) { return add_target(mission, arguments, &MissionObjective::units, true); }},
	{"ObjectiveAddTargetUnit", [](Mission& mission, const Arguments& arguments) { return add_target(mission, arguments, &MissionObjective::units, false); }},
	{"ObjectiveRemoveTargetUnit", [](Mission& mission, const Arguments& arguments)
	{
		if (MissionObjective* const objective = mission.find_objective(arguments.get_text(0))) std::erase(objective->units, to_lower(arguments.get_text(1)));
		return 1.0;
	}},
	{"ObjectiveSetTargetArea", [](Mission& mission, const Arguments& arguments) { return add_target(mission, arguments, &MissionObjective::areas, true); }},
	{"ObjectiveAddTargetArea", [](Mission& mission, const Arguments& arguments) { return add_target(mission, arguments, &MissionObjective::areas, false); }},
	{"ObjectiveSetTargetTerritory", [](Mission& mission, const Arguments& arguments) { return add_target(mission, arguments, &MissionObjective::territories, true); }},
	{"ObjectiveAddTargetTerritory", [](Mission& mission, const Arguments& arguments) { return add_target(mission, arguments, &MissionObjective::territories, false); }},
	{"ObjectiveSetTargetLocation", [](Mission& mission, const Arguments& arguments)
	{
		if (MissionObjective* const objective = mission.find_objective(arguments.get_text(0))) objective->places = {{arguments.get_float(1), arguments.get_float(2)}};
		return 0.0;
	}},
	{"WinScenario", [](Mission& mission, const Arguments&)
	{
		mission.control->win(mission.data->human);
		return 0.0;
	}},
	{"LoseScenario", [](Mission& mission, const Arguments&)
	{
		mission.control->lose(mission.data->human);
		return 0.0;
	}},

	// time
	{"NewMissionTimer", [](Mission& mission, const Arguments& arguments) { return add_timer(mission, {.key = arguments.get_text(0)}, arguments.get_float(1)); }},
	{"NewMissionTimerWithFormattedName", [](Mission& mission, const Arguments& arguments) { return add_timer(mission, mission.format, arguments.get_float(0)); }},
	{"SetMissionTimer", [](Mission& mission, const Arguments& arguments)
	{
		if (Mission::Timer* const timer = find_timer(mission, arguments)) timer->seconds = arguments.get_float(1);
		return 0.0;
	}},
	{"StartMissionTimer", [](Mission& mission, const Arguments& arguments)
	{
		if (Mission::Timer* const timer = find_timer(mission, arguments)) timer->is_running = true;
		return 0.0;
	}},
	{"PauseMissionTimer", [](Mission& mission, const Arguments& arguments)
	{
		if (Mission::Timer* const timer = find_timer(mission, arguments)) timer->is_running = false;
		return 0.0;
	}},
	{"ShowMissionTimerWidget", [](Mission& mission, const Arguments& arguments)
	{
		if (Mission::Timer* const timer = find_timer(mission, arguments)) timer->is_shown = arguments.get_bool(1);
		return 0.0;
	}},
	{"IsMissionTimerExpired", [](Mission& mission, const Arguments& arguments)
	{
		const Mission::Timer* const timer = find_timer(mission, arguments);
		// one that was stopped isn't
		return double(timer && timer->is_running && timer->seconds <= 0.0f);
	}},
	{"GetMissionTimer", [](Mission& mission, const Arguments& arguments)
	{
		const Mission::Timer* const timer = find_timer(mission, arguments);
		return timer ? double(timer->seconds) : 0.0;
	}},
	{"GetElapsedGameTime", [](Mission& mission, const Arguments&) { return double(mission.now) / double(sim::ticks_per_second); }},
	{"RandomIntBetween", [](Mission& mission, const Arguments& arguments)
	{
		const int64_t first = arguments.get_int(0);
		const int64_t last = arguments.get_int(1);
		return last <= first ? double(first) : double(first + int64_t(mission.get_random(uint32_t(std::min<int64_t>(last - first + 1, INT32_MAX)))));
	}},
	{"RandomFloatBetween", [](Mission& mission, const Arguments& arguments)
	{
		constexpr uint32_t steps = 1 << 16;
		const double first = double(arguments.get_float(0));
		return first + (double(arguments.get_float(1)) - first) * double(mission.get_random(steps + 1)) / double(steps);
	}},

	// what is only shown
	{"StartFormat", [](Mission& mission, const Arguments& arguments)
	{
		mission.format = {.key = arguments.get_text(0)};
		return 0.0;
	}},
	{"FormatInt", [](Mission& mission, const Arguments& arguments) { return add_argument(mission, arguments, {.name = {}, .number = double(arguments.get_int(1))}); }},
	{"FormatFloat", [](Mission& mission, const Arguments& arguments) { return add_argument(mission, arguments, {.name = {}, .number = double(arguments.get_float(1))}); }},
	{"FormatPlayerName", [](Mission& mission, const Arguments& arguments) { return add_argument(mission, arguments, {.name = {}, .kind = MissionText::Argument::Kind::PlayerName, .number = double(arguments.get_int(1))}); }},
	{"FormatPlayerCiv", [](Mission& mission, const Arguments& arguments) { return add_argument(mission, arguments, {.name = {}, .kind = MissionText::Argument::Kind::PlayerCivilization, .number = double(arguments.get_int(1))}); }},
	{"FormatString", [](Mission& mission, const Arguments& arguments) { return add_argument(mission, arguments, {.name = {}, .kind = MissionText::Argument::Kind::Text, .text = arguments.get_text(1)}); }},
	// only resources are ever used
	{"FormatEnum", [](Mission& mission, const Arguments& arguments) { return add_argument(mission, arguments, {.name = {}, .kind = MissionText::Argument::Kind::Resource, .number = double(arguments.get_int(2))}); }},
	{"PrintMessage", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Message, .text = {.key = arguments.get_text(0)}}); }},
	{"PrintMessageFromPlayer", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Message, .text = {.key = arguments.get_text(0)}, .numbers = {double(arguments.get_int(1))}}); }},
	{"PrintFormattedMessage", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::Message, .text = mission.format}); }},
	{"ClearMessage", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::ClearMessages}); }},
	{"PrintSubtitle", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Subtitle, .text = {.key = arguments.get_text(0)}}); }},
	{"PrintFormattedSubtitle", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::Subtitle, .text = mission.format}); }},
	{"ClearSubtitle", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::ClearSubtitle}); }},
	{"NewMissionStatusString", [](Mission& mission, const Arguments&)
	{
		if (mission.statuses.size() >= max_list_size) return 0.0;
		mission.statuses.emplace_back();
		return double(mission.statuses.size());
	}},
	{"PrintFormattedMissionStatusString", [](Mission& mission, const Arguments& arguments)
	{
		const int32_t index = arguments.get_int(0) - 1;
		if (index >= 0 && std::size_t(index) < mission.statuses.size()) mission.statuses[std::size_t(index)].text = mission.format;
		return 0.0;
	}},
	{"ShowMissionStatusString", [](Mission& mission, const Arguments& arguments)
	{
		const int32_t index = arguments.get_int(0) - 1;
		if (index >= 0 && std::size_t(index) < mission.statuses.size()) mission.statuses[std::size_t(index)].is_shown = arguments.get_bool(1);
		return 0.0;
	}},
	{"DoDisplayDialog", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Dialog, .name = arguments.get_text(0), .text = {.key = arguments.get_text(1)}}); }},
	{"CreateDialogBox", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Dialog, .name = arguments.get_text(0), .text = {.key = arguments.get_text(1)}, .numbers = {arguments.get_bool(2) ? 1.0 : 0.0}}); }},
	{"CreateObjectiveDialogBox", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::ShowObjective, .name = arguments.get_text(0), .numbers = {arguments.get_bool(1) ? 1.0 : 0.0}}); }},
	{"StartPlayingCinematic", [](Mission& mission, const Arguments& arguments)
	{
		const std::string name = arguments.get_text(0);
		float seconds = 0.0f;
		const auto found = std::ranges::find_if(mission.data->map->cinematics, [&](const formats::SecondMap::Cinematic& cinematic) { return to_lower(cinematic.name) == to_lower(name); });
		if (found == mission.data->map->cinematics.end()) return 0.0;
		for (const std::string& shot_name : found->shots)
		{
			const auto shot = std::ranges::find(mission.data->map->shots, shot_name, &formats::SecondMap::Shot::name);
			if (shot != mission.data->map->shots.end() && !shot->times.empty()) seconds += std::clamp(shot->times.back().seconds, 0.0f, 600.0f);
		}
		mission.cinematic = {.name = found->name, .first_tick = mission.now, .end_tick = mission.now + uint64_t(seconds * float(sim::ticks_per_second))};
		return show(mission, {.kind = Kind::Cinematic, .name = found->name});
	}},
	{"SetCameraLookAt", [](Mission& mission, const Arguments& arguments) { return look_at(mission, to_vec2({arguments.get_float(0), arguments.get_float(1)}), arguments.get_bool(2)); }},
	{"SetCameraLookAtArea", [](Mission& mission, const Arguments& arguments) { return look_at(mission, mission.find_area_center(arguments.get_text(0)), arguments.get_bool(1)); }},
	{"SetCameraHeading", [](Mission& mission, const Arguments& arguments) { return arguments.get_bool(1) ? 0.0 : show(mission, {.kind = Kind::Heading, .numbers = {double(arguments.get_float(0))}}); }},
	{"SetCameraDistanceFraction", [](Mission& mission, const Arguments& arguments) { return arguments.get_bool(1) ? 0.0 : show(mission, {.kind = Kind::Distance, .numbers = {double(arguments.get_float(0))}}); }},
	{"PlaceFlare", [](Mission& mission, const Arguments& arguments)
	{
		if (arguments.get_int(3) == int32_t(mission.data->human) || arguments.get_int(3) == 0) mission.add_event({.kind = Kind::Reveal, .numbers = {double(arguments.get_float(0)), double(arguments.get_float(1)), double(arguments.get_int(2))}});
		return 0.0;
	}},
	{"FlareMiniMap", [](Mission& mission, const Arguments& arguments)
	{
		constexpr double flare_seconds = 10.0;
		return arguments.get_int(0) == int32_t(mission.data->human) ? show(mission, {.kind = Kind::Flare, .numbers = {double(arguments.get_float(1)), double(arguments.get_float(2)), flare_seconds}}) : 0.0;
	}},
	{"FlareMiniMapForDuration", [](Mission& mission, const Arguments& arguments) { return arguments.get_int(0) == int32_t(mission.data->human) ? show(mission, {.kind = Kind::Flare, .numbers = {double(arguments.get_float(1)), double(arguments.get_float(2)), double(arguments.get_float(3))}}) : 0.0; }},
	{"CarveShroudCircle", [](Mission& mission, const Arguments& arguments)
	{
		const int32_t player = arguments.get_int(0);
		return player == 0 || player == int32_t(mission.data->human) ? show(mission, {.kind = Kind::Reveal, .numbers = {double(arguments.get_float(1)), double(arguments.get_float(2)), double(arguments.get_int(3))}}) : 0.0;
	}},
	{"CarveShroudArea", [](Mission& mission, const Arguments& arguments)
	{
		const int32_t player = arguments.get_int(0);
		return player == 0 || player == int32_t(mission.data->human) ? show(mission, {.kind = Kind::RevealArea, .name = arguments.get_text(1)}) : 0.0;
	}},
	{"CarveShroudOverTerritory", [](Mission& mission, const Arguments& arguments)
	{
		const int32_t player = arguments.get_int(0);
		return player == 0 || player == int32_t(mission.data->human) ? show(mission, {.kind = Kind::RevealTerritory, .name = arguments.get_text(1)}) : 0.0;
	}},
	{"LiftShroudForPlayer", [](Mission& mission, const Arguments& arguments) { return arguments.get_int(0) == int32_t(mission.data->human) ? show(mission, {.kind = Kind::RevealAll}) : 0.0; }},
	{"ToggleFogOfWar", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Fog, .numbers = {arguments.get_bool(0) ? 1.0 : 0.0}}); }},
	{"AlertPlayer", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::Alert}); }},
	{"PlayVoiceOver", [](Mission& mission, const Arguments& arguments) { return play(mission, arguments, Kind::Voice); }},
	{"PlayUnpausableVoiceOver", [](Mission& mission, const Arguments& arguments) { return play(mission, arguments, Kind::Voice); }},
	{"StartPlayingSound", [](Mission& mission, const Arguments& arguments) { return play(mission, arguments, Kind::Sound); }},
	{"StopSound", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::StopSounds}); }},
	{"StopAllScriptSounds", [](Mission& mission, const Arguments&) { return show(mission, {.kind = Kind::StopSounds}); }},
	{"PlayLoopingMusic", [](Mission& mission, const Arguments& arguments) { return play(mission, arguments, Kind::Music); }},
	{"PlayOneShotMusic", [](Mission& mission, const Arguments& arguments) { return play(mission, arguments, Kind::Music); }},
	{"PlayBink", [](Mission& mission, const Arguments& arguments) { return play(mission, arguments, Kind::Movie); }},
	{"SetCurrentTimeOfDay", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::TimeOfDay, .numbers = {double(arguments.get_int(0))}}); }},
	{"SetCurrentMonth", [](Mission& mission, const Arguments& arguments) { return show(mission, {.kind = Kind::Month, .numbers = {double(arguments.get_int(0))}}); }},
};

// Waiting is up to the program. The rest is about what our game leaves out: crowns, war plans, the picture in the picture, the weather, proposals of people to
// computers, and pointing at parts of the interface.
const std::set<std::string_view> MissionFunctions::ignored{
	"DoDelay", "DoDelayUntilCinematicTime", "DoDelayUntilCinematicFinished", "DebugOutputString", "SetAllowLeaderForCrown", "PlayerWhoHasCrown", "AwardCrown", "RemoveCrownPowerForOnePlayer", "SetAIWarplansEnabled", "SetAIDiplomacyEnabled",
	"SetAITauntsEnabled", "DisableCitizenManager", "PIPSetBookmarkLocation", "PIPSetBookmarkUnit", "PIPViewBookmark", "PIPCycleMode", "PIPEnable", "SetMaxEpochUI", "SetPlayerToCinematicOnly", "PauseCalendar", "PauseWeatherSystem",
	"SetSecondsPerYear", "ChangeToWeather", "ChangeToSkybox", "IsAllianceProposalWaiting", "RejectWaitingProposal", "AcceptWaitingProposal", "SetAllianceProposalDurationUntilWarIsDeclared", "SetAllianceProposalLOSState",
	"SetAllianceProposalBorderPermission", "SetAllianceProposalResourceRight", "SetAIInstantRallying", "GenerateAIBuildManagers", "ResetFogOfWar", "FlushFlares", "ShowMonthWidget", "SuppressTerritoryMessages", "SetDontPauseDuringEncyclopedia",
	"SetDontPauseDuringDiplomacy", "SetDontPauseDuringScenarioBriefing", "SetAllowObjectiveDialogInEncyclopedia", "IsObjectiveDialogBoxOpen", "ToggleStreamingMusic", "SetWarPlanDeleteEnabled", "SetWarPlanCopyEnabled",
	"SetWarPlanSendToAlliesEnabled", "SetInflationRate", "SetDeflationRate", "SetMaxBuyPrice", "SetMinSellPrice", "SetBuyPrice", "SetSellPrice",
	"GiveDefendBasePreference", "GiveAttackArmyPreference", "ReloadSelection", "StartLightningBoltAtLocation", "AttachEffectToPlayerAtLocation", "SetPopCapPerCityCenterForPlayer", "ChangeTerritoryCityName", "GetCurrentMonth", "IsUnitSabotaged"
};

CampaignMission::CampaignMission(std::shared_ptr<const MissionData> new_data) : data(std::move(new_data)), program(data->library, *this), random_state(data->seed * 2 + 1), objectives(data->objectives)
{}

CampaignMission::~CampaignMission() = default;

void CampaignMission::tick(sim::MissionControl& new_control)
{
	if (!error.empty()) return;
	control = &new_control;
	// as long as they would lie there
	constexpr uint64_t body_ticks = 5 * sim::ticks_per_second;
	std::erase_if(bodies, [&](const Body& body) { return body.tick + body_ticks < get_world().get_tick_count(); });
	now = get_world().get_tick_count();
	try
	{
		if (!has_started) start();
		for (Timer& timer : timers)
		{
			if (timer.is_running) timer.seconds = std::max(timer.seconds - seconds_per_tick, 0.0f);
		}
		program.tick(seconds_per_tick);
	}
	// the rest of the game goes on
	catch (const ScriptError& e)
	{
		error = e.what();
	}
	control = nullptr;
}

void CampaignMission::start()
{
	has_started = true;
	const formats::SecondMap& map = *data->map;
	const auto find_id = [&](uint32_t unit)
	{
		const auto id = data->units.find(unit);
		return id == data->units.end() ? std::nullopt : std::optional(id->second);
	};
	for (const formats::SecondMap::Name& name : map.unit_names)
	{
		if (const std::optional<EntityId> id = find_id(name.id)) units[to_lower(name.name)] = *id;
	}
	for (const formats::SecondMap::Group& group : map.groups)
	{
		std::vector<EntityId>& ids = groups[to_lower(group.name)];
		for (const uint32_t unit : group.units)
		{
			if (const std::optional<EntityId> id = find_id(unit)) ids.push_back(*id);
		}
	}
	for (const formats::SecondMap::Name& name : map.unit_titles)
	{
		if (const std::optional<EntityId> id = find_id(name.id)) add_event({.kind = Kind::UnitTitle, .text = {.key = name.name}, .numbers = {double(*id)}});
	}
	for (const formats::SecondMap::Name& name : map.territory_names) territories[to_lower(name.name)] = name.id;
	// the cell that is closest to the average, as that may be somewhere else
	struct Sum
	{
		uint64_t x = 0;
		uint64_t y = 0;
		uint64_t count = 0;
	};
	std::vector<Sum> sums(map.territory_count + 1);
	const auto visit = [&](const auto& function)
	{
		for (std::size_t i = 0; i < map.territories.size(); i++)
		{
			if (map.territories[i] >= 0) function(std::size_t(map.territories[i]), i % map.width, i / map.width);
		}
	};
	visit([&](std::size_t territory, uint64_t x, uint64_t y)
	{
		sums[territory].x += x;
		sums[territory].y += y;
		sums[territory].count++;
	});
	territory_centers.resize(sums.size());
	std::vector<uint64_t> distances(sums.size(), UINT64_MAX);
	visit([&](std::size_t territory, uint64_t x, uint64_t y)
	{
		const int64_t dx = int64_t(x) - int64_t(sums[territory].x / sums[territory].count);
		const int64_t dy = int64_t(y) - int64_t(sums[territory].y / sums[territory].count);
		const uint64_t distance = uint64_t(dx * dx + dy * dy);
		if (distance >= distances[territory]) return;
		distances[territory] = distance;
		territory_centers[territory] = Vec2{Fixed::from_int(int64_t(x)) + Fixed::from_ratio(1, 2), Fixed::from_int(int64_t(y)) + Fixed::from_ratio(1, 2)};
	});
	const std::size_t player_count = std::min(get_world().get_players().size(), map.diplomacy.size());
	for (std::size_t a = 1; a < player_count; a++)
	{
		for (std::size_t b = a + 1; b < player_count; b++)
		{
			if (map.diplomacy[a][b] == formats::SecondMap::Diplomacy::Allied) control->set_allies(PlayerId(a), PlayerId(b), true);
		}
	}
	for (const PlayerId computer : data->computers) control->set_active(computer, true);
	program.start();
	program.run_opening_action();
}

void CampaignMission::add_event(MissionEvent event)
{
	event.tick = now;
	if (events.size() < max_event_count) events.push_back(std::move(event));
}

double CampaignMission::call(const FunctionInfo& function, Arguments& arguments)
{
	// writes to its arguments, unlike the others
	if (function.name == "GetLocationOfSelection")
	{
		const std::vector<EntityId> ids = take_selection();
		Vec2 sum;
		for (const EntityId id : ids) sum += get_position(id);
		const float count = float(std::max<std::size_t>(ids.size(), 1));
		arguments.set_float(0, to_float(sum.x) / count);
		arguments.set_float(1, to_float(sum.y) / count);
		return 0.0;
	}
	if (const auto known = MissionFunctions::all.find(function.name); known != MissionFunctions::all.end()) return known->second(*this, arguments);
	if (!MissionFunctions::ignored.contains(function.name)) unsupported.emplace(function.name);
	return 0.0;
}

bool CampaignMission::has_cinematic_reached(float seconds) const
{
	return !cinematic || now >= cinematic->end_tick || float(now - cinematic->first_tick) * seconds_per_tick >= seconds;
}

bool CampaignMission::is_cinematic_finished() const
{
	return !cinematic || now >= cinematic->end_tick;
}

std::optional<CampaignMission::Showing> CampaignMission::get_cinematic(uint64_t tick) const
{
	return cinematic && tick < cinematic->end_tick ? cinematic : std::nullopt;
}

void CampaignMission::count_training(const sim::Entity& entity)
{
	trained[{entity.player, entity.type}]++;
}

void CampaignMission::count_kill(PlayerId player, const sim::Entity& victim)
{
	killed[{player, victim.player, victim.type}]++;
	bodies.push_back({.tick = now, .player = victim.player, .type = victim.type, .position = victim.position});
}

void CampaignMission::count_conversion(PlayerId player, const sim::Entity& entity)
{
	// not what the mission gives away itself
	if (!control) converted[{player, entity.player, entity.type}]++;
}

void CampaignMission::count_trade(PlayerId player, PlayerId other)
{
	trades[{player, other}] = now;
}

bool CampaignMission::is_captured(PlayerId player, EntityId building, PlayerId owner) const
{
	// Cities are what many missions are about. That the own ones can be lost for good is what others are about.
	return owner != data->human && owner != player && !uncapturable.contains(building);
}

uint64_t CampaignMission::get_hash() const
{
	sim::Hash hash;
	hash.add(program.get_hash());
	hash.add(random_state);
	for (const auto& [name, id] : units) hash.add(id);
	for (const auto& [name, ids] : groups)
	{
		hash.add(ids.size());
		for (const EntityId id : ids) hash.add(id);
	}
	for (const MissionObjective& objective : objectives) hash.add(uint64_t(objective.state));
	for (const Timer& timer : timers)
	{
		hash.add(uint64_t(std::bit_cast<uint32_t>(timer.seconds)));
		hash.add(uint64_t(timer.is_running));
	}
	for (const auto& [key, amount] : trained) hash.add(uint64_t(amount));
	for (const auto& [key, amount] : killed) hash.add(uint64_t(amount));
	for (const auto& [key, amount] : converted) hash.add(uint64_t(amount));
	for (const auto& [key, tick] : trades) hash.add(tick);
	hash.add(bodies.size());
	hash.add(events.size());
	return hash.get();
}

bool CampaignMission::is_there(EntityId id) const
{
	return id < get_world().get_entities().size() && get_world().get_entities()[id].is_alive;
}

std::optional<EntityId> CampaignMission::find_unit(std::string_view name) const
{
	const auto unit = units.find(to_lower(name));
	return unit == units.end() ? std::nullopt : std::optional(unit->second);
}

std::vector<EntityId> CampaignMission::get_group(std::string_view name) const
{
	const auto group = groups.find(to_lower(name));
	if (group == groups.end()) return {};
	std::vector<EntityId> ids = group->second;
	std::erase_if(ids, [&](EntityId id) { return !is_there(id); });
	return ids;
}

std::vector<EntityId> CampaignMission::take_selection()
{
	std::vector<EntityId> ids = std::exchange(selection, {});
	std::erase_if(ids, [&](EntityId id) { return !is_there(id); });
	return ids;
}

std::optional<uint32_t> CampaignMission::find_type(std::string_view name, PlayerId player) const
{
	const auto versions = data->types.find(to_lower(name));
	if (versions == data->types.end() || versions->second.empty()) return std::nullopt;
	// the newest one that the player could have
	const uint32_t epoch = get_world().get_players()[player].epoch;
	uint32_t type = versions->second.front().type;
	for (const MissionData::Version& version : versions->second)
	{
		if (version.epoch <= epoch) type = version.type;
	}
	return type;
}

const formats::SecondMap::Area* CampaignMission::find_area(std::string_view name) const
{
	const std::string wanted = to_lower(name);
	const auto area = std::ranges::find_if(data->map->areas, [&](const formats::SecondMap::Area& other) { return to_lower(other.name) == wanted; });
	return area == data->map->areas.end() ? nullptr : &*area;
}

std::optional<Vec2> CampaignMission::find_area_center(std::string_view name) const
{
	const formats::SecondMap::Area* const area = name.empty() ? nullptr : find_area(name);
	return area ? std::optional(to_vec2(area->center)) : std::nullopt;
}

std::optional<Vec2> CampaignMission::find_territory_center(std::string_view name) const
{
	const auto territory = territories.find(to_lower(name));
	return territory == territories.end() || territory->second >= territory_centers.size() ? std::nullopt : territory_centers[territory->second];
}

bool CampaignMission::is_in(const formats::SecondMap::Area& area, Vec2 position)
{
	const float x = to_float(position.x) - area.center[0];
	const float y = to_float(position.y) - area.center[1];
	if (area.is_circle) return x * x + y * y <= area.size[0] * area.size[0];
	const float cosine = std::cos(area.angle);
	const float sine = std::sin(area.angle);
	return std::abs(x * cosine + y * sine) <= area.size[0] && std::abs(y * cosine - x * sine) <= area.size[1];
}

bool CampaignMission::is_in_territory(std::string_view name, Vec2 position) const
{
	const auto territory = territories.find(to_lower(name));
	if (territory == territories.end() || position.x < Fixed() || position.y < Fixed()) return false;
	const uint64_t x = uint64_t(position.x.floor());
	const uint64_t y = uint64_t(position.y.floor());
	const formats::SecondMap& map = *data->map;
	return x < map.width && y < map.height && !map.territories.empty() && map.territories[y * map.width + x] == int32_t(territory->second);
}

bool CampaignMission::fits_mode(PlayerId owner, PlayerId player, int32_t mode) const
{
	const sim::World& world = get_world();
	switch (PlayerMode(mode))
	{
	case PlayerMode::Anybody: return true;
	case PlayerMode::Self: return owner == player;
	case PlayerMode::Allies: return owner != 0 && owner != player && world.are_friends(player, owner);
	case PlayerMode::SelfAndAllies: return owner == player || (owner != 0 && world.are_friends(player, owner));
	case PlayerMode::Enemies: return world.are_enemies(player, owner);
	case PlayerMode::NonSelf: return owner != 0 && owner != player;
	case PlayerMode::World: return owner == 0;
	case PlayerMode::NotTheWorld: return owner != 0;
	}
	return false;
}

std::vector<bool> CampaignMission::find_types(std::string_view name, bool is_attribute)
{
	const std::string wanted = to_lower(name);
	if (is_attribute)
	{
		const auto attribute = data->attributes.find(wanted);
		if (attribute != data->attributes.end())
		{
			// there is one more for what nobody knows
			std::vector<bool> types = attribute->second;
			types.resize(get_world().get_rules().types.size());
			return types;
		}
	}
	const auto versions = data->types.find(wanted);
	if (versions == data->types.end())
	{
		unsupported.emplace((is_attribute ? "attribute " : "type ") + std::string(name));
		return {};
	}
	std::vector<bool> types(get_world().get_rules().types.size());
	for (const MissionData::Version& version : versions->second) types[version.type] = true;
	return types;
}

Vec2 CampaignMission::get_position(EntityId id) const
{
	const std::span<const sim::Entity> entities = get_world().get_entities();
	return entities[entities[id].carrier.value_or(id)].position;
}

std::optional<EntityId> CampaignMission::create(PlayerId player, std::string_view type_name, bool is_special, Vec2 position, float angle, std::optional<EntityId> carrier)
{
	const std::optional<uint32_t> type = find_type(type_name, player);
	if (!type)
	{
		unsupported.emplace("type " + std::string(type_name));
		return std::nullopt;
	}
	// The same on every machine, no matter what the last digits of its cosine are.
	constexpr float steps = 4096.0f;
	const Vec2 facing = sim::normalize({Fixed::from_ratio(std::lround(std::cos(angle) * steps), int64_t(steps)), Fixed::from_ratio(std::lround(std::sin(angle) * steps), int64_t(steps))});
	const std::optional<EntityId> id = control->create(*type, player, position, facing);
	if (!id) return std::nullopt;
	if (carrier) control->put_inside(*id, *carrier);
	if (is_special) control->set_reserved(*id, true);
	return id;
}

MissionObjective* CampaignMission::find_objective(std::string_view name)
{
	const std::string wanted = to_lower(name);
	const auto objective = std::ranges::find_if(objectives, [&](const MissionObjective& other) { return to_lower(other.id) == wanted; });
	return objective == objectives.end() ? nullptr : &*objective;
}

void CampaignMission::set_state(std::string_view name, State state)
{
	MissionObjective* const objective = find_objective(name);
	if (!objective || objective->state == state) return;
	objective->state = state;
	add_event({.kind = Kind::Objective, .name = objective->id});
}

bool CampaignMission::sees_any(std::span<const EntityId> watchers, std::span<const EntityId> targets) const
{
	const std::span<const sim::Entity> entities = get_world().get_entities();
	return std::ranges::any_of(targets, [&](EntityId target)
	{
		return std::ranges::any_of(watchers, [&](EntityId watcher) { return entities[watcher].is_on_map() && sim::get_length(get_position(target) - entities[watcher].position) <= get_world().get_type(entities[watcher]).sight_range; });
	});
}

void CampaignMission::make_alliance(PlayerId a, PlayerId b)
{
	if (a == 0 || b == 0 || a == b) return;
	control->set_allies(a, b, true);
	add_event({.kind = Kind::Alliance, .numbers = {double(a), double(b)}});
}

uint32_t CampaignMission::get_random(uint32_t count)
{
	random_state = random_state * 1664525 + 1013904223;
	return count == 0 ? 0 : (random_state >> 8) % count;
}
} // namespace script
