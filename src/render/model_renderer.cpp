#include "render/model_renderer.hpp"

#include <array>
#include <cmath>
#include <span>

#include "vkte/engine.hpp"

namespace render
{
namespace
{
constexpr std::string_view player_color_material = "player color";

// laid out like in model_common.slang
struct PushConstants
{
	glm::mat4 view_projection;
	uint32_t vertices_id;
	uint32_t vertices_generation;
	uint32_t texture_id;
	uint32_t texture_generation;
	uint32_t first_vertex;
	uint32_t next_first_vertex;
	float frame_blend;
	uint32_t has_player_color;
	glm::vec3 player_color;
};
static_assert(sizeof(PushConstants) == 108);
static_assert(sizeof(formats::CemVertex) == 32);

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
} // namespace

void ModelRenderer::declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings)
{
	vkte::Pipeline::GraphicsSettings settings;
	settings.shaders.emplace_back("model.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("model.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats = {frame_settings.color_format};
	settings.depth_format = frame_settings.depth_format;
	settings.rasterization_samples = frame_settings.samples;
	settings.pcrs.emplace_back(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, uint32_t(sizeof(PushConstants)));
	pipeline = declarations.add_pipeline(settings);

	const formats::PixelImage gray{.width = 1, .height = 1, .has_alpha = false, .pixels = {std::byte(160), std::byte(160), std::byte(160), std::byte(255)}};
	fallback_texture = add_texture(memory_manager, "fallback texture", gray);
}

void ModelRenderer::destruct(vkte::MemoryManager& memory_manager)
{
	destroy_model(memory_manager);
	memory_manager.destroy(fallback_texture);
}

void ModelRenderer::set_model(vkte::MemoryManager& memory_manager, const ModelAsset& asset)
{
	destroy_model(memory_manager);
	for (const formats::SstTexture& texture : asset.textures) textures.push_back(add_texture(memory_manager, "model texture", texture.levels.at(0).at(0)));
	std::vector<formats::CemVertex> vertices;
	std::vector<uint32_t> indices;
	add_draws(asset, asset.model, vertices, indices);
	if (draws.empty()) return;
	vertex_buffer = add_buffer(memory_manager, "model vertices", vertices, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
	index_buffer = add_buffer(memory_manager, "model indices", indices, vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
}

void ModelRenderer::draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const
{
	if (draws.empty()) return;
	engine.bind(cb, pipeline);
	cb.bindIndexBuffer(memory_manager.get_buffer(index_buffer).get(), 0, vk::IndexType::eUint32);
	for (const Draw& draw : draws)
	{
		const float position = view.animation_position - std::floor(view.animation_position / float(draw.frame_count)) * float(draw.frame_count);
		const uint32_t frame = uint32_t(position) % draw.frame_count;
		const uint32_t next_frame = (frame + 1) % draw.frame_count;
		const PushConstants push_constants{
			.view_projection = view.view_projection,
			.vertices_id = vertex_buffer.id,
			.vertices_generation = vertex_buffer.generation,
			.texture_id = draw.texture.id,
			.texture_generation = draw.texture.generation,
			.first_vertex = draw.first_vertex + frame * draw.vertex_count,
			.next_first_vertex = draw.first_vertex + next_frame * draw.vertex_count,
			.frame_blend = position - std::floor(position),
			.has_player_color = draw.has_player_color ? 1u : 0u,
			.player_color = view.player_color
		};
		cb.pushConstants(engine.get_pipeline_layout(pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
		cb.drawIndexed(draw.index_count, 1, draw.first_index, int32_t(draw.vertex_offset), 0);
	}
}

void ModelRenderer::destroy_model(vkte::MemoryManager& memory_manager)
{
	for (const vkte::ImageHandle& texture : textures) memory_manager.destroy(texture);
	textures.clear();
	if (vertex_buffer.valid()) memory_manager.destroy(vertex_buffer);
	if (index_buffer.valid()) memory_manager.destroy(index_buffer);
	vertex_buffer = vkte::BufferHandle();
	index_buffer = vkte::BufferHandle();
	draws.clear();
}

void ModelRenderer::add_draws(const ModelAsset& asset, const formats::CemModel& model, std::vector<formats::CemVertex>& vertices, std::vector<uint32_t>& indices)
{
	if (!model.levels.empty() && !model.frames.empty())
	{
		const uint32_t first_index = uint32_t(indices.size());
		const uint32_t first_vertex = uint32_t(vertices.size());
		indices.insert(indices.end(), model.levels[0].begin(), model.levels[0].end());
		for (const formats::CemFrame& frame : model.frames) vertices.insert(vertices.end(), frame.vertices.begin(), frame.vertices.end());
		for (const formats::CemMaterial& material : model.materials)
		{
			const formats::CemMaterial::TriangleRange& range = material.ranges.at(0);
			if (range.count == 0) continue;
			const auto texture = asset.texture_indices.find(material.texture_name);
			draws.push_back(Draw{
				.first_index = first_index + range.first * 3,
				.index_count = range.count * 3,
				.vertex_offset = material.first_vertex,
				.first_vertex = first_vertex,
				.vertex_count = uint32_t(model.frames[0].vertices.size()),
				.frame_count = uint32_t(model.frames.size()),
				.texture = texture == asset.texture_indices.end() ? fallback_texture : textures.at(texture->second),
				.has_player_color = material.name == player_color_material
			});
		}
	}
	for (const formats::CemModel& part : model.parts) add_draws(asset, part, vertices, indices);
}
} // namespace render
