#include "app/nif_converter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "formats/ddf.hpp"

namespace app
{
namespace
{
// no state of the game is longer
constexpr float max_seconds = 60.0f;

glm::mat4 make_matrix(const glm::vec3& translation, const glm::mat3& rotation, float scale)
{
	glm::mat4 matrix(rotation * scale);
	matrix[3] = glm::vec4(translation, 1.0f);
	return matrix;
}

glm::mat3 get_rotation(const formats::NifTransform& transform)
{
	return glm::transpose(glm::make_mat3(transform.rotation.data()));
}

glm::mat4 make_matrix(const formats::NifTransform& transform)
{
	return make_matrix(glm::make_vec3(transform.translation.data()), get_rotation(transform), transform.scale);
}

glm::quat to_quaternion(const formats::NifQuaternion& value)
{
	const glm::quat quaternion(value[0], value[1], value[2], value[3]);
	const float length = glm::length(quaternion);
	return length > 0.0f ? quaternion / length : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
}

glm::quat mix(const formats::NifQuaternion& a, const formats::NifQuaternion& b, float position)
{
	return glm::slerp(to_quaternion(a), to_quaternion(b), position);
}

glm::vec3 mix(const formats::NifVector& a, const formats::NifVector& b, float position)
{
	return glm::mix(glm::make_vec3(a.data()), glm::make_vec3(b.data()), position);
}

float mix(float a, float b, float position)
{
	return std::lerp(a, b, position);
}

// the value at that time, or the default if there are no keys
template<class T, class Result>
Result evaluate(const std::vector<formats::NifTrack::Key<T>>& keys, float time, Result default_value)
{
	if (keys.empty()) return default_value;
	const auto next = std::ranges::upper_bound(keys, time, {}, &formats::NifTrack::Key<T>::time);
	if (next == keys.begin()) return mix(next->value, next->value, 0.0f);
	const auto previous = next - 1;
	if (next == keys.end()) return mix(previous->value, previous->value, 0.0f);
	return mix(previous->value, next->value, (time - previous->time) / (next->time - previous->time));
}

// a node with a mesh that is drawn
struct Part
{
	uint32_t node;
	const formats::NifMesh* mesh;
	uint32_t first_vertex;
};

class Converter
{
public:
	explicit Converter(const formats::NifModel& nif) : nif(nif) {}

	ConvertedNif convert(std::span<const NifState> states)
	{
		find_parts();
		find_points();
		converted.model.levels.emplace_back();
		add_materials();
		for (const NifState& state : states)
		{
			const float seconds = std::clamp(state.animation.end - state.animation.start, 0.0f, max_seconds);
			const uint32_t frame_count = std::max(uint32_t(std::lround(seconds * converted_frames_per_second)), 1u);
			converted.states.push_back({.name = state.name, .first_frame = uint32_t(converted.model.frames.size()), .frame_count = frame_count});
			const std::vector<const formats::NifTrack*> tracks = find_tracks(state.animation);
			const std::vector<bool> is_hidden = find_hidden(state.hidden_nodes);
			// the last frame leads to the first one again
			for (uint32_t i = 0; i < frame_count; i++) add_frame(tracks, is_hidden, state.animation.start + seconds * float(i) / float(frame_count));
		}
		if (states.empty()) add_frame(std::vector<const formats::NifTrack*>(nif.nodes.size()), std::vector<bool>(nif.nodes.size()), 0.0f);
		return std::move(converted);
	}

private:
	const formats::NifModel& nif;
	ConvertedNif converted;
	std::vector<Part> parts;
	// the nodes of those that effects need
	std::vector<uint32_t> points;
	uint32_t vertex_count = 0;

	// those and everything below them
	std::vector<bool> find_hidden(std::span<const std::string> names) const
	{
		std::vector<bool> is_hidden(nif.nodes.size());
		for (std::size_t i = 0; i < nif.nodes.size(); i++)
		{
			const formats::NifNode& node = nif.nodes[i];
			is_hidden[i] = (node.parent && is_hidden[*node.parent]) || std::ranges::any_of(names, [&](const std::string& name) { return formats::is_same_name(name, node.name); });
		}
		return is_hidden;
	}

	void find_parts()
	{
		std::vector<bool> is_hidden(nif.nodes.size());
		for (std::size_t i = 0; i < nif.nodes.size(); i++)
		{
			const formats::NifNode& node = nif.nodes[i];
			is_hidden[i] = node.is_hidden || (node.parent && is_hidden[*node.parent]);
			if (is_hidden[i] || !node.mesh || node.detail_level > 0) continue;
			const formats::NifMesh& mesh = nif.meshes[*node.mesh];
			if (mesh.indices.empty()) continue;
			parts.push_back(Part{uint32_t(i), &mesh, vertex_count});
			vertex_count += uint32_t(mesh.positions.size());
		}
	}

	// the names that the first game has for them
	void find_points()
	{
		constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kinds{{{"tag_muzzle", "weapon_mount"}, {"tag_fire", "fire"}, {"tag_smoke_chimney", "chimney"}}};
		for (std::size_t i = 0; i < nif.nodes.size(); i++)
		{
			std::string name = nif.nodes[i].name;
			std::ranges::transform(name, name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; });
			const auto kind = std::ranges::find_if(kinds, [&](const auto& other) { return name.starts_with(other.first); });
			if (kind == kinds.end()) continue;
			points.push_back(uint32_t(i));
			converted.model.attachment_point_names.emplace_back(kind->second);
		}
	}

	// one per texture
	void add_materials()
	{
		std::map<std::string, std::vector<const Part*>> parts_by_texture;
		for (const Part& part : parts) parts_by_texture[nif.nodes[part.node].texture].push_back(&part);
		std::vector<uint32_t>& indices = converted.model.levels[0];
		for (const auto& [texture, textured_parts] : parts_by_texture)
		{
			const uint32_t first_triangle = uint32_t(indices.size() / 3);
			for (const Part* const part : textured_parts)
			{
				for (const uint32_t index : part->mesh->indices) indices.push_back(part->first_vertex + index);
			}
			formats::CemMaterial& material = converted.model.materials.emplace_back();
			material.texture_index = uint32_t(converted.textures.size());
			material.ranges = {{.first = first_triangle, .count = uint32_t(indices.size() / 3) - first_triangle}};
			material.vertex_count = vertex_count;
			material.texture_name = texture;
			converted.textures.push_back(texture);
		}
	}

	std::vector<const formats::NifTrack*> find_tracks(const formats::NifAnimation& animation) const
	{
		std::vector<const formats::NifTrack*> tracks(nif.nodes.size());
		for (std::size_t i = 0; i < nif.nodes.size(); i++)
		{
			const auto it = std::ranges::find_if(animation.tracks, [&](const formats::NifTrack& track) { return formats::is_same_name(track.node_name, nif.nodes[i].name); });
			if (it != animation.tracks.end()) tracks[i] = &*it;
		}
		return tracks;
	}

	void add_frame(const std::vector<const formats::NifTrack*>& tracks, const std::vector<bool>& is_hidden, float time)
	{
		std::vector<glm::mat4> places;
		for (std::size_t i = 0; i < nif.nodes.size(); i++)
		{
			const formats::NifNode& node = nif.nodes[i];
			glm::mat4 place = make_matrix(node.transform);
			if (tracks[i])
			{
				const glm::vec3 translation = evaluate(tracks[i]->translations, time, glm::make_vec3(node.transform.translation.data()));
				const glm::quat rotation = evaluate(tracks[i]->rotations, time, glm::quat_cast(get_rotation(node.transform)));
				place = make_matrix(translation, glm::mat3_cast(rotation), evaluate(tracks[i]->scales, time, node.transform.scale));
			}
			places.push_back(node.parent ? places[*node.parent] * place : place);
		}

		formats::CemFrame frame{};
		frame.transform = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
		frame.vertices.reserve(vertex_count);
		for (const uint32_t point : points) frame.attachment_points.push_back({places[point][3].x, places[point][3].y, places[point][3].z});
		glm::vec3 lower(std::numeric_limits<float>::max());
		glm::vec3 upper(std::numeric_limits<float>::lowest());
		for (const Part& part : parts)
		{
			const formats::NifMesh& mesh = *part.mesh;
			std::vector<glm::mat4> vertex_places;
			if (mesh.bones.empty()) vertex_places.assign(mesh.positions.size(), places[part.node]);
			else
			{
				vertex_places.assign(mesh.positions.size(), glm::mat4(0.0f));
				for (const formats::NifMesh::Bone& bone : mesh.bones)
				{
					const glm::mat4 place = places[bone.node] * make_matrix(bone.transform);
					for (const formats::NifMesh::Weight& weight : bone.weights) vertex_places[weight.vertex] += place * weight.weight;
				}
			}
			for (std::size_t i = 0; i < mesh.positions.size(); i++)
			{
				glm::vec3 position(vertex_places[i] * glm::vec4(glm::make_vec3(mesh.positions[i].data()), 1.0f));
				// nothing can be seen of what is only a point
				if (is_hidden[part.node]) position = glm::vec3(places[part.node][3]);
				else
				{
					lower = glm::min(lower, position);
					upper = glm::max(upper, position);
				}
				const glm::vec3 normal = glm::mat3(vertex_places[i]) * glm::make_vec3(mesh.normals[i].data());
				const float length = glm::length(normal);
				const glm::vec3 unit_normal = length > 0.0f ? normal / length : glm::vec3(0.0f, 0.0f, 1.0f);
				frame.vertices.push_back({.position = {position.x, position.y, position.z}, .normal = {unit_normal.x, unit_normal.y, unit_normal.z}, .texture_coordinates = mesh.texture_coordinates[i]});
			}
		}
		if (lower.x > upper.x) lower = upper = glm::vec3(0.0f);
		frame.lower_bound = {lower.x, lower.y, lower.z};
		frame.upper_bound = {upper.x, upper.y, upper.z};
		frame.radius = glm::length(upper - lower) / 2.0f;
		converted.model.frames.push_back(std::move(frame));
	}
};
} // namespace

ConvertedNif convert_nif(const formats::NifModel& nif, std::span<const NifState> states)
{
	return Converter(nif).convert(states);
}
} // namespace app
