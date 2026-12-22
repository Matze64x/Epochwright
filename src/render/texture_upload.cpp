#include "render/texture_upload.hpp"

namespace render
{
vkte::ImageHandle add_texture(vkte::MemoryManager& memory_manager, const std::string& name, const formats::PixelImage& image)
{
	vkte::Image::Settings settings;
	settings.width = image.width;
	settings.height = image.height;
	settings.format = vk::Format::eR8G8B8A8Unorm;
	settings.usage_flags = vk::ImageUsageFlagBits::eSampled;
	settings.use_mip_maps = true;
	settings.queues = QueueFamilyFlags::Graphics | QueueFamilyFlags::Transfer;
	settings.initial_data = {std::span(image.pixels)};
	return memory_manager.add_bindless_image(name, settings);
}
} // namespace render
