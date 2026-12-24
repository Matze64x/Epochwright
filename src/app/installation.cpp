#include "app/installation.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cstdlib>
#endif

namespace app
{
namespace
{
// on drive C, of any of the games
constexpr std::array usual_places{
	"GOG Games/Empire Earth Gold", "Program Files (x86)/GOG Galaxy/Games/Empire Earth Gold", "Sierra/Empire Earth", "Program Files (x86)/Sierra/Empire Earth",
	"GOG Games/Empire Earth 2 Gold", "Program Files (x86)/GOG Galaxy/Games/Empire Earth 2 Gold", "GOG Games/Empire Earth II Gold", "Program Files (x86)/GOG Galaxy/Games/Empire Earth II Gold", "Sierra/Empire Earth II", "Program Files (x86)/Sierra/Empire Earth II"};

bool is_there(const std::filesystem::path& path)
{
	std::error_code error;
	return std::filesystem::exists(path, error);
}

#ifdef _WIN32
std::optional<std::wstring> read_registry_string(HKEY key, const std::wstring& sub_key, const wchar_t* name)
{
	DWORD size = 0;
	if (RegGetValueW(key, sub_key.c_str(), name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) return std::nullopt;
	std::wstring value(size / sizeof(wchar_t), L'\0');
	if (RegGetValueW(key, sub_key.c_str(), name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return std::nullopt;
	// the size includes the terminator
	value.resize(value.find(L'\0') == std::wstring::npos ? value.size() : value.find(L'\0'));
	return value;
}

// the directories that are registered below the key, one per sub key
void add_registered_directories(std::vector<std::filesystem::path>& places, HKEY root, const wchar_t* path, REGSAM view, const wchar_t* name_value, const wchar_t* directory_value)
{
	HKEY key = nullptr;
	if (RegOpenKeyExW(root, path, 0, KEY_READ | view, &key) != ERROR_SUCCESS) return;
	std::array<wchar_t, 256> sub_key{};
	for (DWORD i = 0;; i++)
	{
		DWORD length = DWORD(sub_key.size());
		if (RegEnumKeyExW(key, i, sub_key.data(), &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
		const std::optional<std::wstring> name = read_registry_string(key, sub_key.data(), name_value);
		if (!name || !name->contains(L"Empire Earth")) continue;
		const std::optional<std::wstring> directory = read_registry_string(key, sub_key.data(), directory_value);
		if (directory && !directory->empty()) places.emplace_back(*directory);
	}
	RegCloseKey(key);
}

void add_registered_places(std::vector<std::filesystem::path>& places)
{
	add_registered_directories(places, HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games", KEY_WOW64_32KEY, L"gameName", L"path");
	constexpr const wchar_t* uninstall_path = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
	for (HKEY const root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER})
	{
		for (const REGSAM view : {KEY_WOW64_32KEY, KEY_WOW64_64KEY}) add_registered_directories(places, root, uninstall_path, view, L"DisplayName", L"InstallLocation");
	}
}
#else
void add_directories_in(std::vector<std::filesystem::path>& places, const std::filesystem::path& directory)
{
	std::error_code error;
	for (std::filesystem::directory_iterator entry(directory, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
	{
		std::error_code type_error;
		if (entry->is_directory(type_error)) places.push_back(entry->path());
	}
}

// what Wine and the launchers that use it have installed: either the game itself, or a directory with Windows' drive C
void add_wine_places(std::vector<std::filesystem::path>& places)
{
	std::vector<std::filesystem::path> directories;
	if (const char* const prefix = std::getenv("WINEPREFIX")) directories.emplace_back(prefix);
	if (const char* const home_path = std::getenv("HOME"))
	{
		const std::filesystem::path home = home_path;
		directories.push_back(home / ".wine");
		// of Lutris and Heroic
		for (const char* const parent : {"Games", "Games/Heroic", "Games/Heroic/Prefixes", "Games/Heroic/Prefixes/default"}) add_directories_in(directories, home / parent);
	}
	for (const std::filesystem::path& directory : directories)
	{
		places.push_back(directory);
		for (const char* const place : usual_places) places.push_back(directory / "drive_c" / place);
	}
}
#endif

std::expected<std::filesystem::path, std::string> find_sequel_in(const std::filesystem::path& chosen, Game game)
{
	// both have the same archives
	const bool is_third = game == Game::Third;
	const char* const program = is_third ? "EE3.exe" : "EE2.exe";
	const char* const usual_name = is_third ? "Empire Earth III" : "Empire Earth II Gold";
	const std::filesystem::path directory = chosen.has_filename() ? chosen : chosen.parent_path();
	for (const std::filesystem::path& candidate : {directory, directory / usual_name, directory.parent_path()})
	{
		const std::filesystem::path archives = candidate / "zips";
		if (!candidate.empty() && is_there(candidate / program) && is_there(archives / "db.zip") && is_there(archives / "graphics.zip") && is_there(archives / "textures.zip")) return candidate;
	}
	return std::unexpected(std::format("Empire Earth {} isn't in this folder. It is the one that contains \"{}\" and \"zips\".", is_third ? "III" : "II", program));
}
} // namespace

std::expected<std::filesystem::path, std::string> find_game_in(const std::filesystem::path& chosen, Game game)
{
	if (chosen.empty() || !is_there(chosen)) return std::unexpected("This folder doesn't exist.");
	if (game != Game::First) return find_sequel_in(chosen, game);
	bool has_expansion = false;
	bool has_unpacked_game = false;
	// a trailing separator would hide the parent
	const std::filesystem::path directory = chosen.has_filename() ? chosen : chosen.parent_path();
	for (const std::filesystem::path& candidate : {directory, directory / "Empire Earth", directory.parent_path()})
	{
		if (candidate.empty() || !is_there(candidate / "Data" / "data.ssa")) continue;
		// both games have the same files, except for the program
		if (is_there(candidate / "EE-AOC.exe") && !is_there(candidate / "Empire Earth.exe")) has_expansion = true;
		else if (!is_there(candidate / "Language.dll")) has_unpacked_game = true;
		else return candidate;
	}
	if (has_expansion) return std::unexpected("This is the expansion, The Art of Conquest. Choose the folder of Empire Earth itself.");
	if (has_unpacked_game) return std::unexpected("This copy of Empire Earth is incomplete: Language.dll is missing.");
	return std::unexpected("Empire Earth isn't in this folder. It is the one that contains \"Empire Earth.exe\" and \"Data\".");
}

std::optional<std::filesystem::path> find_expansion(const std::filesystem::path& game_directory)
{
	const std::filesystem::path directory = game_directory.has_filename() ? game_directory : game_directory.parent_path();
	std::error_code error;
	const std::filesystem::path absolute = std::filesystem::absolute(directory, error);
	if (error) return std::nullopt;
	for (const std::filesystem::path& place : {absolute.parent_path(), absolute})
	{
		const std::filesystem::path expansion = place / "Empire Earth - The Art of Conquest";
		if (is_there(expansion / "Data" / "data.ssa") && is_there(expansion / "Language.dll")) return expansion;
	}
	return std::nullopt;
}

std::vector<std::filesystem::path> find_installations(Game game)
{
	std::vector<std::filesystem::path> places{".", "gamedata/Empire Earth", "gamedata/Empire Earth 2", "gamedata/Empire Earth 3"};
#ifdef _WIN32
	add_registered_places(places);
	for (const char* const place : usual_places) places.push_back(std::filesystem::path("C:/") / place);
#else
	add_wine_places(places);
#endif
	std::vector<std::filesystem::path> installations;
	for (const std::filesystem::path& place : places)
	{
		const std::expected<std::filesystem::path, std::string> found = find_game_in(place, game);
		if (!found) continue;
		std::error_code error;
		const std::filesystem::path path = std::filesystem::canonical(*found, error);
		if (!error && std::ranges::find(installations, path) == installations.end()) installations.push_back(path);
	}
	return installations;
}
} // namespace app
