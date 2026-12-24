#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/sst.hpp"

namespace formats
{
using NifVector = std::array<float, 3>;
// w, x, y, z
using NifQuaternion = std::array<float, 4>;

// scales, then rotates, then moves
struct NifTransform
{
	NifVector translation{};
	// row by row
	std::array<float, 9> rotation{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
	float scale = 1.0f;
};

struct NifMesh
{
	struct Weight
	{
		uint32_t vertex;
		float weight;
	};
	struct Bone
	{
		uint32_t node;
		// from the mesh to the bone, both in the pose in which the mesh was made
		NifTransform transform;
		std::vector<Weight> weights;
	};

	std::vector<NifVector> positions;
	// as many as positions; zero if the file has none
	std::vector<NifVector> normals;
	// as many as positions, the origin is at the image's top left; zero if the file has none
	std::vector<std::array<float, 2>> texture_coordinates;
	// three per triangle
	std::vector<uint32_t> indices;
	// if there are any, they move the vertices instead of the mesh's node
	std::vector<Bone> bones;
};

struct NifNode
{
	std::string name;
	// comes before this node
	std::optional<uint32_t> parent;
	NifTransform transform;
	std::optional<uint32_t> mesh;
	// file name of the texture; empty if there is none
	std::string texture;
	bool is_hidden = false;
	bool is_transparent = false;
	// always turns towards the viewer
	bool is_billboard = false;
	// which level of detail it belongs to; the finest is 0
	uint32_t detail_level = 0;
	// what the artists wrote about it, such as "AnimatedTextureSetName = <name>"
	std::vector<std::string> notes;
};

// Models of the second game, which its engine Gamebryo stores as NIF files (see docs/formats/nif.md). Everything that refers to
// something else in it is within range. Particles are left out.
struct NifModel
{
	std::vector<NifNode> nodes;
	std::vector<NifMesh> meshes;
};

// How a node moves. Between two keys, values change evenly; what has no keys stays as it is in the model.
struct NifTrack
{
	template<class T>
	struct Key
	{
		// in seconds, never less than that of the key before
		float time;
		T value;
	};

	std::string node_name;
	std::vector<Key<NifQuaternion>> rotations;
	std::vector<Key<NifVector>> translations;
	std::vector<Key<float>> scales;
};

struct NifAnimation
{
	struct Event
	{
		float time;
		std::string text;
	};

	std::string name;
	// in seconds
	float start = 0.0f;
	float end = 0.0f;
	std::vector<NifTrack> tracks;
	// "start" and "end" are among them
	std::vector<Event> events;
};

NifModel read_nif_model(std::span<const std::byte> data);
// animations have files of their own, usually with one in each
std::vector<NifAnimation> read_nif_animations(std::span<const std::byte> data);
// Textures are NIF files with nothing but an image, starting with the largest mip level. Every level has one image.
SstTexture read_nif_texture(std::span<const std::byte> data);
// the largest mip level of a texture in a player's color, which is a file with only the parts that change
PixelImage read_patched_nif_texture(std::span<const std::byte> data, std::span<const std::byte> patch);
} // namespace formats
