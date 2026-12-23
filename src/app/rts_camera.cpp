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
constexpr float diagonal = std::numbers::sqrt2_v<float>;
// where up is on the screen
constexpr float usual_direction = 0.75f * std::numbers::pi_v<float>;
} // namespace

RtsCamera::RtsCamera(glm::vec2 map_origin, glm::vec2 map_extent) : map_origin(map_origin), map_extent(map_extent), target(map_extent / 2.0f), max_distance(std::max(map_extent.x, map_extent.y) * diagonal / std::tan(vertical_field_of_view / 2.0f))
{}

void RtsCamera::move(glm::vec2 steps)
{
	target = glm::clamp(target + steps * distance / diagonal, glm::vec2(0.0f), map_extent);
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
	target = glm::clamp(glm::vec2(offset.x + offset.y, offset.y - offset.x) / 2.0f, glm::vec2(0.0f), map_extent);
}

glm::vec2 RtsCamera::get_target() const
{
	return map_origin + target.x * glm::vec2(1.0f, 1.0f) + target.y * glm::vec2(-1.0f, 1.0f);
}

float RtsCamera::get_angle(glm::vec2 direction)
{
	return std::remainder(std::atan2(direction.y, direction.x) - usual_direction, 2.0f * std::numbers::pi_v<float>);
}

glm::mat4 RtsCamera::get_view_projection(float aspect_ratio) const
{
	const glm::vec3 center(get_target(), 0.0f);
	const float direction = usual_direction + angle;
	const glm::vec3 up(std::cos(direction), std::sin(direction), 0.0f);
	const glm::vec3 eye = center - up * (distance * std::cos(pitch)) + glm::vec3(0.0f, 0.0f, distance * std::sin(pitch));
	const float near_plane = std::max((eye.z - max_height) * 0.5f, 0.5f);
	const glm::mat4 projection = glm::perspectiveRH_ZO(vertical_field_of_view, aspect_ratio, near_plane, distance * 4.0f + max_height);
	return projection * glm::lookAtRH(eye, center, up);
}
} // namespace app
