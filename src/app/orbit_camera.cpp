#include "app/orbit_camera.hpp"

#include <algorithm>
#include <cmath>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

namespace app
{
namespace
{
constexpr float vertical_field_of_view = 0.8f;
// just short of looking straight down, where up would be undefined
constexpr float max_pitch = 1.5f;
constexpr float zoom_per_step = 0.9f;
} // namespace

void OrbitCamera::frame(glm::vec3 center, float radius)
{
	target = center;
	target_radius = std::max(radius, 0.001f);
	distance = target_radius / std::sin(vertical_field_of_view / 2.0f);
}

void OrbitCamera::rotate(glm::vec2 radians)
{
	yaw += radians.x;
	pitch = std::clamp(pitch + radians.y, -max_pitch, max_pitch);
}

void OrbitCamera::zoom(float steps)
{
	distance = std::clamp(distance * std::pow(zoom_per_step, steps), target_radius * 0.1f, target_radius * 50.0f);
}

glm::mat4 OrbitCamera::get_view_projection(float aspect_ratio) const
{
	const glm::vec3 direction(std::cos(pitch) * std::sin(yaw), -std::cos(pitch) * std::cos(yaw), std::sin(pitch));
	const glm::mat4 view = glm::lookAtRH(target + direction * distance, target, glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::mat4 projection = glm::perspectiveRH_ZO(vertical_field_of_view, aspect_ratio, distance * 0.01f, distance * 10.0f + target_radius * 10.0f);
	return projection * view;
}
} // namespace app
