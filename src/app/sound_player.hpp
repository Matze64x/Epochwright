#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <SDL3/SDL.h>

#include "app/game_data.hpp"

namespace app
{
// Plays the game's sounds, which it loads when they are first needed. Without a sound device, it is silent until there is one.
class SoundPlayer
{
public:
	explicit SoundPlayer(const GameData& data);
	~SoundPlayer();
	SoundPlayer(const SoundPlayer&) = delete;
	SoundPlayer& operator=(const SoundPlayer&) = delete;

	// by formats::SoundEntry::number; the gain is relative to its usual volume
	void play(uint32_t number, float gain = 1.0f, bool is_on_map = false);
	// a WAV or MP3 file, once
	void play_file(std::span<const std::byte> file, float gain = 1.0f);
	// The same for what somebody says, one at a time. Returns how many seconds it takes, or 0 if it can't be played.
	float play_voice(std::span<const std::byte> file);
	void stop_voice();
	void pause_voice(bool is_paused);
	// keeps going until another one replaces it; none is silence
	void set_background(std::optional<uint32_t> number);
	// has to be called every frame
	void update();
	// from 0 to 1
	float get_volume() const { return volume; }
	void set_volume(float new_volume);

private:
	struct StreamDeleter
	{
		void operator()(SDL_AudioStream* stream) const { SDL_DestroyAudioStream(stream); }
	};
	using Stream = std::unique_ptr<SDL_AudioStream, StreamDeleter>;
	struct Sound
	{
		SDL_AudioSpec format{};
		std::vector<std::byte> samples;
		float gain = 1.0f;
		uint64_t last_start = 0;
	};

	const GameData& data;
	// 0 while there is none
	SDL_AudioDeviceID device = 0;
	uint64_t last_attempt = 0;
	float volume = 0.7f;
	// none for those that can't be loaded
	std::map<uint32_t, std::optional<Sound>> sounds;
	std::vector<Stream> voices;
	std::optional<uint32_t> background;
	Stream background_stream;
	Stream voice_stream;
	bool is_voice_paused = false;

	bool open_device();
	Sound* find(uint32_t number);
	std::optional<Sound> load(uint32_t number) const;
	static std::optional<Sound> decode(std::span<const std::byte> file);
	Stream start(const Sound& sound, float gain) const;
};
} // namespace app
