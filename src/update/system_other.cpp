#include "update/manifest.hpp"
#include "update/system.hpp"

namespace update
{
bool is_signed(std::string_view, std::string_view, std::string_view)
{
	return false;
}

std::string get_sha256(const std::filesystem::path&)
{
	throw UpdateError("There are no updates for this system");
}

void download(const std::string&, uint64_t, const std::function<void(std::span<const std::byte>)>&, const std::stop_token&)
{
	throw UpdateError("There are no updates for this system");
}

bool is_installed()
{
	return false;
}

bool register_running_program(std::string_view)
{
	return true;
}

bool start_installer(const std::filesystem::path&, bool)
{
	return false;
}
} // namespace update
