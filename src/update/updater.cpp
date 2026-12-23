#include "update/updater.hpp"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <fstream>
#include <span>
#include <system_error>
#include <utility>

#include "update/system.hpp"

namespace update
{
namespace
{
constexpr std::chrono::hours time_between_checks{1};
constexpr uint64_t max_manifest_size = 1 << 16;

bool is_intact(const std::filesystem::path& path, const Manifest& manifest)
{
	std::error_code error;
	return std::filesystem::file_size(path, error) == manifest.byte_size && !error && get_sha256(path) == manifest.sha256;
}
} // namespace

Updater::Updater(Settings new_settings) : settings(std::move(new_settings)), thread([this](const std::stop_token& stop) { run(stop); })
{
}

Updater::Status Updater::get_status()
{
	const std::scoped_lock lock(mutex);
	return status;
}

std::optional<std::filesystem::path> Updater::get_installer()
{
	const std::optional<Manifest> release = get_status().release;
	if (!release) return std::nullopt;
	try
	{
		const std::filesystem::path path = get_path(*release);
		return is_intact(path, *release) ? std::optional(path) : std::nullopt;
	}
	catch (const UpdateError&)
	{
		return std::nullopt;
	}
}

void Updater::run(const std::stop_token& stop)
{
	std::condition_variable_any condition;
	std::mutex wait_mutex;
	while (!stop.stop_requested())
	{
		std::string error;
		try
		{
			check(stop);
		}
		catch (const std::exception& e)
		{
			error = e.what();
		}
		{
			const std::scoped_lock lock(mutex);
			status.is_downloading = false;
			status.error = std::move(error);
		}
		std::unique_lock lock(wait_mutex);
		condition.wait_for(lock, stop, time_between_checks, [] { return false; });
	}
}

void Updater::check(const std::stop_token& stop)
{
	std::string text;
	download(settings.url, max_manifest_size, [&](std::span<const std::byte> part) { text.append(reinterpret_cast<const char*>(part.data()), part.size()); }, stop);
	const Manifest manifest = parse_manifest(text, settings.product, settings.public_key);
	{
		const std::scoped_lock lock(mutex);
		if (status.release && status.release->version >= manifest.version) return;
	}
	if (manifest.version <= settings.version)
	{
		// it has been installed
		remove_other_files("");
		return;
	}
	const std::filesystem::path path = get_path(manifest);
	if (!is_intact(path, manifest))
	{
		{
			const std::scoped_lock lock(mutex);
			status.is_downloading = true;
		}
		std::filesystem::create_directories(settings.directory);
		std::filesystem::path partial_path = path;
		partial_path += ".part";
		std::ofstream file(partial_path, std::ios::binary);
		const std::string url = settings.url.substr(0, settings.url.rfind('/') + 1) + manifest.file_name;
		download(url, manifest.byte_size, [&](std::span<const std::byte> part) { file.write(reinterpret_cast<const char*>(part.data()), std::streamsize(part.size())); }, stop);
		file.close();
		if (!file) throw UpdateError("The update can't be written to " + settings.directory.string());
		if (!is_intact(partial_path, manifest))
		{
			std::error_code error;
			std::filesystem::remove(partial_path, error);
			throw UpdateError("The update was not loaded completely");
		}
		std::filesystem::rename(partial_path, path);
	}
	{
		const std::scoped_lock lock(mutex);
		status.release = manifest;
	}
	// until now, the last one could be installed
	remove_other_files(manifest.file_name);
}

// installers of older releases
void Updater::remove_other_files(const std::string& file_name) const
{
	std::error_code error;
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(settings.directory, error))
	{
		const bool is_installer = entry.path().extension() == ".exe" || entry.path().extension() == ".part";
		std::error_code remove_error;
		if (is_installer && entry.path().filename() != file_name) std::filesystem::remove(entry.path(), remove_error);
	}
}
} // namespace update
