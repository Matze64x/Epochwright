#include "render/model_renderer.hpp"

#include <algorithm>
#include <array>
#include <span>

#include "render/texture_upload.hpp"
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
	uint32_t instances_id;
	uint32_t instances_generation;
	uint32_t first_vertex;
	uint32_t vertex_count;
	uint32_t frame_count;
	float animation_position;
	uint32_t has_player_color;
	glm::vec3 player_color;
};
static_assert(sizeof(PushConstants) == 120);

// laid out like in model_common.slang
struct GpuInstance
{
	// the matrix' rows, of which the fourth is always the same
	std::array<glm::vec4, 3> transform;
	glm::vec3 player_color;
	float animation_position;
};
static_assert(sizeof(GpuInstance) == 64);
static_assert(sizeof(formats::CemVertex) == 32);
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
	destroy_scene(memory_manager);
	memory_manager.destroy(fallback_texture);
}

void ModelRenderer::set_scene(vkte::MemoryManager& memory_manager, const ModelScene& scene)
{
	destroy_scene(memory_manager);
	std::vector<std::vector<GpuInstance>> instances_per_model(scene.models.size());
	for (const ModelInstance& instance : scene.instances)
	{
		const glm::mat4 rows = glm::transpose(instance.transform);
		instances_per_model.at(instance.model_index).push_back(GpuInstance{
			.transform = {rows[0], rows[1], rows[2]},
			.player_color = instance.player_color,
			.animation_position = instance.animation_position
		});
	}

	Geometry geometry;
	std::vector<GpuInstance> instances;
	for (std::size_t i = 0; i < scene.models.size(); i++)
	{
		const std::vector<GpuInstance>& model_instances = instances_per_model[i];
		if (model_instances.empty()) continue;
		const ModelAsset& asset = scene.models[i];
		std::vector<vkte::ImageHandle> model_textures;
		if (asset.texture)
		{
			for (const formats::PixelImage& image : asset.texture->levels.at(0)) model_textures.push_back(add_texture(memory_manager, "model texture", image));
		}
		textures.insert(textures.end(), model_textures.begin(), model_textures.end());
		add_draws(asset.model, model_textures, InstanceRange{.first = uint32_t(instances.size()), .count = uint32_t(model_instances.size())}, geometry);
		instances.insert(instances.end(), model_instances.begin(), model_instances.end());
	}
	if (draws.empty()) return;
	vertex_buffer = add_buffer(memory_manager, "model vertices", geometry.vertices, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
	index_buffer = add_buffer(memory_manager, "model indices", geometry.indices, vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
	instance_buffer = add_buffer(memory_manager, "model instances", instances, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
}

void ModelRenderer::draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const
{
	if (draws.empty()) return;
	engine.bind(cb, pipeline);
	cb.bindIndexBuffer(memory_manager.get_buffer(index_buffer).get(), 0, vk::IndexType::eUint32);
	for (const Draw& draw : draws)
	{
		const PushConstants push_constants{
			.view_projection = view.view_projection,
			.vertices_id = vertex_buffer.id,
			.vertices_generation = vertex_buffer.generation,
			.texture_id = draw.texture.id,
			.texture_generation = draw.texture.generation,
			.instances_id = instance_buffer.id,
			.instances_generation = instance_buffer.generation,
			.first_vertex = draw.first_vertex,
			.vertex_count = draw.vertex_count,
			.frame_count = draw.frame_count,
			.animation_position = view.animation_position,
			.has_player_color = draw.has_player_color ? 1u : 0u,
			.player_color = view.player_color
		};
		cb.pushConstants(engine.get_pipeline_layout(pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
		cb.drawIndexed(draw.index_count, draw.instance_count, draw.first_index, int32_t(draw.vertex_offset), draw.first_instance);
	}
}

void ModelRenderer::destroy_scene(vkte::MemoryManager& memory_manager)
{
	for (const vkte::ImageHandle& texture : textures) memory_manager.destroy(texture);
	textures.clear();
	for (vkte::BufferHandle* const buffer : {&vertex_buffer, &index_buffer, &instance_buffer})
	{
		if (buffer->valid()) memory_manager.destroy(*buffer);
		*buffer = vkte::BufferHandle();
	}
	draws.clear();
}

void ModelRenderer::add_draws(const formats::CemModel& model, std::span<const vkte::ImageHandle> model_textures, const InstanceRange& instances, Geometry& geometry)
{
	if (!model.levels.empty() && !model.frames.empty())
	{
		const uint32_t first_index = uint32_t(geometry.indices.size());
		const uint32_t first_vertex = uint32_t(geometry.vertices.size());
		geometry.indices.insert(geometry.indices.end(), model.levels[0].begin(), model.levels[0].end());
		for (const formats::CemFrame& frame : model.frames) geometry.vertices.insert(geometry.vertices.end(), frame.vertices.begin(), frame.vertices.end());
		for (const formats::CemMaterial& material : model.materials)
		{
			const formats::CemMaterial::TriangleRange& range = material.ranges.at(0);
			if (range.count == 0) continue;
			draws.push_back(Draw{
				.first_index = first_index + range.first * 3,
				.index_count = range.count * 3,
				.vertex_offset = material.first_vertex,
				.first_vertex = first_vertex,
				.vertex_count = uint32_t(model.frames[0].vertices.size()),
				.frame_count = uint32_t(model.frames.size()),
				.first_instance = instances.first,
				.instance_count = instances.count,
				.texture = model_textures.empty() ? fallback_texture : model_textures[std::min<std::size_t>(material.texture_index, model_textures.size() - 1)], // some refer to more than there are
				.has_player_color = material.name == player_color_material
			});
		}
	}
	for (const formats::CemModel& part : model.parts) add_draws(part, model_textures, instances, geometry);
}
} // namespace render
