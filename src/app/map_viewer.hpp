#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "app/map_loader.hpp"
#include "app/rts_camera.hpp"
#include "app/viewer.hpp"

namespace app
{
// Shows the map of a scenario.
class MapViewer : public Viewer
{
public:
	// where the camera starts
	struct Start
	{
		// in cells; none shows the whole map
		std::optional<float> distance;
		// a cell; none is the middle of the map
		std::optional<glm::vec2> target;
	};

	MapViewer(render::Renderer& renderer, const std::string& game_directory, const std::string& map_name, const Start& start);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override;

private:
	std::string name;
	glm::uvec2 extent;
	std::size_t object_count;
	RtsCamera camera;
	float elapsed_seconds = 0.0f;

	MapViewer(render::Renderer& renderer, const LoadedMap& map, const Start& start);
};
} // namespace app
