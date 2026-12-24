#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "render/model_renderer.hpp"

namespace app
{
// where the model viewer gets its models from
class ModelSource
{
public:
	struct Animation
	{
		std::string name;
		uint32_t first_frame;
		uint32_t frame_count;
	};
	struct Model
	{
		render::ModelAsset asset;
		std::vector<Animation> animations;
	};

	virtual ~ModelSource() = default;
	virtual const std::vector<std::string>& get_names() const = 0;
	// throws a std::runtime_error if there is no such model
	virtual std::size_t find(std::string_view name) const = 0;
	virtual Model load(std::size_t index) const = 0;
};
} // namespace app
