// The music's effects: a strip per MIDI channel (a resonant low-pass filter, a phaser
// and a beat-synced pump, each set by the song's controllers) and two shared sends (a
// ping-pong delay timed in beats, and a stereo chorus). Configure on the main thread;
// process() on the audio thread, which never allocates.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace amidi {

// The controllers a song sets the effects with (0-127 each).
enum FxControl : uint8_t {
	CC_RESONANCE = 71,  // the filter's resonance (0: none)
	CC_CUTOFF = 74,     // the filter's cutoff, 40 Hz to 18 kHz (127: open)
	CC_PUMP = 90,       // how deep the level dips on each pump beat (0: none)
	CC_CHORUS = 93,     // chorus send
	CC_DELAY = 94,      // delay send
	CC_PHASER = 95,     // phaser depth
};

struct ChannelFx {
	uint8_t cutoff = 127, resonance = 0, pump = 0, chorus = 0, delay = 0, phaser = 0;
	// Stores an effect controller; false if `cc` isn't one.
	bool set(uint8_t cc, uint8_t value);
};

// A song's effect settings.
struct FxSettings {
	double delay_beats = 0.75;     // the echo time (a dotted eighth)
	float delay_feedback = 0.35f;  // each echo's level relative to the one before
	double pump_beats = 1.0;       // the pump's period
	double pump_release = 0.6;     // beats for the level to come back after a dip
};

class Effects {
public:
	static constexpr int CHANNELS = 16;
	static constexpr int MAX_FRAMES = 64;  // per process() call

	Effects(int sample_rate, const FxSettings &settings, double bpm);

	// The channels' input buffers: MAX_FRAMES interleaved stereo frames each, zeroed by
	// clear(); the synth mixes each channel's voices into its own.
	float *channel(int ch) { return &input_[size_t(ch) * STRIDE]; }
	static constexpr int STRIDE = MAX_FRAMES * 2;
	float *inputs() { return input_.data(); }
	void clear();
	void reset();  // silences every tail

	// Mixes the channels in `mask` through their strips, and the sends' returns, into
	// `out` (n interleaved stereo frames). `beat` is the song's beat at the first frame
	// and `beats_per_frame` its rate, for the pump.
	void process(float *out, int n, uint16_t mask, const ChannelFx *fx, double beat, double beats_per_frame);

private:
	struct Strip {
		float cutoff_log2 = -1.0f;  // the smoothed cutoff, log2(Hz)
		float ic1[2] = {}, ic2[2] = {};
		float ap[2][4] = {}, last[2] = {};
	};
	struct Line {  // a delay line with linear-interpolated reads
		std::vector<float> data;
		size_t pos = 0;
		void write(float x) { data[pos] = x; pos = pos + 1 == data.size() ? 0 : pos + 1; }
		float read(float delay) const;  // `delay` frames ago (1 = the last write)
	};

	void filter(Strip &s, float *x, int n, const ChannelFx &c);
	void phase(Strip &s, float *x, int n, const ChannelFx &c);

	int rate_;
	FxSettings settings_;
	std::vector<float> input_;
	Strip strips_[CHANNELS];
	Line delay_l_, delay_r_, chorus_l_, chorus_r_;
	float delay_frames_ = 1.0f;
	float delay_lp_ = 0.0f, delay_hp_ = 0.0f, delay_hp_in_ = 0.0f;
	double chorus_phase_ = 0.0, phaser_phase_ = 0.0;
	float pump_[MAX_FRAMES];
	float delay_send_[MAX_FRAMES], chorus_send_[MAX_FRAMES];
};

} // namespace amidi
