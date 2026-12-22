#pragma once

#include <compare>
#include <cstdint>

namespace sim
{
// A number with 16 fractional bits. The simulation uses no floating point, whose results differ between compilers and
// machines. Products of coordinates on the largest maps are far from overflowing.
class Fixed
{
public:
	static constexpr int fraction_bits = 16;

	constexpr Fixed() = default;
	static constexpr Fixed from_raw(int64_t raw) { return Fixed(raw); }
	static constexpr Fixed from_int(int64_t value) { return Fixed(value << fraction_bits); }
	static constexpr Fixed from_ratio(int64_t numerator, int64_t denominator) { return Fixed((numerator << fraction_bits) / denominator); }

	constexpr int64_t get_raw() const { return raw; }
	// rounds towards negative infinity
	constexpr int64_t floor() const { return raw >> fraction_bits; }

	constexpr Fixed operator-() const { return Fixed(-raw); }
	constexpr Fixed operator+(Fixed other) const { return Fixed(raw + other.raw); }
	constexpr Fixed operator-(Fixed other) const { return Fixed(raw - other.raw); }
	constexpr Fixed operator*(Fixed other) const { return Fixed((raw * other.raw) >> fraction_bits); }
	constexpr Fixed operator/(Fixed other) const { return Fixed((raw << fraction_bits) / other.raw); }
	constexpr Fixed& operator+=(Fixed other) { return *this = *this + other; }
	constexpr Fixed& operator-=(Fixed other) { return *this = *this - other; }
	constexpr auto operator<=>(const Fixed&) const = default;

private:
	explicit constexpr Fixed(int64_t raw) : raw(raw) {}

	int64_t raw = 0;
};

// rounded down
constexpr uint64_t integer_sqrt(uint64_t value)
{
	uint64_t result = 0;
	for (uint64_t bit = uint64_t(1) << 62; bit != 0; bit >>= 2)
	{
		if (value >= result + bit)
		{
			value -= result + bit;
			result = (result >> 1) + bit;
		}
		else result >>= 1;
	}
	return result;
}

struct Vec2
{
	Fixed x;
	Fixed y;

	constexpr Vec2 operator-() const { return {-x, -y}; }
	constexpr Vec2 operator+(Vec2 other) const { return {x + other.x, y + other.y}; }
	constexpr Vec2 operator-(Vec2 other) const { return {x - other.x, y - other.y}; }
	constexpr Vec2 operator*(Fixed factor) const { return {x * factor, y * factor}; }
	constexpr Vec2& operator+=(Vec2 other) { return *this = *this + other; }
	constexpr bool operator==(const Vec2&) const = default;
};

constexpr Fixed dot(Vec2 a, Vec2 b)
{
	return a.x * b.x + a.y * b.y;
}

// positive if b is to the left of a
constexpr Fixed cross(Vec2 a, Vec2 b)
{
	return a.x * b.y - a.y * b.x;
}

// a quarter turn to the left
constexpr Vec2 get_left(Vec2 v)
{
	return {-v.y, v.x};
}

constexpr Fixed get_length(Vec2 v)
{
	return Fixed::from_raw(int64_t(integer_sqrt(uint64_t(v.x.get_raw() * v.x.get_raw() + v.y.get_raw() * v.y.get_raw()))));
}

// zero stays zero
constexpr Vec2 normalize(Vec2 v)
{
	const Fixed length = get_length(v);
	if (length == Fixed()) return {};
	return {v.x / length, v.y / length};
}
} // namespace sim
