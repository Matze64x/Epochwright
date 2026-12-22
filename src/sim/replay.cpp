#include "sim/replay.hpp"

#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace sim
{
namespace
{
constexpr uint64_t magic = 0x59414c5045523145; // "E1REPLAY"
constexpr uint64_t version = 1;
constexpr uint64_t checkpoint_interval = 10 * ticks_per_second;

enum class CommandType : uint64_t
{
	Move,
	Stop
};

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
	void add(const std::vector<EntityId>& ids)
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
	PlayerId read_player()
	{
		const uint64_t player = read();
		if (player > UINT8_MAX) throw std::runtime_error("The replay has an invalid player");
		return PlayerId(player);
	}
	Vec2 read_vector()
	{
		const Fixed x = Fixed::from_raw(int64_t(read()));
		const Fixed y = Fixed::from_raw(int64_t(read()));
		return {x, y};
	}
	std::vector<EntityId> read_entities()
	{
		std::vector<EntityId> ids(read_count());
		for (EntityId& id : ids) id = read_u32();
		return ids;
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

void write_command(Writer& writer, const Command& command)
{
	std::visit([&](const auto& c)
	{
		if constexpr (std::is_same_v<std::decay_t<decltype(c)>, MoveCommand>)
		{
			writer.add(uint64_t(CommandType::Move));
			writer.add(c.player);
			writer.add(c.entities);
			writer.add(c.target);
		}
		else
		{
			writer.add(uint64_t(CommandType::Stop));
			writer.add(c.player);
			writer.add(c.entities);
		}
	}, command);
}

Command read_command(Reader& reader)
{
	const CommandType type = CommandType(reader.read());
	const PlayerId player = reader.read_player();
	std::vector<EntityId> entities = reader.read_entities();
	if (type == CommandType::Move) return MoveCommand{.player = player, .entities = std::move(entities), .target = reader.read_vector()};
	if (type == CommandType::Stop) return StopCommand{.player = player, .entities = std::move(entities)};
	throw std::runtime_error("The replay has an unknown command");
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

std::vector<std::byte> write_replay(const Replay& replay)
{
	Writer writer;
	writer.add(magic);
	writer.add(version);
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
	if (reader.read() != version) throw std::runtime_error("The replay is from another version");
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
