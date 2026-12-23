#pragma once

#include <glm/glm.hpp>

namespace app
{
// Looks down at a map at a fixed angle, so that its sides are parallel to those of the screen. The third coordinate points up.
class RtsCamera
{
public:
	// The map's sides start at the origin and run in the directions (1, 1) and (-1, 1), see formats::TerrainMap. Its extent is
	// in units of these directions.
	RtsCamera(glm::vec2 map_origin, glm::vec2 map_extent);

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
	static float get_angle(glm::vec2 direction);
	glm::mat4 get_view_projection(float aspect_ratio) const;

private:
	glm::vec2 map_origin;
	glm::vec2 map_extent;
	// on the map, in the units of its extent
	glm::vec2 target;
	float distance = 20.0f;
	float angle = 0.0f;
	float max_distance;
};
} // namespace app
