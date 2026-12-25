#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace net
{
// for whoever leaves, until the others know
constexpr std::chrono::milliseconds max_goodbye(200);
constexpr uint16_t default_port = 27750;
// a message that is longer closes the connection
constexpr std::size_t max_message_size = std::size_t(1) << 20;

// owns a socket of the system
class Socket
{
public:
	using Handle = std::uintptr_t;
	static constexpr Handle none = ~Handle(0);

	Socket() = default;
	explicit Socket(Handle handle) : handle(handle) {}
	~Socket() { close(); }
	Socket(Socket&& other) noexcept;
	Socket& operator=(Socket&& other) noexcept;

	Handle get() const { return handle; }
	bool is_valid() const { return handle != none; }
	void close();

private:
	Handle handle = none;
};

// Sends and receives whole messages over TCP, in order. Nothing waits; update() does what is possible right now.
class Connection
{
public:
	explicit Connection(Socket socket);

	void send(std::span<const std::byte> message);
	void update();
	// what has arrived can still be taken after it was closed
	std::optional<std::vector<std::byte>> take_message();
	bool is_open() const { return socket.is_valid(); }
	// how much couldn't be sent yet
	std::size_t get_waiting_size() const { return outgoing.size(); }
	// tries to send the rest first
	// The other side may lose the last message if it sends something itself in the meantime.
	void close();
	// The same in two steps without that: nothing is sent after the first one, and the second one waits until the other side has closed its end as well.
	void finish();
	void wait_for_end(std::chrono::steady_clock::time_point end);

private:
	Socket socket;
	std::vector<std::byte> outgoing;
	std::vector<std::byte> incoming;
	std::deque<std::vector<std::byte>> messages;

	void flush();
	void receive();
	void split();
};

// where others can connect to
class Listener
{
public:
	// 0 takes any free port, and only_here only takes connections from this machine; throws a std::runtime_error if the port can't be used
	explicit Listener(uint16_t port, bool only_here = false);

	std::optional<Connection> accept();
	uint16_t get_port() const { return port; }

private:
	Socket socket;
	uint16_t port = 0;
};

// Connects in the background, as looking up a name and connecting take a while.
class Connector
{
public:
	// a name or address, with ":port" if it isn't the default one
	explicit Connector(std::string_view address);
	~Connector();
	Connector(const Connector&) = delete;
	Connector& operator=(const Connector&) = delete;

	bool is_done() const;
	// none if it isn't done or failed
	std::optional<Connection> take();
	// why it failed; empty if it didn't
	std::string get_error() const;

private:
	struct State;
	std::shared_ptr<State> state;
};

struct Address
{
	std::string host;
	uint16_t port = default_port;
};
// "host", "host:port", "[ipv6]:port" or just an IPv6 address; none if it is none of them
std::optional<Address> parse_address(std::string_view text);
// under which others may reach this machine, without those that only work on itself
std::vector<std::string> find_own_addresses();
// that Tailscale gives, from 100.64.0.0/10
bool is_tailscale_address(std::string_view address);
} // namespace net
