#pragma once

#include <array>
#include <cstdint>

#include "vulkan/vulkan.hpp"

namespace render
{
// For the pipeline that was just bound, as its own sample count is one. With coverage, the alpha of its colors decides how many of a
// pixel's samples it covers, which smooths the edges that are only in a texture.
inline void set_sample_count(vk::CommandBuffer cb, vk::SampleCountFlagBits sample_count, bool has_coverage = false)
{
	constexpr std::array<uint32_t, 2> all_samples{~0u, ~0u};
	cb.setRasterizationSamplesEXT(sample_count);
	cb.setSampleMaskEXT(sample_count, vk::ArrayProxy<const uint32_t>((uint32_t(sample_count) + 31) / 32, all_samples.data()));
	cb.setAlphaToCoverageEnableEXT(has_coverage ? VK_TRUE : VK_FALSE);
}
} // namespace render
