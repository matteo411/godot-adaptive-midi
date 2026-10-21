#include "fx.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace amidi {

namespace {

constexpr float PI = 3.14159265358979f;
constexpr float CUTOFF_MIN_HZ = 40.0f, CUTOFF_MAX_HZ = 18000.0f;
constexpr float CUTOFF_SMOOTHING = 0.3f;    // per block, toward the target (about 5 ms)
constexpr float MAX_Q = 7.0f;               // at resonance 127
constexpr float PUMP_MAX_DIP = 0.85f;       // the level's dip at pump 127 (-16 dB)
constexpr double PUMP_ATTACK_BEATS = 0.02;  // the dip's fall: no click on the beat
constexpr float DELAY_LOWPASS_HZ = 4500.0f, DELAY_HIGHPASS_HZ = 180.0f;  // each echo darker and thinner
constexpr float DELAY_RETURN = 0.6f;
constexpr float CHORUS_MS = 14.0f, CHORUS_DEPTH_MS = 4.0f, CHORUS_HZ = 0.45f, CHORUS_RETURN = 0.7f;
constexpr float PHASER_HZ = 0.15f, PHASER_LOW_HZ = 300.0f, PHASER_OCTAVES = 3.0f, PHASER_FEEDBACK = 0.4f;

float one_pole(float hz, int rate) { return 1.0f - std::exp(-2.0f * PI * hz / float(rate)); }

} // namespace

bool ChannelFx::set(uint8_t cc, uint8_t value) {
	switch (cc) {
		case CC_CUTOFF: cutoff = value; return true;
		case CC_RESONANCE: resonance = value; return true;
		case CC_PUMP: pump = value; return true;
		case CC_CHORUS: chorus = value; return true;
		case CC_DELAY: delay = value; return true;
		case CC_PHASER: phaser = value; return true;
	}
	return false;
}

float Effects::Line::read(float delay) const {
	const float p = float(pos) - delay;
	const float wrapped = p < 0.0f ? p + float(data.size()) : p;
	const size_t i = size_t(wrapped);
	const float frac = wrapped - float(i);
	const size_t j = i + 1 == data.size() ? 0 : i + 1;
	return data[i] * (1.0f - frac) + data[j] * frac;
}

Effects::Effects(int sample_rate, const FxSettings &settings, double bpm) :
		rate_(sample_rate), settings_(settings), input_(size_t(CHANNELS) * STRIDE, 0.0f) {
	delay_frames_ = float(std::clamp(settings.delay_beats * 60.0 / bpm, 0.01, 2.5) * sample_rate);
	const size_t delay_size = size_t(delay_frames_) + 4;
	delay_l_.data.assign(delay_size, 0.0f);
	delay_r_.data.assign(delay_size, 0.0f);
	const size_t chorus_size = size_t((CHORUS_MS + CHORUS_DEPTH_MS) * 0.001f * sample_rate) + 4;
	chorus_l_.data.assign(chorus_size, 0.0f);
	chorus_r_.data.assign(chorus_size, 0.0f);
}

void Effects::clear() { std::memset(input_.data(), 0, sizeof(float) * input_.size()); }

void Effects::reset() {
	clear();
	for (Strip &s : strips_) s = Strip();
	for (Line *l : { &delay_l_, &delay_r_, &chorus_l_, &chorus_r_ }) std::fill(l->data.begin(), l->data.end(), 0.0f);
	delay_lp_ = delay_hp_ = delay_hp_in_ = 0.0f;
}

// A TPT state-variable low-pass (stays stable while its cutoff moves).
void Effects::filter(Strip &s, float *x, int n, const ChannelFx &c) {
	const float target = std::log2(CUTOFF_MIN_HZ) + c.cutoff / 127.0f * std::log2(CUTOFF_MAX_HZ / CUTOFF_MIN_HZ);
	s.cutoff_log2 = s.cutoff_log2 < 0.0f ? target : s.cutoff_log2 + (target - s.cutoff_log2) * CUTOFF_SMOOTHING;
	const float hz = std::min(std::exp2(s.cutoff_log2), 0.45f * float(rate_));
	const float g = std::tan(PI * hz / float(rate_));
	const float k = 1.0f / (0.7071f * (1.0f + c.resonance / 127.0f * (MAX_Q / 0.7071f - 1.0f)));
	const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
	for (int i = 0; i < n; i++)
		for (int side = 0; side < 2; side++) {
			float &v0 = x[i * 2 + side];
			const float v3 = v0 - s.ic2[side];
			const float v1 = a1 * s.ic1[side] + a2 * v3;
			const float v2 = s.ic2[side] + a2 * s.ic1[side] + a3 * v3;
			s.ic1[side] = 2.0f * v1 - s.ic1[side];
			s.ic2[side] = 2.0f * v2 - s.ic2[side];
			v0 = v2;
		}
}

// Four all-pass stages swept by a slow LFO (left and right a quarter-cycle apart),
// mixed with the dry sound: moving notches.
void Effects::phase(Strip &s, float *x, int n, const ChannelFx &c) {
	const float mix = c.phaser / 127.0f * 0.5f;
	for (int side = 0; side < 2; side++) {
		const float lfo = std::sin(2.0f * PI * float(phaser_phase_) + side * 0.5f * PI);
		const float hz = PHASER_LOW_HZ * std::exp2(PHASER_OCTAVES * (0.5f + 0.5f * lfo));
		const float t = std::tan(PI * hz / float(rate_));
		const float a = (t - 1.0f) / (t + 1.0f);
		for (int i = 0; i < n; i++) {
			const float dry = x[i * 2 + side];
			float y = dry + PHASER_FEEDBACK * s.last[side];
			for (float &z : s.ap[side]) {
				const float out = a * y + z;
				z = y - a * out;
				y = out;
			}
			s.last[side] = y;
			x[i * 2 + side] = dry * (1.0f - mix) + y * mix;
		}
	}
}

void Effects::process(float *out, int n, uint16_t mask, const ChannelFx *fx, double beat, double bpf) {
	bool pump_ready = false;
	std::memset(delay_send_, 0, sizeof(float) * size_t(n));
	std::memset(chorus_send_, 0, sizeof(float) * size_t(n));
	for (int ch = 0; ch < CHANNELS; ch++) {
		if (!(mask & (1u << ch))) continue;
		const ChannelFx &c = fx[ch];
		Strip &s = strips_[ch];
		float *x = channel(ch);
		if (c.cutoff < 127 || c.resonance > 0) filter(s, x, n, c);
		else s.cutoff_log2 = -1.0f;  // open: the next sweep starts from where it's asked to
		if (c.phaser > 0) phase(s, x, n, c);
		if (c.pump > 0) {
			if (!pump_ready) {
				for (int i = 0; i < n; i++) {
					const double p = std::fmod(beat + i * bpf, settings_.pump_beats);
					const double r = p < PUMP_ATTACK_BEATS ? 1.0 - p / PUMP_ATTACK_BEATS
							: std::min(1.0, (p - PUMP_ATTACK_BEATS) / settings_.pump_release);
					pump_[i] = float((1.0 - r) * (1.0 - r));  // 0 on the beat, the dip just after, back by the release
				}
				pump_ready = true;
			}
			const float depth = c.pump / 127.0f * PUMP_MAX_DIP;
			for (int i = 0; i < n; i++) {
				const float dip = 1.0f - depth * pump_[i];
				x[i * 2] *= dip;
				x[i * 2 + 1] *= dip;
			}
		}
		const float ds = c.delay / 127.0f, cs = c.chorus / 127.0f;
		for (int i = 0; i < n; i++) {
			const float l = x[i * 2], r = x[i * 2 + 1];
			out[i * 2] += l;
			out[i * 2 + 1] += r;
			const float mono = 0.5f * (l + r);
			delay_send_[i] += mono * ds;
			chorus_send_[i] += mono * cs;
		}
	}
	// the sends' returns, every block (their tails outlive the notes)
	const float lp = one_pole(DELAY_LOWPASS_HZ, rate_), hp = one_pole(DELAY_HIGHPASS_HZ, rate_);
	const float fb = settings_.delay_feedback;
	const float chorus_step = CHORUS_HZ / float(rate_);
	const float base = CHORUS_MS * 0.001f * float(rate_), depth = CHORUS_DEPTH_MS * 0.001f * float(rate_);
	for (int i = 0; i < n; i++) {
		const float dl = delay_l_.read(delay_frames_), dr = delay_r_.read(delay_frames_);
		// ping-pong: the send and the right echo feed the left line, the left echo the right
		float in = delay_send_[i] + fb * dr;
		delay_lp_ += (in - delay_lp_) * lp;
		delay_hp_ += (delay_lp_ - delay_hp_) * hp;
		in = delay_lp_ - delay_hp_;
		delay_l_.write(in);
		delay_r_.write(fb * dl);
		out[i * 2] += dl * DELAY_RETURN;
		out[i * 2 + 1] += dr * DELAY_RETURN;

		chorus_l_.write(chorus_send_[i]);
		chorus_r_.write(chorus_send_[i]);
		const float ph = 2.0f * PI * float(chorus_phase_);
		out[i * 2] += chorus_l_.read(base + depth * std::sin(ph)) * CHORUS_RETURN;
		out[i * 2 + 1] += chorus_r_.read(base + depth * std::cos(ph)) * CHORUS_RETURN;
		chorus_phase_ += chorus_step;
		if (chorus_phase_ >= 1.0) chorus_phase_ -= 1.0;
	}
	phaser_phase_ = std::fmod(phaser_phase_ + PHASER_HZ * n / double(rate_), 1.0);
}

} // namespace amidi
