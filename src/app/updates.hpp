#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "update/updater.hpp"

namespace app
{
// Keeps an installed program up to date: a newer release is loaded in the background and installed when the program ends.
class Updates
{
public:
	// nothing is loaded unless it is automatic
	Updates(std::string url, std::filesystem::path directory, std::filesystem::path save_directory, bool is_automatic);

	bool is_automatic() const { return updater.has_value(); }
	void set_automatic(bool is_automatic);

	struct Status
	{
		std::string text;
		bool can_install = false;
	};
	// for the menu
	Status get_status();
	// the player wants it now, even if it can't continue the saved games; the program has to end then
	void install_and_restart() { restarts = true; }
	// The last thing that the program does; starts the installer if there is something to install.
	void finish();

private:
	std::string url;
	std::filesystem::path directory;
	std::filesystem::path save_directory;
	std::optional<update::Updater> updater;
	bool restarts = false;

	bool loses_saved_games(const update::Manifest& release) const;
};
} // namespace app
