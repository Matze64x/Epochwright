#include "sim/replay.hpp"

#include <stdexcept>
#include <utility>
#include <variant>

namespace sim
{
namespace
{
constexpr uint64_t magic = 0x59414c5045523145; // "E1REPLAY"
constexpr uint64_t checkpoint_interval = 10 * ticks_per_second;

class Writer
{
public:
	std::vector<std::byte> data;

	// seven bits per byte from the lowest on, as most numbers are small
	void add(uint64_t value)
	{
		for (; value >= 0x80; value >>= 7) data.push_back(std::byte((value & 0x7f) | 0x80));
		data.push_back(std::byte(value));
	}
	void add(Vec2 value)
	{
		add(uint64_t(value.x.get_raw()));
		add(uint64_t(value.y.get_raw()));
	}

	// the counterparts of those of the reader
	void visit(uint32_t& value) { add(value); }
	void visit(PlayerId& value) { add(value); }
	void visit(bool& value) { add(value); }
	void visit(Vec2& value) { add(value); }
	void visit(std::vector<EntityId>& ids)
	{
		add(ids.size());
		for (const EntityId id : ids) add(id);
	}
};

class Reader
{
public:
	explicit Reader(std::span<const std::byte> data) : data(data) {}

	uint64_t read()
	{
		uint64_t value = 0;
		for (int shift = 0; shift < 64; shift += 7)
		{
			if (data.empty()) throw std::runtime_error("The replay ends too early");
			const uint64_t byte = uint64_t(data.front());
			data = data.subspan(1);
			value |= (byte & 0x7f) << shift;
			if (byte < 0x80) return value;
		}
		throw std::runtime_error("The replay has an invalid number");
	}
	uint32_t read_u32()
	{
		const uint64_t value = read();
		if (value > UINT32_MAX) throw std::runtime_error("The replay has a number that is too large");
		return uint32_t(value);
	}
	// of things that take up at least a byte each
	std::size_t read_count()
	{
		const uint64_t count = read();
		if (count > data.size()) throw std::runtime_error("The replay ends too early");
		return std::size_t(count);
	}
	void visit(uint32_t& value) { value = read_u32(); }
	void visit(PlayerId& value)
	{
		const uint64_t player = read();
		if (player > UINT8_MAX) throw std::runtime_error("The replay has an invalid player");
		value = PlayerId(player);
	}
	void visit(bool& value)
	{
		const uint64_t number = read();
		if (number > 1) throw std::runtime_error("The replay has an invalid number");
		value = number == 1;
	}
	void visit(Vec2& value)
	{
		value.x = Fixed::from_raw(int64_t(read()));
		value.y = Fixed::from_raw(int64_t(read()));
	}
	void visit(std::vector<EntityId>& ids)
	{
		ids.resize(read_count());
		for (EntityId& id : ids) id = read_u32();
	}
	std::string read_name()
	{
		std::string name(read_count(), '\0');
		for (char& c : name)
		{
			c = char(data.front());
			data = data.subspan(1);
		}
		return name;
	}
	bool is_at_end() const { return data.empty(); }

private:
	std::span<const std::byte> data;
};

// Each lists what a command consists of, for both directions.
template<class Archive>
void visit_fields(Archive& archive, MoveCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.target);
	archive.visit(command.attacks);
	archive.visit(command.patrols);
	archive.visit(command.is_queued);
	uint32_t spacing = uint32_t(command.formation.spacing);
	uint32_t shape = uint32_t(command.formation.shape);
	archive.visit(spacing);
	archive.visit(shape);
	if (spacing >= Formation::spacing_count || shape >= Formation::shape_count) throw std::runtime_error("The replay has an unknown formation");
	command.formation.spacing = Formation::Spacing(spacing);
	command.formation.shape = Formation::Shape(shape);
	archive.visit(command.formation.keeps_pace);
}

template<class Archive>
void visit_fields(Archive& archive, StopCommand& command)
{
	archive.visit(command.entities);
}

template<class Archive>
void visit_fields(Archive& archive, InteractCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.target);
	archive.visit(command.is_queued);
}

template<class Archive>
void visit_fields(Archive& archive, BuildCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.tech);
	archive.visit(command.position);
	archive.visit(command.direction);
	archive.visit(command.is_queued);
}

template<class Archive>
void visit_fields(Archive& archive, TrainCommand& command)
{
	archive.visit(command.building);
	archive.visit(command.tech);
}

template<class Archive>
void visit_fields(Archive& archive, CancelCommand& command)
{
	archive.visit(command.building);
	archive.visit(command.index);
	archive.visit(command.tech);
}

template<class Archive>
void visit_fields(Archive& archive, RallyCommand& command)
{
	archive.visit(command.building);
	archive.visit(command.target);
	archive.visit(command.target_entity);
}

template<class Archive>
void visit_fields(Archive& archive, ImproveCommand& command)
{
	archive.visit(command.type);
	archive.visit(command.stat);
}

template<class Archive>
void visit_fields(Archive& archive, UnloadCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.target);
	archive.visit(command.is_queued);
}

template<class Archive>
void visit_fields(Archive& archive, GuardCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.target);
	archive.visit(command.is_queued);
}

template<class Archive>
void visit_fields(Archive& archive, ScoutCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.is_queued);
}

template<class Archive>
void visit_fields(Archive& archive, DestroyCommand& command)
{
	archive.visit(command.entities);
}

template<class Archive>
void visit_fields(Archive& archive, StanceCommand& command)
{
	uint32_t stance = uint32_t(command.stance);
	archive.visit(command.entities);
	archive.visit(stance);
	command.stance = Stance(stance);
}

template<class Archive>
void visit_fields(Archive& archive, LockCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.is_locked);
}

template<class Archive>
void visit_fields(Archive& archive, ExchangeCommand& command)
{
	archive.visit(command.market);
	archive.visit(command.resource);
	archive.visit(command.is_sale);
}

template<class Archive>
void visit_fields(Archive& archive, AbilityCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.target);
}

template<class Archive>
void visit_fields(Archive& archive, PowerCommand& command)
{
	archive.visit(command.entities);
	archive.visit(command.power);
	archive.visit(command.target);
}

template<class Archive>
void visit_fields(Archive& archive, TributeCommand& command)
{
	uint32_t receiver = command.receiver;
	archive.visit(receiver);
	if (receiver > UINT8_MAX) throw std::runtime_error("The replay has an unknown player");
	command.receiver = PlayerId(receiver);
	archive.visit(command.resource);
	archive.visit(command.amount);
}

template<class Archive>
void visit_fields(Archive& archive, SelectCommand& command)
{
	archive.visit(command.entities);
}

template<class Archive>
void visit_fields(Archive& archive, CheatCommand& command)
{
	uint32_t cheat = uint32_t(command.cheat);
	archive.visit(cheat);
	command.cheat = Cheat(cheat);
	archive.visit(command.target);
	archive.visit(command.value);
	archive.visit(command.position);
}

template<class Archive>
void visit_command(Archive& archive, Command& command)
{
	std::visit([&](auto& c)
	{
		archive.visit(c.player);
		visit_fields(archive, c);
	}, command);
}

void write_command(Writer& writer, Command command)
{
	writer.add(command.index());
	visit_command(writer, command);
}

template<std::size_t... indices>
Command make_command(std::size_t index, std::index_sequence<indices...>)
{
	Command command;
	((index == indices ? void(command.emplace<indices>()) : void()), ...);
	return command;
}

Command read_command(Reader& reader)
{
	const uint64_t index = reader.read();
	if (index >= std::variant_size_v<Command>) throw std::runtime_error("The replay has an unknown command");
	Command command = make_command(std::size_t(index), std::make_index_sequence<std::variant_size_v<Command>>());
	visit_command(reader, command);
	return command;
}
} // namespace

Recorder::Recorder(const Setup& setup, std::string map_name) : world(setup)
{
	replay.map_name = std::move(map_name);
	replay.checkpoints.push_back({.tick_count = 0, .hash = world.get_hash()});
}

void Recorder::tick(std::vector<Command> commands)
{
	world.tick(commands);
	if (!commands.empty()) replay.ticks.push_back({.index = world.get_tick_count() - 1, .commands = std::move(commands)});
	if (world.get_tick_count() % checkpoint_interval == 0) replay.checkpoints.push_back({.tick_count = world.get_tick_count(), .hash = world.get_hash()});
}

uint64_t Recorder::get_hash() const
{
	const Replay::Checkpoint& last = replay.checkpoints.back();
	return last.tick_count == world.get_tick_count() ? last.hash : world.get_hash();
}

Replay Recorder::get_replay() const
{
	Replay result = replay;
	if (result.checkpoints.back().tick_count != world.get_tick_count()) result.checkpoints.push_back({.tick_count = world.get_tick_count(), .hash = world.get_hash()});
	return result;
}

std::optional<Replay::Checkpoint> find_difference(const Setup& setup, const Replay& replay)
{
	World world(setup);
	std::size_t next_tick = 0;
	for (const Replay::Checkpoint& checkpoint : replay.checkpoints)
	{
		while (world.get_tick_count() < checkpoint.tick_count)
		{
			if (next_tick < replay.ticks.size() && replay.ticks[next_tick].index == world.get_tick_count()) world.tick(replay.ticks[next_tick++].commands);
			else world.tick({});
		}
		if (world.get_hash() != checkpoint.hash) return checkpoint;
	}
	return std::nullopt;
}

std::vector<std::byte> write_commands(std::span<const Command> commands)
{
	Writer writer;
	writer.add(commands.size());
	for (const Command& command : commands) write_command(writer, command);
	return std::move(writer.data);
}

std::vector<Command> read_commands(std::span<const std::byte> data)
{
	Reader reader(data);
	std::vector<Command> commands;
	const std::size_t count = reader.read_count();
	for (std::size_t i = 0; i < count; i++) commands.push_back(read_command(reader));
	if (!reader.is_at_end()) throw std::runtime_error("The commands are followed by unknown data");
	return commands;
}

std::vector<std::byte> write_replay(const Replay& replay)
{
	Writer writer;
	writer.add(magic);
	writer.add(replay_version);
	writer.add(replay.map_name.size());
	for (const char c : replay.map_name) writer.data.push_back(std::byte(c));
	writer.add(replay.ticks.size());
	for (const Replay::Tick& tick : replay.ticks)
	{
		writer.add(tick.index);
		writer.add(tick.commands.size());
		for (const Command& command : tick.commands) write_command(writer, command);
	}
	writer.add(replay.checkpoints.size());
	for (const Replay::Checkpoint& checkpoint : replay.checkpoints)
	{
		writer.add(checkpoint.tick_count);
		writer.add(checkpoint.hash);
	}
	return std::move(writer.data);
}

Replay read_replay(std::span<const std::byte> data)
{
	Reader reader(data);
	if (reader.read() != magic) throw std::runtime_error("This is not a replay");
	if (reader.read() != replay_version) throw std::runtime_error("The replay is from another version");
	Replay replay;
	replay.map_name = reader.read_name();
	replay.ticks.resize(reader.read_count());
	for (std::size_t i = 0; i < replay.ticks.size(); i++)
	{
		Replay::Tick& tick = replay.ticks[i];
		tick.index = reader.read();
		if (i > 0 && tick.index <= replay.ticks[i - 1].index) throw std::runtime_error("The replay's commands are out of order");
		const std::size_t command_count = reader.read_count();
		for (std::size_t j = 0; j < command_count; j++) tick.commands.push_back(read_command(reader));
	}
	replay.checkpoints.resize(reader.read_count());
	for (std::size_t i = 0; i < replay.checkpoints.size(); i++)
	{
		Replay::Checkpoint& checkpoint = replay.checkpoints[i];
		checkpoint.tick_count = reader.read();
		checkpoint.hash = reader.read();
		if (i > 0 && checkpoint.tick_count <= replay.checkpoints[i - 1].tick_count) throw std::runtime_error("The replay's checkpoints are out of order");
	}
	if (!reader.is_at_end()) throw std::runtime_error("The replay is followed by unknown data");
	return replay;
}
} // namespace sim
