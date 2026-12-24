#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "app/installation.hpp"
#include "app/ui.hpp"
#include "app/viewer.hpp"

namespace app
{
// Asks where one of the games is installed. It can't use any of the game's pictures yet.
class SetupScreen : public Viewer
{
public:
	// the current directory if there is one, which can be kept; the message tells what is wrong with it
	SetupScreen(const UiFonts& fonts, Game game, std::optional<std::filesystem::path> current, std::string message);

	void handle_input(const vkte::EventHandler& event_handler, float seconds) override;
	render::View get_view(vk::Extent2D) const override { return {}; }
	void draw_debug_ui() override {}
	void draw_overlay() override;
	// without a choice, unless there is a result
	bool is_done() const override { return is_closing || result; }

	// contains the game
	const std::optional<std::filesystem::path>& get_result() const { return result; }

private:
	// The system's dialog answers from another thread, maybe after this screen is gone.
	struct DialogAnswer
	{
		std::mutex mutex;
		std::optional<std::string> directory;
		std::optional<std::string> error;
	};

	UiFonts fonts;
	Game game;
	std::optional<std::filesystem::path> current;
	std::vector<std::filesystem::path> installations;
	std::array<char, 1024> directory{};
	std::string message;
	std::shared_ptr<DialogAnswer> answer = std::make_shared<DialogAnswer>();
	std::optional<std::filesystem::path> result;
	bool is_closing = false;

	void set_directory(const std::string& new_directory);
	void open_dialog();
	void take_answer();
	void accept();
};
} // namespace app
