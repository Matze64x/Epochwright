#include <algorithm>

#include "sim/world.hpp"

namespace sim
{
// the newest epoch whose research for the crown the player has done, plus one
uint32_t World::get_crown_level(PlayerId player, const Crown& crown) const
{
	uint32_t level = 0;
	for (const auto& [epoch, needed] : crown.research_by_epoch)
	{
		if (std::ranges::all_of(needed, [&](uint32_t research) { return players[player].research.contains(research); })) level = std::max(level, epoch + 1);
	}
	return level;
}

// nobody gets a crown for what they had from the start
void World::set_up_crowns()
{
	crown_states.resize(rules.crowns.size());
	for (std::size_t i = 0; i < rules.crowns.size(); i++)
	{
		for (std::size_t player = 1; player < players.size(); player++) crown_states[i].level = std::max(crown_states[i].level, get_crown_level(PlayerId(player), rules.crowns[i]));
	}
}

// Whoever is the first to have done all of it in a newer epoch gets the crown from who had it.
void World::update_crowns()
{
	for (std::size_t i = 0; i < rules.crowns.size(); i++)
	{
		const Crown& crown = rules.crowns[i];
		CrownState& state = crown_states[i];
		const auto take_away = [&]
		{
			if (state.holder == 0) return;
			players[state.holder].research.erase(crown.gift);
			for (const auto& [type, change] : rules.research[crown.gift].types) improve_type(state.holder, type);
			state.holder = 0;
		};
		if (players[state.holder].is_defeated) take_away();
		for (std::size_t player = 1; player < players.size(); player++)
		{
			const uint32_t level = get_crown_level(PlayerId(player), crown);
			if (level <= state.level || players[player].is_defeated) continue;
			state.level = level;
			if (state.holder == player) continue;
			take_away();
			state.holder = PlayerId(player);
			finish_research(state.holder, crown.gift);
		}
	}
}
} // namespace sim
