#include "app/sound_player.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace app
{
namespace
{
constexpr std::size_t max_voice_count = 24;
// the same sound isn't started again earlier, as many units often do the same at once
constexpr uint64_t min_interval_ms = 90;
constexpr uint64_t ms_between_attempts = 3000;
} // namespace

SoundPlayer::SoundPlayer(const GameData& data) : data(data)
{
	if (!SDL_InitSubSystem(SDL_INIT_AUDIO) || !open_device()) std::fprintf(stderr, "There is no sound yet: %s\n", SDL_GetError());
}

SoundPlayer::~SoundPlayer()
{
	voices.clear();
	background_stream.reset();
	if (device != 0) SDL_CloseAudioDevice(device);
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool SoundPlayer::open_device()
{
	last_attempt = SDL_GetTicks();
	device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
	if (device == 0) return false;
	SDL_SetAudioDeviceGain(device, volume);
	return true;
}

void SoundPlayer::set_volume(float new_volume)
{
	volume = std::clamp(new_volume, 0.0f, 1.0f);
	if (device != 0) SDL_SetAudioDeviceGain(device, volume);
}

void SoundPlayer::play(uint32_t number, float gain)
{
	if (device == 0 || gain <= 0.01f || voices.size() >= max_voice_count) return;
	Sound* const sound = find(number);
	const uint64_t now = SDL_GetTicks();
	if (!sound || (sound->last_start != 0 && now < sound->last_start + min_interval_ms)) return;
	sound->last_start = now;
	if (Stream voice = start(*sound, gain))
	{
		SDL_FlushAudioStream(voice.get());
		voices.push_back(std::move(voice));
	}
}

void SoundPlayer::set_background(std::optional<uint32_t> number)
{
	if (number == background) return;
	background = number;
	background_stream.reset();
	if (device == 0 || !number) return;
	if (const Sound* const sound = find(*number)) background_stream = start(*sound, 1.0f);
}

void SoundPlayer::update()
{
	// headphones may be plugged in later
	if (device == 0)
	{
		if (SDL_GetTicks() < last_attempt + ms_between_attempts || !open_device()) return;
		set_background(std::exchange(background, std::nullopt));
	}
	std::erase_if(voices, [](const Stream& voice) { return SDL_GetAudioStreamAvailable(voice.get()) <= 0; });
	if (!background_stream) return;
	const Sound* const sound = find(*background);
	const int byte_size = int(sound->samples.size());
	if (SDL_GetAudioStreamQueued(background_stream.get()) < byte_size) SDL_PutAudioStreamData(background_stream.get(), sound->samples.data(), byte_size);
}

SoundPlayer::Sound* SoundPlayer::find(uint32_t number)
{
	auto sound = sounds.find(number);
	if (sound == sounds.end()) sound = sounds.emplace(number, load(number)).first;
	return sound->second ? &*sound->second : nullptr;
}

std::optional<SoundPlayer::Sound> SoundPlayer::load(uint32_t number) const
{
	const auto entry = std::ranges::find_if(data.sounds, [&](const formats::SoundEntry& sound) { return !sound.path.empty() && sound.number == number; });
	if (entry == data.sounds.end()) return std::nullopt;
	const formats::SsaArchive::Entry* const file = data.archive.find(entry->path);
	if (!file) return std::nullopt;
	const std::vector<std::byte> bytes = data.archive.read(*file);
	Sound sound;
	uint8_t* samples = nullptr;
	uint32_t byte_size = 0;
	if (!SDL_LoadWAV_IO(SDL_IOFromConstMem(bytes.data(), bytes.size()), true, &sound.format, &samples, &byte_size)) return std::nullopt;
	const std::byte* const first = reinterpret_cast<const std::byte*>(samples);
	sound.samples.assign(first, first + byte_size);
	SDL_free(samples);
	// the loudest ones have about 50
	sound.gain = std::min(float(entry->volume) / 50.0f, 1.2f);
	if (sound.samples.empty()) return std::nullopt;
	return sound;
}

SoundPlayer::Stream SoundPlayer::start(const Sound& sound, float gain) const
{
	Stream stream(SDL_CreateAudioStream(&sound.format, nullptr));
	if (!stream || !SDL_BindAudioStream(device, stream.get())) return nullptr;
	SDL_SetAudioStreamGain(stream.get(), sound.gain * gain);
	SDL_PutAudioStreamData(stream.get(), sound.samples.data(), int(sound.samples.size()));
	return stream;
}
} // namespace app
