#include "app/citizen_assignment.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace app
{
std::optional<sim::InteractCommand> assign_citizen(const sim::World& world, sim::PlayerId player, sim::Resource resource, const std::function<bool(const sim::Entity&)>& is_known, const std::vector<sim::InteractCommand>& sent)
{
	const std::span<const sim::Entity> entities = world.get_entities();
	std::vector<sim::EntityId> sources;
	std::vector<sim::EntityId> storages;
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		const sim::Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.ticks_to_build > 0) continue;
		const sim::EntityType& type = world.get_type(entity);
		if (type.resource == resource && type.medium == sim::Medium::Land && (entity.player == player || entity.player == 0) && is_known(entity)) sources.push_back(id);
		if (entity.player == player && type.is_building && type.accepts[std::size_t(resource)]) storages.push_back(id);
	}
	if (sources.empty() || storages.empty()) return std::nullopt;

	// what they do now; the last ones have nothing to do
	std::array<std::vector<sim::EntityId>, sim::resource_count + 1> citizens;
	for (sim::EntityId id = 0; id < entities.size(); id++)
	{
		const sim::Entity& entity = entities[id];
		if (!entity.is_on_map() || entity.player != player || std::ranges::any_of(sent, [&](const sim::InteractCommand& command) { return command.entities[0] == id; })) continue;
		const sim::EntityType& type = world.get_type(entity);
		if (!type.is_worker || type.medium != sim::Medium::Land) continue;
		if (entity.order == sim::Order::Idle && entity.orders.empty()) citizens.back().push_back(id);
		else if (entity.order == sim::Order::Gather && entity.target < entities.size())
		{
			const std::optional<sim::Resource> work = world.get_type(entities[entity.target]).resource;
			if (work && work != resource) citizens[std::size_t(*work)].push_back(id);
		}
	}
	const std::vector<sim::EntityId>& candidates = !citizens.back().empty() ? citizens.back() : *std::ranges::max_element(citizens, {}, &std::vector<sim::EntityId>::size);

	// everybody carries it many times, but only walks there once
	constexpr sim::Fixed weight_of_way_back = sim::Fixed::from_int(3);
	std::vector<std::pair<sim::Fixed, sim::EntityId>> places;
	for (const sim::EntityId source : sources)
	{
		const uint32_t max_workers = world.get_type(entities[source]).max_workers;
		if (max_workers > 0 && std::ranges::count(sent, source, &sim::InteractCommand::target) >= int64_t(max_workers)) continue;
		const auto get_distance = [&](sim::EntityId storage) { return sim::get_length(entities[storage].position - entities[source].position); };
		places.emplace_back(get_distance(*std::ranges::min_element(storages, {}, get_distance)) * weight_of_way_back, source);
	}
	struct Choice
	{
		sim::Fixed way;
		sim::EntityId citizen;
		sim::EntityId source;
	};
	std::optional<Choice> best;
	for (const sim::EntityId citizen : candidates)
	{
		for (const auto& [way_back, source] : places)
		{
			const sim::Fixed way = way_back + sim::get_length(entities[source].position - entities[citizen].position);
			if ((best && way >= best->way) || !world.has_room_for_worker(source, citizen) || !world.can_reach(entities[citizen], entities[source])) continue;
			best = Choice{.way = way, .citizen = citizen, .source = source};
		}
	}
	if (!best) return std::nullopt;
	return sim::InteractCommand{.player = player, .entities = {best->citizen}, .target = best->source};
}
} // namespace app
