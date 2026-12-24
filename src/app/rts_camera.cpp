#include "app/rts_camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

namespace app
{
namespace
{
constexpr float vertical_field_of_view = 0.6f;
constexpr float pitch = 0.9f;
constexpr float zoom_per_step = 0.9f;
constexpr float min_distance = 5.0f;
// nothing on the map is higher
constexpr float max_height = 20.0f;
} // namespace

RtsCamera::RtsCamera(glm::vec2 map_origin, glm::vec2 map_extent, glm::vec2 right) :
	map_origin(map_origin), map_extent(map_extent), right(right), up(-right.y, right.x), target(map_extent / 2.0f), max_distance(std::max(map_extent.x, map_extent.y) * glm::length(right) / std::tan(vertical_field_of_view / 2.0f))
{}

void RtsCamera::move(glm::vec2 steps)
{
	target = glm::clamp(target + steps * distance / glm::length(right), glm::vec2(0.0f), map_extent);
}

void RtsCamera::zoom(float steps)
{
	set_distance(distance * std::pow(zoom_per_step, steps));
}

void RtsCamera::set_distance(float new_distance)
{
	distance = std::clamp(new_distance, min_distance, max_distance);
}

void RtsCamera::show_all()
{
	target = map_extent / 2.0f;
	distance = max_distance / 2.0f;
}

void RtsCamera::look_at(glm::vec2 cell)
{
	const glm::vec2 offset = cell - map_origin;
	target = glm::clamp(glm::vec2(glm::dot(offset, right), glm::dot(offset, up)) / glm::dot(right, right), glm::vec2(0.0f), map_extent);
}

glm::vec2 RtsCamera::get_target() const
{
	return map_origin + target.x * right + target.y * up;
}

float RtsCamera::get_angle(glm::vec2 direction) const
{
	return std::remainder(std::atan2(direction.y, direction.x) - std::atan2(up.y, up.x), 2.0f * std::numbers::pi_v<float>);
}

void RtsCamera::set_view(glm::vec3 eye, glm::vec3 direction)
{
	// straight down is no direction on the map
	constexpr float min_length = 0.05f;
	if (glm::length(glm::vec2(direction)) < min_length * glm::length(direction)) direction += glm::vec3(up, 0.0f) * (min_length * glm::length(direction) / glm::length(up));
	view = {.eye = eye, .direction = glm::normalize(direction)};
	// what is far away isn't in the middle anymore
	constexpr float farthest = 40.0f;
	const float length = view->direction.z < 0.0f ? std::min(-eye.z / view->direction.z, farthest) : farthest;
	look_at(glm::vec2(eye + view->direction * std::max(length, 0.0f)));
}

glm::mat4 RtsCamera::get_view_projection(float aspect_ratio) const
{
	if (view)
	{
		constexpr float film_field_of_view = 0.75f;
		constexpr float near_plane = 0.1f;
		constexpr float far_plane = 250.0f;
		return glm::perspectiveRH_ZO(film_field_of_view, aspect_ratio, near_plane, far_plane) * glm::lookAtRH(view->eye, view->eye + view->direction, glm::vec3(0.0f, 0.0f, 1.0f));
	}
	const glm::vec3 center(get_target(), 0.0f);
	const float direction = std::atan2(up.y, up.x) + angle;
	const glm::vec3 view_up(std::cos(direction), std::sin(direction), 0.0f);
	const glm::vec3 eye = center - view_up * (distance * std::cos(pitch)) + glm::vec3(0.0f, 0.0f, distance * std::sin(pitch));
	const float near_plane = std::max((eye.z - max_height) * 0.5f, 0.5f);
	const glm::mat4 projection = glm::perspectiveRH_ZO(vertical_field_of_view, aspect_ratio, near_plane, distance * 4.0f + max_height);
	return projection * glm::lookAtRH(eye, center, view_up);
}
} // namespace app
