#include "render/frame_markers.hpp"

#include <format>

namespace render
{
namespace
{
constexpr std::array<const char*, frame_step_count> step_names{"shadows", "mask of the outlines", "models", "terrain", "models under water", "particles", "interface", "end"};
} // namespace

void FrameMarkers::construct(vkte::Engine& engine)
{
	vkte::Buffer::Settings settings;
	settings.byte_size = vkte::frames_in_flight * sizeof(Notes);
	settings.usage_flags = vk::BufferUsageFlagBits::eTransferDst;
	settings.location = vkte::MemoryLocation::HostCached;
	settings.queues = QueueFamilyFlags::Graphics;
	buffer = engine.get_storage().add_buffer("frame markers", settings);
	engine.get_storage().get_buffer(buffer).fill_bytes(0, settings.byte_size);
}

void FrameMarkers::destruct(vkte::Engine& engine)
{
	engine.get_storage().destroy(buffer);
}

void FrameMarkers::begin_frame(vkte::Engine& engine)
{
	const Notes notes{};
	newest_frame = engine.get_current_frame();
	engine.get_storage().get_buffer(buffer).update_data_bytes(notes.data(), sizeof(notes), newest_frame * sizeof(Notes));
	current.reset();
}

void FrameMarkers::mark(vkte::Engine& engine, vk::CommandBuffer cb, FrameStep step)
{
	const vk::Buffer notes = engine.get_storage().get_buffer(buffer).get();
	const vk::DeviceSize first = newest_frame * sizeof(Notes);
	if (current) engine.write_marker(cb, vk::PipelineStageFlagBits::eBottomOfPipe, notes, first + (frame_step_count + std::size_t(*current)) * sizeof(uint32_t), 1);
	// the last one is only there when everything is finished
	has_notes = engine.write_marker(cb, step == FrameStep::End ? vk::PipelineStageFlagBits::eBottomOfPipe : vk::PipelineStageFlagBits::eTopOfPipe, notes, first + std::size_t(step) * sizeof(uint32_t), 1);
	current = step;
}

std::string FrameMarkers::describe(vkte::Engine& engine) const
{
	if (!has_notes) return "";
	std::string text;
	for (uint32_t age = 0; age < vkte::frames_in_flight; age++)
	{
		const uint32_t frame = (newest_frame + vkte::frames_in_flight - age) % vkte::frames_in_flight;
		Notes notes{};
		engine.get_storage().get_buffer(buffer).obtain_data_bytes(notes.data(), sizeof(notes), frame * sizeof(Notes));
		text += age == 0 ? "GPU, latest frame:" : "GPU, frame before:";
		if (notes[std::size_t(FrameStep::End)] != 0) text += " done";
		else
		{
			bool is_working = false;
			for (std::size_t step = 0; step < frame_step_count; step++)
			{
				if (notes[step] == 0 || notes[frame_step_count + step] != 0) continue;
				text += std::format("{} {}", is_working ? "," : " working on", step_names[step]);
				is_working = true;
			}
			if (!is_working) text += " not started";
		}
		text += '\n';
	}
	return text;
}
} // namespace render
