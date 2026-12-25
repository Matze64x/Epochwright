#include "app/team_places.hpp"

#include <algorithm>
#include <numeric>
#include <optional>
#include <random>
#include <utility>

namespace app
{
bool has_allies(std::span<const uint32_t> teams)
{
	return std::ranges::any_of(teams, [&](uint32_t team) { return std::ranges::count(teams, team) > 1; });
}

std::vector<std::size_t> find_team_places(std::span<const std::array<int64_t, 2>> places, std::span<const uint32_t> teams, uint32_t seed)
{
	int64_t ally_pairs = 0;
	int64_t enemy_pairs = 0;
	for (std::size_t i = 0; i < teams.size(); i++)
	{
		for (std::size_t j = i + 1; j < teams.size(); j++) (teams[i] == teams[j] ? ally_pairs : enemy_pairs)++;
	}
	// the average square of the distance between allies, minus a part of that between enemies; multiplied so that nothing is divided
	constexpr int64_t weight_of_allies = 4;
	const auto get_cost = [&](const std::vector<std::size_t>& chosen)
	{
		int64_t allies = 0;
		int64_t enemies = 0;
		for (std::size_t i = 0; i < teams.size(); i++)
		{
			for (std::size_t j = i + 1; j < teams.size(); j++)
			{
				const int64_t x = places[chosen[i]][0] - places[chosen[j]][0];
				const int64_t y = places[chosen[i]][1] - places[chosen[j]][1];
				(teams[i] == teams[j] ? allies : enemies) += x * x + y * y;
			}
		}
		return weight_of_allies * allies * std::max<int64_t>(enemy_pairs, 1) - enemies * std::max<int64_t>(ally_pairs, 1);
	};
	// Exchanges places as long as that makes it better, from several random beginnings. The first ones are those of the players, the others stay empty.
	constexpr int attempt_count = 30;
	std::mt19937 random(seed);
	std::vector<std::size_t> best;
	std::optional<int64_t> best_cost;
	for (int attempt = 0; attempt < attempt_count; attempt++)
	{
		std::vector<std::size_t> chosen(places.size());
		std::iota(chosen.begin(), chosen.end(), std::size_t(0));
		// std::shuffle() differs between libraries
		for (std::size_t i = chosen.size(); i > 1; i--) std::swap(chosen[i - 1], chosen[random() % i]);
		int64_t cost = get_cost(chosen);
		for (bool is_better = true; is_better;)
		{
			is_better = false;
			for (std::size_t i = 0; i < teams.size(); i++)
			{
				for (std::size_t j = i + 1; j < chosen.size(); j++)
				{
					std::swap(chosen[i], chosen[j]);
					const int64_t new_cost = get_cost(chosen);
					if (new_cost < cost)
					{
						cost = new_cost;
						is_better = true;
					}
					else std::swap(chosen[i], chosen[j]);
				}
			}
		}
		if (best_cost && cost >= *best_cost) continue;
		best_cost = cost;
		best = std::move(chosen);
	}
	best.resize(teams.size());
	return best;
}
} // namespace app
