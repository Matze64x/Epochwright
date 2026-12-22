#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/nav_grid.hpp"
#include "sim/path_search.hpp"
#include "sim/test_map.hpp"

using sim::CellIndex;
using sim::Fixed;
using sim::Terrain;

namespace
{
sim::NavGrid make_grid(const std::vector<std::string_view>& rows)
{
	return sim::World(make_setup(rows)).get_grid();
}
} // namespace

TEST_CASE("areas are what is connected")
{
	const sim::NavGrid grid = make_grid({
		"..#..",
		"..#..",
		".#~~~",
		"#~~#.",
		"~~~. "
	});
	const auto get_area = [&](uint32_t x, uint32_t y) { return grid.get_area(grid.get_index(x, y)); };
	CHECK(get_area(0, 4) == get_area(0, 2));
	CHECK(get_area(0, 4) != get_area(3, 4));
	CHECK(get_area(0, 0) == get_area(4, 2));
	CHECK(get_area(0, 0) != get_area(0, 4));
	// diagonal neighbors alone are not connected
	CHECK(get_area(3, 0) != get_area(4, 1));
	CHECK(get_area(2, 4) == sim::NavGrid::no_area);
	CHECK(get_area(4, 0) == sim::NavGrid::no_area);
	CHECK(grid.find_closest_in_area(at(4, 3), get_area(0, 4)) == grid.get_index(1, 3));
	CHECK(grid.find_closest_of_kind(at(4, 4), Terrain::Water) == grid.get_index(4, 2));
	CHECK(!grid.find_closest_in_area(at(0, 0), 99));
}

TEST_CASE("lines are free if no obstacle is on them")
{
	const sim::NavGrid grid = make_grid({
		".....",
		".....",
		"..#..",
		".....",
		"....."
	});
	const Fixed radius = Fixed::from_ratio(1, 4);
	CHECK(grid.has_free_line(at(0, 0), at(4, 0), radius, Terrain::Land));
	CHECK(grid.has_free_line(at(0, 1), at(4, 1), radius, Terrain::Land));
	CHECK(!grid.has_free_line(at(0, 2), at(4, 2), radius, Terrain::Land));
	CHECK(!grid.has_free_line(at(0, 0), at(4, 4), radius, Terrain::Land));
	CHECK(!grid.has_free_line(at(4, 0), at(0, 4), radius, Terrain::Land));
	// the center passes the corner, but the side doesn't
	CHECK(grid.has_free_line(at(1, 0), at(3, 2), Fixed(), Terrain::Land) == false);
	CHECK(grid.has_free_line(at(2, 0), at(4, 2), radius, Terrain::Land));
	CHECK(!grid.has_free_line(at(0, 0), at(5, 0), radius, Terrain::Land));
	CHECK(!grid.has_free_line(at(0, 0), at(1, 0), radius, Terrain::Water));
}

TEST_CASE("paths lead around obstacles")
{
	const sim::NavGrid grid = make_grid({
		".....",
		".###.",
		"...#.",
		"##.#.",
		"....."
	});
	sim::PathSearch search;
	const CellIndex goal = grid.get_index(4, 4);
	const std::vector<CellIndex> starts{grid.get_index(1, 2), grid.get_index(0, 0), grid.get_index(4, 4)};
	search.run(grid, goal, starts);
	CHECK(search.get_path(goal).empty());
	const std::vector<CellIndex> around_the_top{grid.get_index(0, 2), grid.get_index(0, 3), grid.get_index(0, 4), grid.get_index(1, 4), grid.get_index(2, 4), grid.get_index(3, 4), goal};
	CHECK(search.get_path(starts[0]) == around_the_top);
	const std::vector<CellIndex> path = search.get_path(starts[1]);
	REQUIRE(path.size() == 8);
	CHECK(path.front() == grid.get_index(1, 0));
	CHECK(path.back() == goal);
	// a second search doesn't see the results of the first one
	search.run(grid, starts[0], std::vector<CellIndex>{grid.get_index(0, 2)});
	CHECK(search.get_path(grid.get_index(0, 2)) == std::vector<CellIndex>{starts[0]});
	CHECK(search.get_path(goal).empty());
}
