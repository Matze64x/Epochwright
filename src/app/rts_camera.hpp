#pragma once

#include <optional>

#include <glm/glm.hpp>

namespace app
{
// Looks down at a map at a fixed angle, so that its sides are parallel to those of the screen. The third coordinate points up.
class RtsCamera
{
public:
	// The map's sides start at the origin. The first one runs to the right, by default in the direction (1, 1) as in
	// formats::TerrainMap, and the second one from there to the left. Its extent is in units of these directions.
	RtsCamera(glm::vec2 map_origin, glm::vec2 map_extent, glm::vec2 right = glm::vec2(1.0f, 1.0f));

	// to the right and up on the screen, in parts of the distance to the ground
	void move(glm::vec2 steps);
	// positive steps come closer
	void zoom(float steps);
	void show_all();
	// moves a cell to the middle of the screen, or the closest one on the map
	void look_at(glm::vec2 cell);
	// to the middle of the screen, in cells
	void set_distance(float new_distance);
	// the cell in the middle of the screen
	glm::vec2 get_target() const;
	float get_distance() const { return distance; }
	// how far it is turned to the left, in radians
	void set_angle(float new_angle) { angle = new_angle; }
	float get_angle() const { return angle; }
	// the one with which it looks in this direction
	float get_angle(glm::vec2 direction) const;
	// From there in this direction, like the camera of a film, until it leaves the view. What it sees on the ground is in the middle afterwards.
	void set_view(glm::vec3 eye, glm::vec3 direction);
	void leave_view() { view.reset(); }
	glm::mat4 get_view_projection(float aspect_ratio) const;

private:
	glm::vec2 map_origin;
	glm::vec2 map_extent;
	// where right and up are on the screen, as long as a unit of the extent
	glm::vec2 right;
	glm::vec2 up;
	// on the map, in the units of its extent
	glm::vec2 target;
	float distance = 20.0f;
	float angle = 0.0f;
	float max_distance;
	struct View
	{
		glm::vec3 eye;
		glm::vec3 direction;
	};
	std::optional<View> view;
};
} // namespace app
