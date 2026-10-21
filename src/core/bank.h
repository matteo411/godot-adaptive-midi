// A SoundFont loaded once; every playback renders through its own tsf copy, sharing
// the samples. Load and free on the main thread.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

struct tsf;

namespace amidi {

// Renders every voice of `f` into its MIDI channel's buffer (mixing): channel c's
// `frames` interleaved stereo frames start at bufs + c * stride. Returns a bit per
// channel that had a voice.
uint16_t render_channels(tsf *f, float *bufs, int stride, int frames);

class Bank {
public:
	static std::shared_ptr<Bank> load(const uint8_t *data, size_t size, std::string *error);
	~Bank();
	tsf *master() const { return master_; }
	int preset_count() const;
	std::string preset_name(int index) const;

private:
	tsf *master_ = nullptr;
};

} // namespace amidi
