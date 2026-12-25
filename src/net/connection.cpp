#include "net/connection.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <cerrno>
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace net
{
namespace
{
constexpr std::size_t length_size = 4;
// Somebody who takes nothing anymore is gone.
constexpr std::size_t max_outgoing_size = std::size_t(16) << 20;
// so that one connection can't keep an update busy forever
constexpr std::size_t max_received_per_update = std::size_t(4) << 20;
constexpr std::chrono::seconds connect_time(10);

#ifdef _WIN32
using NativeSocket = SOCKET;
using Length = int;
constexpr int send_flags = 0;

void start_sockets()
{
	static const int result = []
	{
		WSADATA data;
		return WSAStartup(MAKEWORD(2, 2), &data);
	}();
	if (result != 0) throw std::runtime_error("The network can't be used");
}
bool would_block()
{
	const int error = WSAGetLastError();
	return error == WSAEWOULDBLOCK || error == WSAEINTR;
}
bool is_connecting() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool set_nonblocking(NativeSocket socket)
{
	u_long is_nonblocking = 1;
	return ioctlsocket(socket, FIONBIO, &is_nonblocking) == 0;
}
int poll_socket(pollfd& entry, int milliseconds) { return WSAPoll(&entry, 1, milliseconds); }
#else
using NativeSocket = int;
using Length = std::size_t;
// otherwise a closed connection ends the program
#ifdef MSG_NOSIGNAL
constexpr int send_flags = MSG_NOSIGNAL;
#else
constexpr int send_flags = 0;
#endif

void start_sockets() {}
bool would_block() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool is_connecting() { return errno == EINPROGRESS; }
bool set_nonblocking(NativeSocket socket) { return fcntl(socket, F_SETFL, fcntl(socket, F_GETFL, 0) | O_NONBLOCK) == 0; }
int poll_socket(pollfd& entry, int milliseconds) { return poll(&entry, 1, milliseconds); }
#endif

NativeSocket to_native(const Socket& socket) { return NativeSocket(socket.get()); }

Socket make_socket(int family)
{
	const NativeSocket native = ::socket(family, SOCK_STREAM, IPPROTO_TCP);
	Socket socket{Socket::Handle(native)};
#ifndef _WIN32
	if (native < 0) return Socket();
#endif
	if (socket.is_valid() && !set_nonblocking(native)) return Socket();
	return socket;
}

template<class Value>
void set_option(const Socket& socket, int level, int name, Value value)
{
	// it only gets slower or less convenient without them
	setsockopt(to_native(socket), level, name, reinterpret_cast<const char*>(&value), sizeof(value));
}
} // namespace

Socket::Socket(Socket&& other) noexcept : handle(std::exchange(other.handle, none)) {}

Socket& Socket::operator=(Socket&& other) noexcept
{
	if (this == &other) return *this;
	close();
	handle = std::exchange(other.handle, none);
	return *this;
}

void Socket::close()
{
	if (handle == none) return;
#ifdef _WIN32
	closesocket(NativeSocket(handle));
#else
	::close(NativeSocket(handle));
#endif
	handle = none;
}

Connection::Connection(Socket new_socket) : socket(std::move(new_socket))
{
	// commands are small and shouldn't wait for more
	set_option(socket, IPPROTO_TCP, TCP_NODELAY, int(1));
}

void Connection::send(std::span<const std::byte> message)
{
	if (!is_open()) return;
	if (message.size() > max_message_size || outgoing.size() + message.size() > max_outgoing_size)
	{
		socket.close();
		return;
	}
	for (std::size_t i = 0; i < length_size; i++) outgoing.push_back(std::byte(message.size() >> (8 * i) & 0xff));
	outgoing.insert(outgoing.end(), message.begin(), message.end());
	// not only in the next frame
	flush();
}

void Connection::flush()
{
	std::size_t sent = 0;
	while (is_open() && sent < outgoing.size())
	{
		const auto count = ::send(to_native(socket), reinterpret_cast<const char*>(outgoing.data() + sent), Length(outgoing.size() - sent), send_flags);
		if (count > 0) sent += std::size_t(count);
		else if (count < 0 && would_block()) break;
		else socket.close();
	}
	outgoing.erase(outgoing.begin(), outgoing.begin() + std::ptrdiff_t(sent));
}

void Connection::receive()
{
	std::array<std::byte, 16384> buffer;
	for (std::size_t received = 0; is_open() && received < max_received_per_update;)
	{
		const auto count = recv(to_native(socket), reinterpret_cast<char*>(buffer.data()), Length(buffer.size()), 0);
		if (count > 0)
		{
			received += std::size_t(count);
			incoming.insert(incoming.end(), buffer.begin(), buffer.begin() + std::ptrdiff_t(count));
		}
		else if (count < 0 && would_block()) break;
		else socket.close();
	}
}

void Connection::split()
{
	std::size_t start = 0;
	while (incoming.size() - start >= length_size)
	{
		std::size_t length = 0;
		for (std::size_t i = 0; i < length_size; i++) length |= std::size_t(incoming[start + i]) << (8 * i);
		if (length > max_message_size)
		{
			socket.close();
			incoming.clear();
			return;
		}
		if (incoming.size() - start - length_size < length) break;
		const auto first = incoming.begin() + std::ptrdiff_t(start + length_size);
		messages.emplace_back(first, first + std::ptrdiff_t(length));
		start += length_size + length;
	}
	incoming.erase(incoming.begin(), incoming.begin() + std::ptrdiff_t(start));
}

void Connection::update()
{
	// first what may be the last thing that arrives, as sending to somebody who has left can lose it
	receive();
	flush();
	split();
}

std::optional<std::vector<std::byte>> Connection::take_message()
{
	if (messages.empty()) return std::nullopt;
	std::vector<std::byte> message = std::move(messages.front());
	messages.pop_front();
	return message;
}

void Connection::finish()
{
	flush();
	// if something is left there, the other side may not get the last message
	if (is_open()) receive();
	// what is still on its way arrives
#ifdef _WIN32
	if (is_open()) shutdown(to_native(socket), SD_SEND);
#else
	if (is_open()) shutdown(to_native(socket), SHUT_WR);
#endif
}

void Connection::wait_for_end(std::chrono::steady_clock::time_point end)
{
	while (is_open() && std::chrono::steady_clock::now() < end)
	{
		pollfd entry{.fd = to_native(socket), .events = POLLIN, .revents = 0};
		poll_socket(entry, 10);
		// closes it when the other side has
		receive();
		incoming.clear();
	}
	socket.close();
}

void Connection::close()
{
	finish();
	socket.close();
}

Listener::Listener(uint16_t wanted_port, bool only_here)
{
	start_sockets();
	const auto listen_at = [&](int family, const auto& address)
	{
		socket = make_socket(family);
		if (!socket.is_valid()) return false;
		// with this one, it takes both kinds of addresses
		if (family == AF_INET6) set_option(socket, IPPROTO_IPV6, IPV6_V6ONLY, int(0));
#ifdef _WIN32
		set_option(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, int(1));
#else
		// the port of a game that was just closed
		set_option(socket, SOL_SOCKET, SO_REUSEADDR, int(1));
#endif
		return bind(to_native(socket), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 && listen(to_native(socket), 8) == 0;
	};
	sockaddr_in6 address6{};
	address6.sin6_family = AF_INET6;
	address6.sin6_port = htons(wanted_port);
	sockaddr_in address4{};
	address4.sin_family = AF_INET;
	address4.sin_port = htons(wanted_port);
	if (only_here) address4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if ((only_here || !listen_at(AF_INET6, address6)) && !listen_at(AF_INET, address4)) throw std::runtime_error(std::format("Port {} can't be used; maybe another game uses it", wanted_port));
	sockaddr_storage own{};
	socklen_t size = sizeof(own);
	if (getsockname(to_native(socket), reinterpret_cast<sockaddr*>(&own), &size) != 0) throw std::runtime_error("The network can't be used");
	// both kinds have it at the same place
	port = ntohs(reinterpret_cast<const sockaddr_in*>(&own)->sin_port);
}

std::optional<Connection> Listener::accept()
{
	const NativeSocket native = ::accept(to_native(socket), nullptr, nullptr);
#ifdef _WIN32
	if (native == INVALID_SOCKET) return std::nullopt;
#else
	if (native < 0) return std::nullopt;
#endif
	Socket accepted{Socket::Handle(native)};
	if (!set_nonblocking(native)) return std::nullopt;
	return Connection(std::move(accepted));
}

struct Connector::State
{
	std::mutex mutex;
	// guarded by the mutex
	Socket socket;
	std::string error;
	std::atomic<bool> is_done = false;
	std::atomic<bool> is_cancelled = false;
};

namespace
{
// an invalid one if nobody answers
Socket connect_to(const addrinfo& address, const std::atomic<bool>& is_cancelled)
{
	Socket socket = make_socket(address.ai_family);
	if (!socket.is_valid()) return Socket();
	if (connect(to_native(socket), address.ai_addr, socklen_t(address.ai_addrlen)) == 0) return socket;
	if (!is_connecting()) return Socket();
	const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + connect_time;
	while (!is_cancelled && std::chrono::steady_clock::now() < end)
	{
		pollfd entry{.fd = to_native(socket), .events = POLLOUT, .revents = 0};
		if (poll_socket(entry, 100) <= 0) continue;
		int error = 0;
		socklen_t size = sizeof(error);
		if (getsockopt(to_native(socket), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0 || error != 0 || (entry.revents & (POLLERR | POLLHUP)) != 0) return Socket();
		return socket;
	}
	return Socket();
}
} // namespace

Connector::Connector(std::string_view text) : state(std::make_shared<State>())
{
	start_sockets();
	const std::optional<Address> address = parse_address(text);
	if (!address)
	{
		state->error = "This is not an address";
		state->is_done = true;
		return;
	}
	// It goes on by itself if nobody waits for it anymore, as looking up a name can't be cancelled.
	std::thread([shared = state, address = *address]
	{
		addrinfo hints{};
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = SOCK_STREAM;
		addrinfo* found = nullptr;
		Socket socket;
		std::string error;
		if (getaddrinfo(address.host.c_str(), std::to_string(address.port).c_str(), &hints, &found) != 0) error = std::format("There is no computer called {}", address.host);
		else
		{
			for (const addrinfo* entry = found; entry && !socket.is_valid(); entry = entry->ai_next) socket = connect_to(*entry, shared->is_cancelled);
			freeaddrinfo(found);
			if (!socket.is_valid()) error = std::format("Nobody answers at {}, port {}", address.host, address.port);
		}
		const std::lock_guard lock(shared->mutex);
		shared->socket = std::move(socket);
		shared->error = std::move(error);
		shared->is_done = true;
	}).detach();
}

Connector::~Connector()
{
	state->is_cancelled = true;
}

bool Connector::is_done() const
{
	return state->is_done;
}

std::optional<Connection> Connector::take()
{
	const std::lock_guard lock(state->mutex);
	if (!state->is_done || !state->socket.is_valid()) return std::nullopt;
	return Connection(std::move(state->socket));
}

std::string Connector::get_error() const
{
	const std::lock_guard lock(state->mutex);
	return state->error;
}

std::optional<Address> parse_address(std::string_view text)
{
	while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
	while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
	Address address;
	std::string_view port;
	if (text.starts_with('['))
	{
		const std::size_t end = text.find(']');
		if (end == std::string_view::npos) return std::nullopt;
		address.host = text.substr(1, end - 1);
		text.remove_prefix(end + 1);
		if (!text.empty() && !text.starts_with(':')) return std::nullopt;
		if (!text.empty()) port = text.substr(1);
		if (!text.empty() && port.empty()) return std::nullopt;
	}
	else if (std::ranges::count(text, ':') == 1)
	{
		const std::size_t colon = text.find(':');
		address.host = text.substr(0, colon);
		port = text.substr(colon + 1);
		if (port.empty()) return std::nullopt;
	}
	else address.host = text;
	if (address.host.empty() || address.host.contains(' ')) return std::nullopt;
	if (port.empty()) return address;
	const auto [end, error] = std::from_chars(port.data(), port.data() + port.size(), address.port);
	if (error != std::errc() || end != port.data() + port.size() || address.port == 0) return std::nullopt;
	return address;
}

bool is_tailscale_address(std::string_view address)
{
	if (!address.starts_with("100.")) return false;
	address.remove_prefix(4);
	uint32_t second = 0;
	const auto [end, error] = std::from_chars(address.data(), address.data() + address.size(), second);
	return error == std::errc() && end != address.data() + address.size() && *end == '.' && second >= 64 && second < 128;
}

std::vector<std::string> find_own_addresses()
{
	std::vector<std::string> addresses;
	const auto add = [&](const sockaddr* address)
	{
		// those of IPv6 are too long to tell anybody
		if (!address || address->sa_family != AF_INET) return;
		std::array<char, INET_ADDRSTRLEN> text{};
		if (!inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(address)->sin_addr, text.data(), socklen_t(text.size()))) return;
		const std::string result(text.data());
		// only this machine, or without a network
		if (!result.starts_with("127.") && !result.starts_with("169.254.") && !std::ranges::contains(addresses, result)) addresses.push_back(result);
	};
#ifdef _WIN32
	ULONG size = 32768;
	std::vector<std::byte> buffer;
	ULONG result = ERROR_BUFFER_OVERFLOW;
	for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; attempt++)
	{
		buffer.resize(size);
		result = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
	}
	if (result != NO_ERROR) return addresses;
	for (const IP_ADAPTER_ADDRESSES* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next)
	{
		if (adapter->OperStatus != IfOperStatusUp) continue;
		for (const IP_ADAPTER_UNICAST_ADDRESS* address = adapter->FirstUnicastAddress; address; address = address->Next) add(address->Address.lpSockaddr);
	}
#else
	ifaddrs* interfaces = nullptr;
	if (getifaddrs(&interfaces) != 0) return addresses;
	for (const ifaddrs* entry = interfaces; entry; entry = entry->ifa_next)
	{
		if ((entry->ifa_flags & IFF_UP) != 0) add(entry->ifa_addr);
	}
	freeifaddrs(interfaces);
#endif
	return addresses;
}
} // namespace net
