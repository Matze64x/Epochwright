#include <catch2/catch_test_macros.hpp>

#include "sim/fixed.hpp"

using sim::Fixed;
using sim::Vec2;

TEST_CASE("fixed-point numbers calculate exactly")
{
	CHECK(Fixed::from_ratio(3, 2) + Fixed::from_ratio(1, 4) == Fixed::from_ratio(7, 4));
	CHECK(Fixed::from_ratio(3, 2) * Fixed::from_int(-4) == Fixed::from_int(-6));
	CHECK(Fixed::from_int(-6) / Fixed::from_int(4) == Fixed::from_ratio(-3, 2));
	CHECK(Fixed::from_ratio(-1, 4).floor() == -1);
	CHECK(Fixed::from_ratio(7, 4).floor() == 1);
	CHECK(Fixed::from_ratio(1, 3) < Fixed::from_ratio(1, 2));
}

TEST_CASE("integer square roots are rounded down")
{
	CHECK(sim::integer_sqrt(0) == 0);
	CHECK(sim::integer_sqrt(15) == 3);
	CHECK(sim::integer_sqrt(16) == 4);
	CHECK(sim::integer_sqrt(UINT64_MAX) == UINT32_MAX);
	for (uint64_t root = 1; root < (uint64_t(1) << 32); root = root * 3 + 1)
	{
		CHECK(sim::integer_sqrt(root * root) == root);
		CHECK(sim::integer_sqrt(root * root - 1) == root - 1);
	}
}

TEST_CASE("vectors have a length and a direction")
{
	const Vec2 v{Fixed::from_int(-3), Fixed::from_int(4)};
	CHECK(sim::get_length(v) == Fixed::from_int(5));
	CHECK(sim::normalize(v) == Vec2{Fixed::from_ratio(-3, 5), Fixed::from_ratio(4, 5)});
	CHECK(sim::normalize(Vec2()) == Vec2());
	CHECK(sim::cross(v, sim::get_left(v)) == Fixed::from_int(25));
	CHECK(sim::dot(v, sim::get_left(v)) == Fixed());
}
