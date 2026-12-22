#include "app/updates.hpp"

#include <algorithm>
#include <system_error>
#include <utility>

#include "app/product.hpp"
#include "sim/replay.hpp"
#include "spdlog/spdlog.h"
#include "update/system.hpp"

namespace app
{
Updates::Updates(std::string url, std::filesystem::path directory, std::filesystem::path save_directory, bool is_automatic) : url(std::move(url)), directory(std::move(directory)), save_directory(std::move(save_directory))
{
	set_automatic(is_automatic);
}

void Updates::set_automatic(bool is_automatic)
{
	if (!is_automatic) updater.reset();
	else if (!updater)
	{
		updater.emplace(update::Updater::Settings{
			.url = url,
			.product = product_id,
			.public_key = update_public_key,
			.version = update::parse_version(product_version).value_or(update::Version()),
			.directory = directory
		});
	}
}

Updates::Status Updates::get_status()
{
	if (!updater) return {};
	const update::Updater::Status status = updater->get_status();
	if (status.release)
	{
		const std::string version = "Version " + update::to_string(status.release->version);
		if (loses_saved_games(*status.release)) return {.text = version + " is ready, but it can't continue your saved games", .can_install = true};
		return {.text = version + " will be installed when you close the game", .can_install = true};
	}
	if (status.is_downloading) return {.text = "A new version is being downloaded..."};
	return {};
}

void Updates::finish()
{
	if (!updater) return;
	const update::Updater::Status status = updater->get_status();
	if (!status.error.empty()) spdlog::info("Updates: {}", status.error);
	if (!status.release || (!restarts && loses_saved_games(*status.release))) return;
	// started with --update-url
	if (!update::is_installed())
	{
		spdlog::info("Updates: version {} is ready, but this program isn't installed", update::to_string(status.release->version));
		return;
	}
	const std::optional<std::filesystem::path> installer = updater->get_installer();
	updater.reset();
	if (installer && update::start_installer(*installer, restarts)) spdlog::info("Updates: installing version {}", update::to_string(status.release->version));
	else spdlog::warn("Updates: version {} can't be installed now", update::to_string(status.release->version));
}

bool Updates::loses_saved_games(const update::Manifest& release) const
{
	if (release.replay_version == sim::replay_version) return false;
	std::error_code error;
	return std::ranges::any_of(std::filesystem::directory_iterator(save_directory, error), [](const std::filesystem::directory_entry& entry) { return entry.path().extension() == ".save"; });
}
} // namespace app
