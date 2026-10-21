#define TSF_IMPLEMENTATION
#include "tsf.h"

#include "bank.h"

namespace amidi {

std::shared_ptr<Bank> Bank::load(const uint8_t *data, size_t size, std::string *error) {
	tsf *f = tsf_load_memory(data, int(size));
	if (!f) {
		if (error) *error = "not a SoundFont 2 bank";
		return nullptr;
	}
	auto bank = std::shared_ptr<Bank>(new Bank());
	bank->master_ = f;
	return bank;
}

Bank::~Bank() {
	if (master_) tsf_close(master_);
}

uint16_t render_channels(tsf *f, float *bufs, int stride, int frames) {
	uint16_t mask = 0;
	for (tsf_voice *v = f->voices, *end = v + f->voiceNum; v != end; v++) {
		if (v->playingPreset == -1) continue;
		const int ch = v->playingChannel & 15;
		tsf_voice_render(f, v, bufs + size_t(ch) * size_t(stride), frames);
		mask |= uint16_t(1u << ch);
	}
	return mask;
}

int Bank::preset_count() const { return tsf_get_presetcount(master_); }

std::string Bank::preset_name(int index) const {
	const char *n = tsf_get_presetname(master_, index);
	return n ? n : "";
}

} // namespace amidi
