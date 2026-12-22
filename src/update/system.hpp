#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

// What updates need from the operating system. Only Windows has them so far.
namespace update
{
// ECDSA with the curve P-256 and SHA-256; the signature are its two numbers, the key the point's coordinates, both in hexadecimal digits
bool is_signed(std::string_view data, std::string_view signature, std::string_view public_key);
// in lower case hexadecimal digits; throws an UpdateError if the file can't be read
std::string get_sha256(const std::filesystem::path& path);
// Gives the parts of the file as they arrive. Throws an UpdateError if it can't be loaded, is larger than allowed, or was stopped.
void download(const std::string& url, uint64_t max_byte_size, const std::function<void(std::span<const std::byte>)>& receive, const std::stop_token& stop);

// whether this program was put here by its installer, which can also replace it
bool is_installed();
// Tells the installer that the program runs, up to the end of the process. Returns false if the installer is replacing it right now.
bool register_running_program(std::string_view product);
// It waits for the end of this process. Returns false if it can't be started, or if the system is shutting down.
bool start_installer(const std::filesystem::path& path, bool starts_program_again);
} // namespace update
