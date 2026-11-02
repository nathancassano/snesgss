// Plays compiled .spc images through Game_Music_Emu's SPC emulator.
//
// render() is called from the audio thread; everything else from the UI
// thread. The emulator is swapped under a mutex, so starting a new song
// never races the audio callback (the original editor spin-waited).
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

struct Music_Emu;

namespace gss {

class SpcPlayer {
public:
	explicit SpcPlayer(int sample_rate = 44100);
	~SpcPlayer();

	SpcPlayer(const SpcPlayer&) = delete;
	SpcPlayer& operator=(const SpcPlayer&) = delete;

	int sample_rate() const { return rate_; }

	// Starts playing an .spc image. Returns false (and keeps playing what
	// was playing) if the emulator rejects it.
	bool play(const uint8_t* spc, long size);
	void stop();
	bool playing() const { return active_.load(); }

	// Interleaved stereo, frames * 2 samples. Outputs silence when stopped,
	// fading out from the last sample to avoid a click.
	void render(int16_t* out, int frames);

	// Peak levels of the last render, 0..32768, for meters.
	int peak_left() const { return peak_l_.load(); }
	int peak_right() const { return peak_r_.load(); }

private:
	struct EmuDeleter {
		void operator()(Music_Emu* e) const;
	};

	int rate_;
	std::mutex mutex_;
	std::unique_ptr<Music_Emu, EmuDeleter> emu_;
	std::atomic<bool> active_{false};
	std::atomic<int> peak_l_{0}, peak_r_{0};
	int last_l_ = 0, last_r_ = 0;
};

}  // namespace gss
