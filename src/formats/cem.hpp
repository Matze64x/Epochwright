#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
using CemVector = std::array<float, 3>;

struct CemVertex
{
	CemVector position;
	// not always of unit length
	CemVector normal;
	std::array<float, 2> texture_coordinates;
};

struct CemMaterial
{
	// a range of triangles in the level of detail with the same index
	struct TriangleRange
	{
		uint32_t first;
		uint32_t count;
	};

	// "player color" marks what is tinted in the owner's color
	std::string name;
	// which image of the object's texture is used
	uint32_t texture_index;
	std::vector<TriangleRange> ranges;
	uint32_t first_vertex;
	uint32_t vertex_count;
	// what the artists used; the game takes the texture from its tables instead
	std::string texture_name;
};

// a pose: the model is animated by replacing all vertices
struct CemFrame
{
	float radius;
	std::vector<CemVertex> vertices;
	// one per attachment point of the model
	std::vector<CemVector> attachment_points;
	std::array<float, 16> transform;
	CemVector lower_bound;
	CemVector upper_bound;
};

// The game's models (see docs/formats/cem.md). Everything that refers to something else in it is within range.
struct CemModel
{
	std::string name;
	CemVector center;
	// Per level of detail, starting with the finest, three vertex indices per triangle. They count from the first vertex of
	// the material that the triangle belongs to.
	std::vector<std::vector<uint32_t>> levels;
	std::vector<CemMaterial> materials;
	std::vector<std::string> attachment_point_names;
	std::vector<CemFrame> frames;
	// parts that move on their own, such as rotors
	std::vector<CemModel> parts;
};

CemModel read_cem(std::span<const std::byte> data);
} // namespace formats
