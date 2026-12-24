#include "app/music_box.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <spdlog/spdlog.h>

#include "app/second_game.hpp"

namespace app
{
namespace
{
constexpr std::string_view third_music_directory = "data/music/Ambient";
constexpr int sample_rate = 44100;
constexpr uint64_t ms_between_attempts = 3000;
constexpr uint64_t ms_between_pieces = 8000;
constexpr uint64_t ms_until_first_piece = 2500;
constexpr float fade_seconds = 1.5f;
constexpr std::string_view theme_path = "sounds/eeintro.mp3";

// moves the gain towards the goal and applies it
void fade(std::span<float> samples, float& gain, float goal)
{
	constexpr float step = 1.0f / (fade_seconds * float(sample_rate));
	for (std::size_t i = 0; i + 1 < samples.size(); i += 2)
	{
		gain = gain < goal ? std::min(gain + step, goal) : std::max(gain - step, goal);
		samples[i] *= gain;
		samples[i + 1] *= gain;
	}
}
// throws if it can't be read or played
std::unique_ptr<music::Recording> load_recording(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	const std::string content{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	const std::span<const std::byte> bytes = std::as_bytes(std::span(content));
	return std::make_unique<music::Recording>(std::vector<std::byte>(bytes.begin(), bytes.end()), sample_rate);
}
} // namespace

MusicBox::MusicBox(const GameData& data, float volume) : directory(data.game_directory / "Data" / "Music"), entries(data.music), random(std::random_device()()), volume(volume)
{
	if (data.second_game)
	{
		// every piece is a file
		std::error_code error;
		const bool is_third = data.second_game->is_third();
		const std::filesystem::path pieces = is_third ? data.game_directory / third_music_directory : data.game_directory / "music" / "Ambient";
		for (std::filesystem::directory_iterator file(pieces, error); !error && file != std::filesystem::directory_iterator(); file.increment(error))
		{
			// the others are short answers to what happens, or for the globe
			if (!is_third || file->path().filename().string().starts_with("B_")) recordings.push_back(file->path());
		}
		std::ranges::sort(recordings);
	}
	load_theme(data);
	SDL_InitSubSystem(SDL_INIT_AUDIO);
	open_device();
}

MusicBox::~MusicBox()
{
	stream.reset();
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void MusicBox::load_theme(const GameData& data)
{
	const formats::SsaArchive::Entry* const entry = data.archive.find(theme_path);
	if (!entry && !data.second_game) return;
	try
	{
		if (!entry)
		{
			theme = load_recording(data.second_game->is_third() ? data.game_directory / third_music_directory / "Shell.ogg" : data.game_directory / "music" / "Global" / "Shell_music.mp3");
			return;
		}
		theme = std::make_unique<music::Recording>(data.archive.read(*entry), sample_rate);
	}
	catch (const std::exception& e)
	{
		spdlog::warn("The theme can't be played: {}", e.what());
	}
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

void MusicBox::set_in_game(bool new_is_in_game)
{
	if (is_in_game == new_is_in_game) return;
	is_in_game = new_is_in_game;
	next_start = SDL_GetTicks() + ms_until_first_piece;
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
			Piece loaded = next_player.get();
			// the game was left meanwhile
			if (!is_in_game) return;
			SDL_LockAudioStream(stream.get());
			std::swap(piece, loaded);
			player_gain = 1.0f;
			is_playing = true;
			SDL_UnlockAudioStream(stream.get());
		}
		catch (const std::exception& e)
		{
			spdlog::warn("A piece of music can't be played: {}", e.what());
			// maybe the others can
			if (recordings.empty()) entries.erase(entries.begin() + std::ptrdiff_t(*last_piece));
			else recordings.erase(recordings.begin() + std::ptrdiff_t(*last_piece));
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
	if (is_in_game && now >= next_start && (!entries.empty() || !recordings.empty()) && volume > 0.0f) load_next();
}

void MusicBox::load_next()
{
	if (playlist.empty())
	{
		for (std::size_t i = 0; i < std::max(entries.size(), recordings.size()); i++) playlist.push_back(i);
		std::ranges::shuffle(playlist, random);
		// not the same one twice in a row
		if (playlist.back() == last_piece) std::swap(playlist.front(), playlist.back());
	}
	last_piece = playlist.back();
	playlist.pop_back();
	if (!recordings.empty())
	{
		spdlog::info("Music: {}", recordings[*last_piece].filename().string());
		next_player = std::async(std::launch::async, [path = recordings[*last_piece]] { return Piece{.player = nullptr, .recording = load_recording(path)}; });
		return;
	}
	if (!has_system_instruments)
	{
		system_instruments = music::load_system_instruments();
		has_system_instruments = true;
	}
	spdlog::info("Music: {}", entries[*last_piece].segment_file);
	next_player = std::async(std::launch::async, [directory = directory, entry = entries[*last_piece], instruments = system_instruments, seed = uint32_t(random())]
	{
		return Piece{.player = std::make_unique<music::Player>(std::make_shared<const music::Piece>(music::load_piece(directory, entry, instruments)), seed, sample_rate), .recording = nullptr};
	});
}

// called by SDL's thread for sound, which has locked the stream
void MusicBox::fill(SDL_AudioStream* target, int byte_count)
{
	if (byte_count <= 0) return;
	samples.assign((std::size_t(byte_count) / (2 * sizeof(float)) + 1) * 2, 0.0f);
	if (piece.player || piece.recording)
	{
		if (piece.player)
		{
			piece.player->set_mood(mood);
			piece.player->render(samples);
		}
		else piece.recording->render(samples);
		fade(samples, player_gain, is_in_game ? 1.0f : 0.0f);
		if ((piece.player ? piece.player->is_finished() : piece.recording->has_ended()) || player_gain == 0.0f)
		{
			piece = {};
			is_playing = false;
		}
	}
	// the other one fades out first
	if (theme && (theme_gain > 0.0f || (!is_in_game && !piece.player && !piece.recording)))
	{
		theme_samples.resize(samples.size());
		theme->render(theme_samples);
		fade(theme_samples, theme_gain, is_in_game ? 0.0f : 1.0f);
		for (std::size_t i = 0; i < samples.size(); i++) samples[i] += theme_samples[i];
	}
	SDL_PutAudioStreamData(target, samples.data(), int(samples.size() * sizeof(float)));
}
} // namespace app
