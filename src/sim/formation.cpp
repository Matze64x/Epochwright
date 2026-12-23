#include "sim/formation.hpp"

#include <algorithm>

namespace sim
{
namespace
{
Fixed get_gap(Formation::Spacing spacing)
{
	switch (spacing)
	{
	case Formation::Spacing::Tight: return Fixed::from_ratio(1, 10);
	case Formation::Spacing::Normal: return Fixed::from_ratio(1, 5);
	case Formation::Spacing::Loose: return Fixed::from_ratio(5, 4);
	}
	return Fixed();
}

uint32_t get_column_count(Formation::Shape shape, uint32_t count, uint32_t row)
{
	switch (shape)
	{
	case Formation::Shape::Box: return uint32_t(integer_sqrt(2 * uint64_t(count) - 1)) + 1;
	// one row as long as it isn't too wide
	case Formation::Shape::Line: return std::max((count + 2) / 3, std::min(count, 12u));
	case Formation::Shape::Column: return count <= 3 ? 1 : uint32_t(integer_sqrt(uint64_t(count) / 4)) + 1;
	case Formation::Shape::Wedge: return 2 * row + 1;
	}
	return 1;
}
} // namespace

std::vector<std::vector<Vec2>> make_formation(const NavGrid* grid, const FormationSettings& settings, const std::vector<Fixed>& radii)
{
	const uint32_t count = uint32_t(radii.size());
	const Fixed gap = get_gap(settings.formation.spacing);
	// obstacles can take most of the places
	const uint32_t max_row_count = 4 * (count / get_column_count(settings.formation.shape, count, 0) + 1) + 8;
	const Vec2 right = -get_left(settings.forward);
	std::vector<std::vector<Vec2>> rows;
	uint32_t found = 0;
	Fixed depth;
	Fixed last_radius;
	for (uint32_t row = 0; row < max_row_count && found < count; row++)
	{
		const uint32_t columns = std::min(get_column_count(settings.formation.shape, count, row), count - found);
		Fixed radius;
		for (uint32_t i = 0; i < columns; i++) radius = std::max(radius, radii[found + i]);
		const Fixed spacing = radius * Fixed::from_int(2) + gap;
		if (row > 0) depth += last_radius + radius + gap;
		last_radius = radius;
		std::vector<Vec2> places;
		for (uint32_t column = 0; column < columns; column++)
		{
			const Fixed sideways = spacing * Fixed::from_ratio(int64_t(columns) - 1 - 2 * int64_t(column), 2);
			const Vec2 place = settings.goal + right * sideways - settings.forward * depth;
			if (!grid || grid->has_free_line(settings.goal, place, Fixed(), settings.kind)) places.push_back(place);
		}
		found += uint32_t(places.size());
		if (!places.empty()) rows.push_back(std::move(places));
	}
	return rows;
}
} // namespace sim
