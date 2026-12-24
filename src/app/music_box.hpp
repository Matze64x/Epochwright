#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <random>
#include <vector>

#include <SDL3/SDL.h>

#include "app/game_data.hpp"
#include "music/player.hpp"
#include "music/recording.hpp"

namespace app
{
// Plays the theme in the menu, and in a game its pieces one after the other in a random order. Without a sound device, it is silent until there is one.
class MusicBox
{
public:
	MusicBox(const GameData& data, float volume);
	~MusicBox();
	MusicBox(const MusicBox&) = delete;
	MusicBox& operator=(const MusicBox&) = delete;

	// has to be called every frame
	void update();
	void set_mood(music::Mood new_mood);
	// what is played fades out if it changes
	void set_in_game(bool is_in_game);
	// from 0 to 1
	float get_volume() const { return volume; }
	void set_volume(float new_volume);

private:
	struct StreamDeleter
	{
		void operator()(SDL_AudioStream* stream) const { SDL_DestroyAudioStream(stream); }
	};

	std::filesystem::path directory;
	std::vector<formats::MusicEntry> entries;
	// instead of the entries in the second game
	std::vector<std::filesystem::path> recordings;
	std::minstd_rand random;
	float volume;
	// those that are still to come, the next one at the end
	std::vector<std::size_t> playlist;
	std::optional<std::size_t> last_piece;
	std::shared_ptr<const formats::DlsCollection> system_instruments;
	bool has_system_instruments = false;
	// reading the instruments takes a while
	struct Piece
	{
		// one of the two
		std::unique_ptr<music::Player> player;
		std::unique_ptr<music::Recording> recording;
	};
	std::future<Piece> next_player;
	uint64_t next_start = 0;
	uint64_t last_attempt = 0;
	std::atomic<music::Mood> mood = music::Mood::Calm;
	std::atomic<bool> is_playing = false;
	std::atomic<bool> is_in_game = false;
	// Belong to the thread that fills the stream, others have to lock it before. The stream goes first.
	Piece piece;
	std::unique_ptr<music::Recording> theme;
	float player_gain = 1.0f;
	float theme_gain = 0.0f;
	std::vector<float> theme_samples;
	std::vector<float> samples;
	std::unique_ptr<SDL_AudioStream, StreamDeleter> stream;

	bool open_device();
	void load_theme(const GameData& data);
	void load_next();
	void fill(SDL_AudioStream* target, int byte_count);
};
} // namespace app
