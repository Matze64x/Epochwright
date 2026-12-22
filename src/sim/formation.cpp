#include "sim/formation.hpp"

#include <algorithm>

namespace sim
{
std::vector<std::vector<Vec2>> make_formation(const NavGrid& grid, const FormationSettings& settings)
{
	// twice as wide as deep
	const uint32_t column_count = uint32_t(integer_sqrt(2 * uint64_t(settings.count) - 1)) + 1;
	// obstacles can take most of the places
	const uint32_t max_row_count = 4 * (settings.count / column_count + 1) + 8;
	const Vec2 right = -get_left(settings.forward);
	std::vector<std::vector<Vec2>> rows;
	uint32_t found = 0;
	for (uint32_t row = 0; row < max_row_count && found < settings.count; row++)
	{
		const uint32_t columns = std::min(column_count, settings.count - found);
		std::vector<Vec2> places;
		for (uint32_t column = 0; column < columns; column++)
		{
			const Fixed sideways = settings.spacing * Fixed::from_ratio(int64_t(columns) - 1 - 2 * int64_t(column), 2);
			const Vec2 place = settings.goal + right * sideways - settings.forward * (settings.spacing * Fixed::from_int(row));
			if (grid.has_free_line(settings.goal, place, settings.radius, settings.kind)) places.push_back(place);
		}
		found += uint32_t(places.size());
		if (!places.empty()) rows.push_back(std::move(places));
	}
	return rows;
}
} // namespace sim
