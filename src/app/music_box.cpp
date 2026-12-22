#include "app/music_box.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <utility>

#include <spdlog/spdlog.h>

namespace app
{
namespace
{
constexpr int sample_rate = 44100;
constexpr uint64_t ms_between_attempts = 3000;
constexpr uint64_t ms_between_pieces = 8000;
} // namespace

MusicBox::MusicBox(const GameData& data, float volume) : directory(data.game_directory / "Data" / "Music"), entries(data.music), random(std::random_device()()), volume(volume)
{
	SDL_InitSubSystem(SDL_INIT_AUDIO);
	open_device();
}

MusicBox::~MusicBox()
{
	stream.reset();
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool MusicBox::open_device()
{
	last_attempt = SDL_GetTicks();
	const SDL_AudioSpec format{.format = SDL_AUDIO_F32, .channels = 2, .freq = sample_rate};
	const auto callback = [](void* user_data, SDL_AudioStream* target, int additional_byte_count, int) { static_cast<MusicBox*>(user_data)->fill(target, additional_byte_count); };
	stream.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, callback, this));
	if (!stream) return false;
	SDL_SetAudioStreamGain(stream.get(), volume);
	SDL_ResumeAudioStreamDevice(stream.get());
	return true;
}

void MusicBox::set_volume(float new_volume)
{
	volume = std::clamp(new_volume, 0.0f, 1.0f);
	if (stream) SDL_SetAudioStreamGain(stream.get(), volume);
}

void MusicBox::set_mood(music::Mood new_mood)
{
	mood = new_mood;
}

void MusicBox::update()
{
	const uint64_t now = SDL_GetTicks();
	// headphones may be plugged in later
	if (!stream && (now < last_attempt + ms_between_attempts || !open_device())) return;
	if (next_player.valid())
	{
		if (next_player.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
		try
		{
			std::unique_ptr<music::Player> loaded = next_player.get();
			SDL_LockAudioStream(stream.get());
			std::swap(player, loaded);
			is_playing = true;
			SDL_UnlockAudioStream(stream.get());
		}
		catch (const std::exception& e)
		{
			spdlog::warn("A piece of music can't be played: {}", e.what());
			// maybe the others can
			entries.erase(entries.begin() + std::ptrdiff_t(*last_piece));
			playlist.clear();
			last_piece.reset();
		}
		return;
	}
	if (is_playing)
	{
		next_start = now + ms_between_pieces;
		return;
	}
	if (now >= next_start && !entries.empty() && volume > 0.0f) load_next();
}

void MusicBox::load_next()
{
	if (playlist.empty())
	{
		for (std::size_t i = 0; i < entries.size(); i++) playlist.push_back(i);
		std::ranges::shuffle(playlist, random);
		// not the same one twice in a row
		if (playlist.back() == last_piece) std::swap(playlist.front(), playlist.back());
	}
	last_piece = playlist.back();
	playlist.pop_back();
	if (!has_system_instruments)
	{
		system_instruments = music::load_system_instruments();
		has_system_instruments = true;
	}
	spdlog::info("Music: {}", entries[*last_piece].segment_file);
	next_player = std::async(std::launch::async, [directory = directory, entry = entries[*last_piece], instruments = system_instruments, seed = uint32_t(random())]
	{
		return std::make_unique<music::Player>(std::make_shared<const music::Piece>(music::load_piece(directory, entry, instruments)), seed, sample_rate);
	});
}

// called by SDL's thread for sound, which has locked the stream
void MusicBox::fill(SDL_AudioStream* target, int byte_count)
{
	if (byte_count <= 0) return;
	samples.assign((std::size_t(byte_count) / (2 * sizeof(float)) + 1) * 2, 0.0f);
	if (player)
	{
		player->set_mood(mood);
		player->render(samples);
		if (player->is_finished())
		{
			player.reset();
			is_playing = false;
		}
	}
	SDL_PutAudioStreamData(target, samples.data(), int(samples.size() * sizeof(float)));
}
} // namespace app
