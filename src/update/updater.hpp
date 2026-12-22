#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

#include "update/manifest.hpp"

namespace update
{
// Looks for a newer release in the background, now and every hour, and loads its installer.
class Updater
{
public:
	struct Settings
	{
		// of the newest release's manifest; its installer is next to it
		std::string url;
		std::string product;
		// see parse_manifest()
		std::string public_key;
		Version version;
		// where the installer is written to; nothing else may be in it
		std::filesystem::path directory;
	};

	struct Status
	{
		bool is_downloading = false;
		// what went wrong the last time; it is tried again later
		std::string error;
		// what is ready to be installed
		std::optional<Manifest> release;
	};

	explicit Updater(Settings new_settings);

	Status get_status();
	// The installer of the release that is ready; none if its file was changed or removed since.
	std::optional<std::filesystem::path> get_installer();

private:
	Settings settings;
	std::mutex mutex;
	Status status;
	// the last one, so that it ends before the rest goes
	std::jthread thread;

	void run(const std::stop_token& stop);
	void check(const std::stop_token& stop);
	std::filesystem::path get_path(const Manifest& manifest) const { return settings.directory / manifest.file_name; }
	void remove_other_files(const std::string& file_name) const;
};
} // namespace update
