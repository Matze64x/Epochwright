#include "net/message.hpp"

#include <stdexcept>
#include <utility>

#include "sim/replay.hpp"

namespace net
{
namespace
{
constexpr std::size_t max_settings_size = 4096;
constexpr std::size_t max_reason_size = 500;

class Writer
{
public:
	std::vector<std::byte> data;

	void add(uint64_t value)
	{
		for (int i = 0; i < 8; i++) data.push_back(std::byte(value >> (8 * i) & 0xff));
	}
	void add(uint32_t value)
	{
		for (int i = 0; i < 4; i++) data.push_back(std::byte(value >> (8 * i) & 0xff));
	}
	void add(uint8_t value) { data.push_back(std::byte(value)); }
	void add(bool value) { data.push_back(std::byte(value ? 1 : 0)); }
	void add(const std::string& text)
	{
		add(uint32_t(text.size()));
		for (const char c : text) data.push_back(std::byte(c));
	}
};

class Reader
{
public:
	explicit Reader(std::span<const std::byte> data) : data(data) {}

	uint64_t read_u64() { return read(8); }
	uint32_t read_u32() { return uint32_t(read(4)); }
	uint8_t read_u8() { return uint8_t(read(1)); }
	bool read_bool()
	{
		const uint8_t value = read_u8();
		if (value > 1) throw std::runtime_error("A message has an invalid value");
		return value == 1;
	}
	std::string read_text(std::size_t max_size)
	{
		const uint32_t size = read_u32();
		if (size > max_size || size > data.size()) throw std::runtime_error("A message has a text that is too long");
		std::string text;
		for (const std::byte byte : data.first(size)) text += char(byte);
		data = data.subspan(size);
		return text;
	}
	std::span<const std::byte> take_rest() { return std::exchange(data, {}); }
	bool is_at_end() const { return data.empty(); }

private:
	std::span<const std::byte> data;

	uint64_t read(std::size_t size)
	{
		if (data.size() < size) throw std::runtime_error("A message ends too early");
		uint64_t value = 0;
		for (std::size_t i = 0; i < size; i++) value |= uint64_t(data[i]) << (8 * i);
		data = data.subspan(size);
		return value;
	}
};

void write(Writer& writer, const Hello& message)
{
	writer.add(message.protocol);
	writer.add(message.rules_version);
	writer.add(message.name);
	writer.add(message.key);
}
void write(Writer& writer, const Refusal& message) { writer.add(message.reason); }
void write(Writer& writer, const Lobby& message)
{
	writer.add(message.settings);
	for (const std::string& name : message.names) writer.add(name);
	writer.add(message.player);
}
void write(Writer& writer, const Wish& message)
{
	writer.add(message.color);
	writer.add(message.team);
	writer.add(message.civilization);
}
void write(Writer& writer, const Chat& message)
{
	writer.add(message.player);
	writer.add(message.text);
}
void write(Writer& writer, const Start& message)
{
	writer.add(message.settings);
	writer.add(message.token);
}
void write(Writer& writer, const Loaded& message) { writer.add(message.hash); }
void write(Writer& writer, const Commands& message)
{
	const std::vector<std::byte> commands = sim::write_commands(message.commands);
	writer.data.insert(writer.data.end(), commands.begin(), commands.end());
}
void write(Writer& writer, const Progress& message)
{
	writer.add(message.tick_count);
	writer.add(message.hash.has_value());
	if (message.hash) writer.add(*message.hash);
}
void write(Writer& writer, const Pause& message) { writer.add(message.is_paused); }
void write(Writer& writer, const Speed& message) { writer.add(message.speed); }
void write(Writer& writer, const Ping& message) { writer.add(message.command_count); }
void write(Writer& writer, const Resume& message)
{
	writer.add(message.protocol);
	writer.add(message.rules_version);
	writer.add(message.token);
	writer.add(message.tick_count);
}
void write(Writer& writer, const Resumed& message) { writer.add(message.command_count); }
void write(Writer&, const Leave&) {}

void read(Reader& reader, Hello& message)
{
	message.protocol = reader.read_u32();
	// the rest may be something else then
	if (message.protocol != protocol_version)
	{
		reader.take_rest();
		return;
	}
	message.rules_version = reader.read_u32();
	message.name = clean_text(reader.read_text(max_settings_size), max_name_size);
	message.key = reader.read_u64();
}
void read(Reader& reader, Refusal& message) { message.reason = clean_text(reader.read_text(max_settings_size), max_reason_size); }
void read(Reader& reader, Lobby& message)
{
	message.settings = reader.read_text(max_settings_size);
	for (std::string& name : message.names) name = clean_text(reader.read_text(max_settings_size), max_name_size);
	message.player = reader.read_u8();
	if (message.player == 0 || message.player > max_player_count) throw std::runtime_error("A message has an unknown player");
}
void read(Reader& reader, Wish& message)
{
	message.color = reader.read_u32();
	message.team = reader.read_u32();
	message.civilization = reader.read_u32();
}
void read(Reader& reader, Chat& message)
{
	message.player = reader.read_u8();
	if (message.player > max_player_count) throw std::runtime_error("A message has an unknown player");
	message.text = clean_text(reader.read_text(max_settings_size), max_chat_size);
}
void read(Reader& reader, Start& message)
{
	message.settings = reader.read_text(max_settings_size);
	message.token = reader.read_u64();
}
void read(Reader& reader, Loaded& message) { message.hash = reader.read_u64(); }
void read(Reader& reader, Commands& message) { message.commands = sim::read_commands(reader.take_rest()); }
void read(Reader& reader, Progress& message)
{
	message.tick_count = reader.read_u64();
	if (reader.read_bool()) message.hash = reader.read_u64();
}
void read(Reader& reader, Pause& message) { message.is_paused = reader.read_bool(); }
void read(Reader& reader, Speed& message)
{
	message.speed = reader.read_u32();
	if (message.speed == 0 || message.speed > 16) throw std::runtime_error("A message has an invalid speed");
}
void read(Reader& reader, Ping& message) { message.command_count = reader.read_u64(); }
void read(Reader& reader, Resume& message)
{
	message.protocol = reader.read_u32();
	message.rules_version = reader.read_u32();
	message.token = reader.read_u64();
	message.tick_count = reader.read_u64();
}
void read(Reader& reader, Resumed& message) { message.command_count = reader.read_u64(); }
void read(Reader&, Leave&) {}

template<std::size_t... indices>
Message make_message(std::size_t index, std::index_sequence<indices...>)
{
	Message message;
	((index == indices ? void(message.emplace<indices>()) : void()), ...);
	return message;
}
} // namespace

std::vector<std::byte> write_message(const Message& message)
{
	Writer writer;
	writer.add(uint8_t(message.index()));
	std::visit([&](const auto& content) { write(writer, content); }, message);
	return std::move(writer.data);
}

Message read_message(std::span<const std::byte> data)
{
	Reader reader(data);
	const std::size_t index = reader.read_u8();
	if (index >= std::variant_size_v<Message>) throw std::runtime_error("This is an unknown message");
	Message message = make_message(index, std::make_index_sequence<std::variant_size_v<Message>>());
	std::visit([&](auto& content) { read(reader, content); }, message);
	if (!reader.is_at_end()) throw std::runtime_error("A message is followed by unknown data");
	return message;
}

std::string clean_text(std::string text, std::size_t max_size)
{
	std::erase_if(text, [](char c) { return uint8_t(c) < 32 || uint8_t(c) == 127; });
	if (text.size() <= max_size) return text;
	// not in the middle of a character
	std::size_t end = max_size;
	while (end > 0 && (uint8_t(text[end]) & 0xc0) == 0x80) end--;
	text.resize(end);
	return text;
}
} // namespace net
