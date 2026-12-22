#pragma once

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
	// shows the whole map at first, or its middle from the given distance in cells
	MapViewer(render::Renderer& renderer, const std::string& game_directory, const std::string& map_name, std::optional<float> distance);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D resolution) const override;
	void draw_debug_ui() override;

private:
	std::string name;
	glm::uvec2 extent;
	RtsCamera camera;
	float elapsed_seconds = 0.0f;

	MapViewer(render::Renderer& renderer, const LoadedMap& map, std::optional<float> distance);
};
} // namespace app
