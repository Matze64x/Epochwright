#include "render/model_renderer.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <span>
#include <string_view>

#include <glm/gtc/type_ptr.hpp>

#include "render/multisampling.hpp"
#include "render/texture_upload.hpp"
#include "vkte/engine.hpp"

namespace render
{
namespace
{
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
	// 1 for the player's color, 2 for coverage, 4 for being under water, 8 for being hidden, 16 for the player's color in the alpha channel
	uint32_t flags;
	glm::vec3 player_color;
	uint32_t shadow_map_id;
	uint32_t shadow_map_generation;
	float seconds;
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
	glm::vec3 tint;
	float turret_angle;
	float door_opening;
};
static_assert(sizeof(GpuInstance) == 96);
static_assert(sizeof(formats::CemVertex) == 32);

// after that many seconds everything has turned a whole number of times, as the speeds are whole degrees per second
constexpr float turn_period = 360.0f;

// The names of parts that turn on their own tell the direction and the degrees per second, such as "orbital_cw_375_1".
float get_turn_speed(std::string_view name)
{
	constexpr std::string_view clockwise = "orbital_cw_";
	constexpr std::string_view counterclockwise = "orbital_ccw_";
	const bool is_clockwise = name.starts_with(clockwise);
	if (!is_clockwise && !name.starts_with(counterclockwise)) return 0.0f;
	name.remove_prefix(is_clockwise ? clockwise.size() : counterclockwise.size());
	int degrees = 0;
	std::from_chars(name.data(), name.data() + name.size(), degrees);
	return glm::radians(float(is_clockwise ? -degrees : degrees));
}
// Each tower of a gate has a door that reaches beyond the middle of the passage. So a closed one is moved back to there, and an open one into its tower.
formats::CemVector get_door_movement(const formats::CemModel& door, const glm::mat4& transform)
{
	// from the middle of a tower
	constexpr float straight_middle = 1.5f;
	constexpr float diagonal_middle = 2.12f;
	constexpr float longest_straight = 2.3f;
	constexpr float tower_edge = 0.4f;
	constexpr float hidden_edge = -0.35f;
	float end = 0.0f;
	for (const formats::CemVertex& vertex : door.frames[0].vertices) end = std::max(end, (transform * glm::vec4(glm::make_vec3(vertex.position.data()), 1.0f)).y);
	return {std::max(end - (end > longest_straight ? diagonal_middle : straight_middle), 0.0f), end - tower_edge, hidden_edge};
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
	settings.shaders.clear();
	settings.shaders.emplace_back("model_shadow.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("model_shadow.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats.clear();
	settings.rasterization_samples = vk::SampleCountFlagBits::e1;
	shadow_pipeline = declarations.add_pipeline(settings);
	settings.shaders.clear();
	settings.shaders.emplace_back("model_mask.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("model_mask.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats = {vk::Format::eR8G8B8A8Unorm};
	mask_pipeline = declarations.add_pipeline(settings);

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

std::vector<Muzzle> ModelRenderer::find_muzzles(const ModelInstance& instance) const
{
	std::vector<Muzzle> muzzles;
	for (const Model::Muzzle& muzzle : models[instance.model_index].muzzles)
	{
		glm::vec3 position = glm::mix(muzzle.positions[instance.frame % muzzle.positions.size()], muzzle.positions[instance.next_frame % muzzle.positions.size()], instance.frame_blend);
		glm::vec3 direction(0.0f, 1.0f, 0.0f);
		if (muzzle.turret_position)
		{
			const glm::mat3 rotation(glm::rotate(glm::mat4(1.0f), instance.turret_angle, glm::vec3(0.0f, 0.0f, 1.0f)));
			position = *muzzle.turret_position + rotation * (position - *muzzle.turret_position);
			direction = rotation * direction;
		}
		muzzles.push_back({.position = glm::vec3(instance.transform * glm::vec4(position, 1.0f)), .direction = glm::normalize(glm::mat3(instance.transform) * direction)});
	}
	return muzzles;
}

std::vector<glm::vec3> ModelRenderer::find_points(const ModelInstance& instance, ModelPoint kind) const
{
	std::vector<glm::vec3> positions;
	for (const auto& [other_kind, position] : models[instance.model_index].points)
	{
		if (other_kind == kind) positions.push_back(glm::vec3(instance.transform * glm::vec4(position, 1.0f)));
	}
	return positions;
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
	add_draws(asset.model, {}, std::nullopt, model, geometry);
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

	// sorted by model and layer, so that each draw covers all of its instances
	const auto get_group = [](const ModelInstance& instance) { return instance.model_index * model_layer_count + std::size_t(instance.layer); };
	first_instances.resize(models.size() * model_layer_count + 1);
	for (const ModelInstance& instance : view.instances) first_instances.at(get_group(instance) + 1)++;
	for (std::size_t i = 1; i < first_instances.size(); i++) first_instances[i] += first_instances[i - 1];
	std::vector<uint32_t> next_instances = first_instances;
	std::vector<GpuInstance> instances(view.instances.size());
	for (const ModelInstance& instance : view.instances)
	{
		const glm::mat4 rows = glm::transpose(instance.transform);
		instances[next_instances[get_group(instance)]++] = GpuInstance{
			.transform = {rows[0], rows[1], rows[2]},
			.player_color = instance.player_color,
			.frame = instance.frame,
			.next_frame = instance.next_frame,
			.frame_blend = instance.frame_blend,
			.brightness = instance.brightness,
			.tint = instance.tint,
			.turret_angle = instance.turret_angle,
			.door_opening = instance.door_opening
		};
	}
	memory_manager.get_buffer(instance_buffers[engine.get_current_frame()].handle).update_data(instances);
}

void ModelRenderer::draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const
{
	draw_models(engine, memory_manager, cb, view, shadow_map, sample_count, Pass::Normal);
}

void ModelRenderer::draw_submerged(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const
{
	draw_models(engine, memory_manager, cb, view, shadow_map, sample_count, Pass::Submerged);
}

void ModelRenderer::draw_buildings(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const
{
	draw_models(engine, memory_manager, cb, view, vkte::BufferHandle(), vk::SampleCountFlagBits::e1, Pass::Buildings);
}

void ModelRenderer::draw_unit_mask(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const
{
	// who can be seen covers those behind the building that it stands in front of
	draw_models(engine, memory_manager, cb, view, vkte::BufferHandle(), vk::SampleCountFlagBits::e1, Pass::HiddenUnits);
	draw_models(engine, memory_manager, cb, view, vkte::BufferHandle(), vk::SampleCountFlagBits::e1, Pass::VisibleUnits);
}

void ModelRenderer::draw_shadows(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, const glm::mat4& light_view_projection, vkte::BufferHandle shadow_map) const
{
	draw_models(engine, memory_manager, cb, ModelView{.view_projection = light_view_projection, .seconds = view.seconds}, shadow_map, vk::SampleCountFlagBits::e1, Pass::Shadows);
}

void ModelRenderer::draw_models(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count, Pass pass) const
{
	if (first_instances.empty()) return;
	const vkte::BufferHandle instance_buffer = instance_buffers[engine.get_current_frame()].handle;
	const bool is_mask = pass == Pass::HiddenUnits || pass == Pass::VisibleUnits;
	const bool has_only_depth = pass == Pass::Shadows || pass == Pass::Buildings;
	const vkte::PipelineHandle used_pipeline = has_only_depth ? shadow_pipeline : is_mask ? mask_pipeline : pipeline;
	engine.bind(cb, used_pipeline);
	if (is_mask)
	{
		cb.setDepthWriteEnable(VK_FALSE);
		cb.setDepthCompareOp(pass == Pass::HiddenUnits ? vk::CompareOp::eGreater : vk::CompareOp::eLessOrEqual);
	}
	// which layers of each model
	std::size_t first_layer = 0;
	std::size_t layer_count = 1;
	switch (pass)
	{
	case Pass::Normal: layer_count = std::size_t(ModelLayer::Submerged); break;
	case Pass::Shadows: layer_count = model_layer_count; break;
	case Pass::Submerged: first_layer = std::size_t(ModelLayer::Submerged); break;
	case Pass::Buildings: first_layer = std::size_t(ModelLayer::Building); break;
	case Pass::HiddenUnits:
	case Pass::VisibleUnits: first_layer = std::size_t(ModelLayer::Unit); break;
	}
	const bool has_coverage = sample_count != vk::SampleCountFlagBits::e1;
	set_sample_count(cb, sample_count, has_coverage);
	for (std::size_t i = 0; i < models.size(); i++)
	{
		const Model& model = models[i];
		const std::size_t first_group = i * model_layer_count + first_layer;
		const uint32_t first_instance = first_instances[first_group];
		const uint32_t instance_count = first_instances[first_group + layer_count] - first_instance;
		if (instance_count == 0 || model.draws.empty() || (pass == Pass::Shadows && !model.casts_shadow)) continue;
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
				.flags = (draw.has_player_color ? 1u : 0u) | (has_coverage ? 2u : 0u) | (pass == Pass::Submerged ? 4u : 0u) | (pass == Pass::HiddenUnits ? 8u : 0u) | (draw.has_player_mask ? 16u : 0u),
				.player_color = view.player_color,
				.shadow_map_id = shadow_map.id,
				.shadow_map_generation = shadow_map.generation,
				.seconds = std::fmod(view.seconds, turn_period)
			};
			cb.pushConstants(engine.get_pipeline_layout(used_pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
			cb.drawIndexed(draw.index_count, instance_count, draw.first_index, int32_t(draw.vertex_offset), first_instance);
		}
	}
}

void ModelRenderer::add_draws(const formats::CemModel& part, std::span<const glm::mat4> parent_transforms, std::optional<formats::CemVertex> turret, Model& model, Geometry& geometry) const
{
	std::vector<glm::mat4> transforms;
	for (std::size_t i = 0; i < part.frames.size(); i++)
	{
		// the whole model's are the identity
		transforms.push_back(parent_transforms.empty() ? glm::mat4(1.0f) : parent_transforms[i % parent_transforms.size()] * glm::transpose(glm::make_mat4(part.frames[i].transform.data())));
	}
	const auto to_array = [](glm::vec3 v) { return formats::CemVector{v.x, v.y, v.z}; };
	const bool is_on_turret = turret || part.name.starts_with("turret");
	for (std::size_t i = 0; i < part.attachment_point_names.size() && !transforms.empty(); i++)
	{
		const std::string& name = part.attachment_point_names[i];
		if (name == "fire" || name == "chimney") model.points.emplace_back(name == "fire" ? ModelPoint::Fire : ModelPoint::Chimney, glm::vec3(transforms[0] * glm::vec4(glm::make_vec3(part.frames[0].attachment_points[i].data()), 1.0f)));
		if (!name.starts_with("weapon_mount")) continue;
		Model::Muzzle& muzzle = model.muzzles.emplace_back();
		for (std::size_t j = 0; j < part.frames.size(); j++) muzzle.positions.push_back(glm::vec3(transforms[j] * glm::vec4(glm::make_vec3(part.frames[j].attachment_points[i].data()), 1.0f)));
		if (is_on_turret) muzzle.turret_position = turret ? glm::make_vec3(turret->position.data()) : glm::vec3(transforms[0][3]);
	}
	if (!turret && part.name.starts_with("turret") && !transforms.empty()) turret = formats::CemVertex{.position = to_array(glm::vec3(transforms[0][3])), .normal = {0.0f, 0.0f, 1.0f}, .texture_coordinates = {0.0f, 1.0f}};
	if (!part.levels.empty() && !part.frames.empty())
	{
		const uint32_t first_index = uint32_t(geometry.indices.size());
		geometry.indices.insert(geometry.indices.end(), part.levels[0].begin(), part.levels[0].end());
		// around its own third axis
		const glm::vec3 axis(transforms[0][2]);
		if (part.name == "gate") geometry.vertices.push_back({.position = get_door_movement(part, transforms[0]), .normal = {0.0f, 0.0f, 1.0f}, .texture_coordinates = {0.0f, -1.0f}});
		else if (turret) geometry.vertices.push_back(*turret);
		else geometry.vertices.push_back({.position = to_array(glm::vec3(transforms[0][3])), .normal = to_array(axis / std::max(glm::length(axis), 1e-6f)), .texture_coordinates = {get_turn_speed(part.name), 0.0f}});
		const uint32_t first_vertex = uint32_t(geometry.vertices.size());
		for (std::size_t i = 0; i < part.frames.size(); i++)
		{
			const glm::mat3 rotation(transforms[i]);
			for (formats::CemVertex vertex : part.frames[i].vertices)
			{
				vertex.position = to_array(glm::vec3(transforms[i] * glm::vec4(glm::make_vec3(vertex.position.data()), 1.0f)));
				vertex.normal = to_array(rotation * glm::make_vec3(vertex.normal.data()));
				geometry.vertices.push_back(vertex);
			}
		}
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
				.has_player_color = material.name == player_color_material,
				.has_player_mask = material.name == player_mask_material
			});
		}
	}
	for (const formats::CemModel& child : part.parts) add_draws(child, transforms, turret, model, geometry);
}
} // namespace render
