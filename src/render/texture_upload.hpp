#pragma once

#include <span>
#include <string>
#include <vector>

#include "formats/sst.hpp"
#include "vkte/engine.hpp"

namespace render
{
// for shaders, with mipmaps
vkte::ImageHandle add_texture(vkte::MemoryManager& memory_manager, const std::string& name, const formats::PixelImage& image);

template<class T>
vkte::BufferHandle add_buffer(vkte::MemoryManager& memory_manager, const std::string& name, const std::vector<T>& data, vk::BufferUsageFlags usage)
{
	vkte::Buffer::Settings settings;
	settings.initial_data = std::as_bytes(std::span(data));
	settings.element_count = data.size();
	settings.usage_flags = usage;
	settings.queues = QueueFamilyFlags::Graphics | QueueFamilyFlags::Transfer;
	return memory_manager.add_bindless_buffer(name, settings);
}
} // namespace render
