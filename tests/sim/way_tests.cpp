#include <algorithm>
#include <cmath>
#include <random>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::EntityId;
using sim::Fixed;
using sim::NavGrid;
using sim::Vec2;
using sim::World;

namespace
{
constexpr uint32_t size = 48;

double to_double(Fixed value)
{
	return double(value.get_raw()) / double(1 << Fixed::fraction_bits);
}

double get_distance(Vec2 a, Vec2 b)
{
	return std::hypot(to_double(a.x - b.x), to_double(a.y - b.y));
}

// The shortest way in straight lines between the centers of cells, of which only those at the corners of obstacles matter.
double find_shortest(const NavGrid& grid, Vec2 start, Vec2 goal, Fixed radius)
{
	std::vector<Vec2> points{start, goal};
	const auto is_free = [&](int64_t x, int64_t y) { return grid.is_free(x, y, sim::Terrain::Land); };
	for (int64_t y = 0; y < size; y++)
	{
		for (int64_t x = 0; x < size; x++)
		{
			bool is_corner = false;
			for (const auto& [dx, dy] : {std::pair(1, 1), std::pair(1, -1), std::pair(-1, 1), std::pair(-1, -1)}) is_corner = is_corner || (!is_free(x + dx, y + dy) && is_free(x + dx, y) && is_free(x, y + dy));
			if (is_corner && is_free(x, y)) points.push_back(at(x, y));
		}
	}
	std::vector<double> distances(points.size(), 1e9);
	std::vector<bool> is_done(points.size());
	distances[0] = 0.0;
	while (true)
	{
		std::size_t best = points.size();
		for (std::size_t i = 0; i < points.size(); i++)
		{
			if (!is_done[i] && (best == points.size() || distances[i] < distances[best])) best = i;
		}
		if (best == points.size() || best == 1 || distances[best] >= 1e9) return distances[1];
		is_done[best] = true;
		for (std::size_t i = 0; i < points.size(); i++)
		{
			const double distance = distances[best] + get_distance(points[best], points[i]);
			if (!is_done[i] && distance < distances[i] && grid.has_free_line(points[best], points[i], radius, sim::Terrain::Land)) distances[i] = distance;
		}
	}
}
} // namespace

TEST_CASE("ways are hardly longer than the shortest ones")
{
	std::mt19937 random(5);
	double total = 0.0;
	double worst = 0.0;
	int count = 0;
	int late_count = 0;
	for (int round = 0; round < 60; round++)
	{
		sim::Setup setup = make_empty_setup(size);
		sim::EntityType building = obstacle_type;
		building.size = 3 + uint32_t(random() % 6);
		setup.rules.types.push_back(building);
		const uint32_t block = uint32_t(setup.rules.types.size()) - 1;
		for (int i = 0; i < 14; i++) add_entity(setup, block, at(4 + random() % (size - 8), 4 + random() % (size - 8)), 0);
		for (int i = 0; i < 40; i++) add_entity(setup, obstacle, at(random() % size, random() % size), 0);
		const Vec2 start = at(1 + random() % 6, 1 + random() % (size - 2));
		const Vec2 goal = at(size - 2 - random() % 6, 1 + random() % (size - 2));
		const EntityId unit = add_entity(setup, walker, start);
		World world(setup);
		const NavGrid& grid = world.get_grid();
		if (!grid.is_free(*grid.find_cell(start)) || !grid.is_free(*grid.find_cell(goal)) || grid.get_area(*grid.find_cell(start)) != grid.get_area(*grid.find_cell(goal))) continue;
		const double shortest = find_shortest(grid, start, goal, walker_type.radius);
		if (shortest >= 1e9) continue;
		world.tick(std::vector<sim::Command>{sim::MoveCommand{.player = 1, .entities = {unit}, .target = goal}});
		double walked = get_distance(start, world.get_entities()[unit].position);
		for (int i = 0; i < 3000 && world.get_entities()[unit].is_moving; i++)
		{
			const Vec2 before = world.get_entities()[unit].position;
			world.tick({});
			walked += get_distance(before, world.get_entities()[unit].position);
		}
		if (get_distance(goal, world.get_entities()[unit].position) > 1.0) late_count++;
		const double part = walked / shortest;
		total += part;
		worst = std::max(worst, part);
		count++;
	}
	CHECK(late_count == 0);
	REQUIRE(count > 30);
	CHECK(total / count < 1.02);
	CHECK(worst < 1.06);
}
