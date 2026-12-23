#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/ui.hpp"
#include "sim/replay.hpp"

namespace app
{
struct SavedGame
{
	std::filesystem::path path;
	// what the player called it
	std::string name;
	// the kind of game and how long it has been played, or why it can't be loaded
	std::string details;
	std::string date;
	bool is_usable = false;
};

// where the game is kept that the player has left without saving it; each one replaces the last one
std::filesystem::path get_autosave_path(const std::filesystem::path& directory);
// only tells the log if it isn't possible
void write_autosave(const sim::Replay& replay, const std::filesystem::path& directory);

// The window in which the player saves games under a name of their choice, and loads and deletes them.
class SavedGames
{
public:
	SavedGames(Ui& ui, std::filesystem::path directory) : ui(ui), directory(std::move(directory)) {}

	void open_for_loading();
	// the game is only asked for when the player saves it; the name is a suggestion
	void open_for_saving(const std::string& suggested_name);
	void close() { mode = Mode::Closed; }
	bool is_open() const { return mode != Mode::Closed; }

	struct Result
	{
		// the player wants to continue this one
		std::optional<std::filesystem::path> loaded_game;
		// write_game() should be called
		bool is_saving = false;
	};
	// closes when the player is done
	Result draw();
	// under the chosen name; tells if that isn't possible
	void write_game(const sim::Replay& replay);

private:
	enum class Mode : uint8_t
	{
		Closed,
		Load,
		Save
	};
	// what the player has to confirm
	enum class Question : uint8_t
	{
		None,
		Overwrite,
		Delete
	};

	Ui& ui;
	std::filesystem::path directory;
	Mode mode = Mode::Closed;
	Question question = Question::None;
	// the newest one first
	std::vector<SavedGame> games;
	std::optional<std::size_t> selected;
	// in UTF-8, with the zero at its end
	std::array<char, 80> name{};
	bool wants_focus = false;
	std::string message;

	void open(Mode new_mode);
	void find_games();
	void set_name(std::string_view new_name);
	// where the game with the chosen name is or would be
	std::filesystem::path get_path() const;
	void draw_list(float height);
	void draw_name(Result& result);
	// asks first if there already is one with the name
	void save(Result& result);
	void draw_buttons(Result& result, ImVec2 size);
	void draw_question(Result& result, ImVec2 size);
};

// one that no game has yet, for the match with this name after so many ticks
std::string suggest_name(const std::filesystem::path& directory, std::string_view match_name, uint64_t tick_count);
} // namespace app
