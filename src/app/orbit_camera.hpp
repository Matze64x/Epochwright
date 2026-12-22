#pragma once

#include <glm/glm.hpp>

namespace app
{
// Looks at a point from all around. The third coordinate points up, like in the game's models.
class OrbitCamera
{
public:
	// so that a sphere fills the view
	void frame(glm::vec3 center, float radius);
	void rotate(glm::vec2 radians);
	// positive steps come closer
	void zoom(float steps);
	glm::mat4 get_view_projection(float aspect_ratio) const;

private:
	glm::vec3 target{0.0f};
	float target_radius = 1.0f;
	float distance = 3.0f;
	float yaw = 0.7f;
	float pitch = 0.5f;
};
} // namespace app
