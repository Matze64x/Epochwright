#include "render/model_renderer.hpp"

#include <algorithm>
#include <array>
#include <span>

#include "render/multisampling.hpp"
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
	uint32_t has_player_color;
	glm::vec3 player_color;
	uint32_t shadow_map_id;
	uint32_t shadow_map_generation;
	uint32_t has_coverage;
};
static_assert(sizeof(PushConstants) == 128);

// laid out like in model_common.slang
struct GpuInstance
{
	// the matrix' rows, of which the fourth is always the same
	std::array<glm::vec4, 3> transform;
	glm::vec3 player_color;
	uint32_t frame;
	uint32_t next_frame;
	float frame_blend;
	float brightness;
};
static_assert(sizeof(GpuInstance) == 76);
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
	settings.shaders.clear();
	settings.shaders.emplace_back("model_shadow.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("model_shadow.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats.clear();
	settings.rasterization_samples = vk::SampleCountFlagBits::e1;
	shadow_pipeline = declarations.add_pipeline(settings);

	const formats::PixelImage gray{.width = 1, .height = 1, .has_alpha = false, .pixels = {std::byte(160), std::byte(160), std::byte(160), std::byte(255)}};
	fallback_texture = add_texture(memory_manager, "fallback texture", gray);
}

void ModelRenderer::destruct(vkte::MemoryManager& memory_manager)
{
	clear_models(memory_manager);
	for (const InstanceBuffer& buffer : instance_buffers)
	{
		if (buffer.handle.valid()) memory_manager.destroy(buffer.handle);
	}
	memory_manager.destroy(fallback_texture);
}

uint32_t ModelRenderer::add_model(vkte::MemoryManager& memory_manager, const ModelAsset& asset)
{
	Model model;
	model.casts_shadow = asset.casts_shadow;
	if (asset.texture)
	{
		for (const formats::PixelImage& image : asset.texture->levels.at(0)) model.textures.push_back(add_texture(memory_manager, "model texture", image));
	}
	Geometry geometry;
	add_draws(asset.model, model, geometry);
	if (!model.draws.empty())
	{
		model.vertex_buffer = add_buffer(memory_manager, "model vertices", geometry.vertices, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
		model.index_buffer = add_buffer(memory_manager, "model indices", geometry.indices, vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
	}
	models.push_back(std::move(model));
	return uint32_t(models.size() - 1);
}

void ModelRenderer::clear_models(vkte::MemoryManager& memory_manager)
{
	for (const Model& model : models)
	{
		for (const vkte::ImageHandle& texture : model.textures) memory_manager.destroy(texture);
		for (const vkte::BufferHandle& buffer : {model.vertex_buffer, model.index_buffer})
		{
			if (buffer.valid()) memory_manager.destroy(buffer);
		}
	}
	models.clear();
}

void ModelRenderer::reserve_instances(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t instance_count)
{
	InstanceBuffer& buffer = instance_buffers[frame_index];
	if (instance_count <= buffer.capacity) return;
	if (buffer.handle.valid()) memory_manager.destroy(buffer.handle);
	buffer.capacity = std::max(instance_count, buffer.capacity * 2);
	vkte::Buffer::Settings settings;
	settings.byte_size = buffer.capacity * sizeof(GpuInstance);
	settings.usage_flags = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress;
	settings.location = vkte::MemoryLocation::HostVisible;
	settings.queues = QueueFamilyFlags::Graphics;
	buffer.handle = memory_manager.add_bindless_buffer("model instances", settings);
}

void ModelRenderer::update_instances(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, const ModelView& view)
{
	first_instances.clear();
	if (models.empty() || view.instances.empty()) return;

	// sorted by model, so that each of its draws covers all of its instances
	first_instances.resize(models.size() + 1);
	for (const ModelInstance& instance : view.instances) first_instances.at(instance.model_index + 1)++;
	for (std::size_t i = 1; i < first_instances.size(); i++) first_instances[i] += first_instances[i - 1];
	std::vector<uint32_t> next_instances = first_instances;
	std::vector<GpuInstance> instances(view.instances.size());
	for (const ModelInstance& instance : view.instances)
	{
		const glm::mat4 rows = glm::transpose(instance.transform);
		instances[next_instances[instance.model_index]++] = GpuInstance{
			.transform = {rows[0], rows[1], rows[2]},
			.player_color = instance.player_color,
			.frame = instance.frame,
			.next_frame = instance.next_frame,
			.frame_blend = instance.frame_blend,
			.brightness = instance.brightness
		};
	}
	memory_manager.get_buffer(instance_buffers[engine.get_current_frame()].handle).update_data(instances);
}

void ModelRenderer::draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const
{
	draw_models(engine, memory_manager, cb, view, shadow_map, sample_count, false);
}

void ModelRenderer::draw_shadows(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const glm::mat4& view_projection, vkte::BufferHandle shadow_map) const
{
	draw_models(engine, memory_manager, cb, ModelView{.view_projection = view_projection}, shadow_map, vk::SampleCountFlagBits::e1, true);
}

void ModelRenderer::draw_models(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count, bool only_shadows) const
{
	if (first_instances.empty()) return;
	const vkte::BufferHandle instance_buffer = instance_buffers[engine.get_current_frame()].handle;
	const vkte::PipelineHandle used_pipeline = only_shadows ? shadow_pipeline : pipeline;
	engine.bind(cb, used_pipeline);
	const bool has_coverage = sample_count != vk::SampleCountFlagBits::e1;
	set_sample_count(cb, sample_count, has_coverage);
	for (std::size_t i = 0; i < models.size(); i++)
	{
		const Model& model = models[i];
		const uint32_t first_instance = first_instances[i];
		const uint32_t instance_count = first_instances[i + 1] - first_instance;
		if (instance_count == 0 || model.draws.empty() || (only_shadows && !model.casts_shadow)) continue;
		cb.bindIndexBuffer(memory_manager.get_buffer(model.index_buffer).get(), 0, vk::IndexType::eUint32);
		for (const Draw& draw : model.draws)
		{
			const PushConstants push_constants{
				.view_projection = view.view_projection,
				.vertices_id = model.vertex_buffer.id,
				.vertices_generation = model.vertex_buffer.generation,
				.texture_id = draw.texture.id,
				.texture_generation = draw.texture.generation,
				.instances_id = instance_buffer.id,
				.instances_generation = instance_buffer.generation,
				.first_vertex = draw.first_vertex,
				.vertex_count = draw.vertex_count,
				.frame_count = draw.frame_count,
				.has_player_color = draw.has_player_color ? 1u : 0u,
				.player_color = view.player_color,
				.shadow_map_id = shadow_map.id,
				.shadow_map_generation = shadow_map.generation,
				.has_coverage = has_coverage ? 1u : 0u
			};
			cb.pushConstants(engine.get_pipeline_layout(used_pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
			cb.drawIndexed(draw.index_count, instance_count, draw.first_index, int32_t(draw.vertex_offset), first_instance);
		}
	}
}

void ModelRenderer::add_draws(const formats::CemModel& part, Model& model, Geometry& geometry) const
{
	if (!part.levels.empty() && !part.frames.empty())
	{
		const uint32_t first_index = uint32_t(geometry.indices.size());
		const uint32_t first_vertex = uint32_t(geometry.vertices.size());
		geometry.indices.insert(geometry.indices.end(), part.levels[0].begin(), part.levels[0].end());
		for (const formats::CemFrame& frame : part.frames) geometry.vertices.insert(geometry.vertices.end(), frame.vertices.begin(), frame.vertices.end());
		for (const formats::CemMaterial& material : part.materials)
		{
			const formats::CemMaterial::TriangleRange& range = material.ranges.at(0);
			if (range.count == 0) continue;
			model.draws.push_back(Draw{
				.first_index = first_index + range.first * 3,
				.index_count = range.count * 3,
				.vertex_offset = material.first_vertex,
				.first_vertex = first_vertex,
				.vertex_count = uint32_t(part.frames[0].vertices.size()),
				.frame_count = uint32_t(part.frames.size()),
				.texture = model.textures.empty() ? fallback_texture : model.textures[material.texture_index % model.textures.size()], // some refer to more than there are
				.has_player_color = material.name == player_color_material
			});
		}
	}
	for (const formats::CemModel& child : part.parts) add_draws(child, model, geometry);
}
} // namespace render
