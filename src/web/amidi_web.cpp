// The engine for a web page: a flat C API over the core, compiled to JavaScript with
// Emscripten (tools/web_build.sh). The page loads a bank once, builds a song from SMF
// bytes plus its sections, layers and effects, and renders it from an audio callback.
#include "core/engine.h"

#include <emscripten/emscripten.h>

#include <cstdlib>
#include <memory>
#include <string>

using namespace amidi;

namespace {

std::shared_ptr<Bank> bank;

struct Playback {
	std::shared_ptr<Song> song;
	std::unique_ptr<Engine> engine;
};

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void *amidi_alloc(int bytes) { return std::malloc(size_t(bytes)); }
EMSCRIPTEN_KEEPALIVE void amidi_free(void *p) { std::free(p); }

// 1 once loaded; the bytes can be freed afterwards.
EMSCRIPTEN_KEEPALIVE int amidi_bank_load(const uint8_t *data, int size) {
	std::string err;
	bank = Bank::load(data, size_t(size), &err);
	return bank ? 1 : 0;
}

// A song from SMF bytes (null if they don't parse), to configure before amidi_play.
EMSCRIPTEN_KEEPALIVE Playback *amidi_song(const uint8_t *data, int size) {
	auto p = new Playback{ std::make_shared<Song>(), nullptr };
	std::string err;
	if (!p->song->load_smf(data, size_t(size), &err)) { delete p; return nullptr; }
	return p;
}

// `next`: the index of the section after it, -1 to loop itself.
EMSCRIPTEN_KEEPALIVE void amidi_add_section(Playback *p, const char *name, double from, double to, int next) {
	auto &sections = p->song->sections;
	if (sections.size() == 1 && sections[0].name == "all") sections.clear();  // the default replaced by the first real one, as MidiSong::set_section does
	sections.push_back({ name, from, to, next });
}

EMSCRIPTEN_KEEPALIVE void amidi_add_layer(Playback *p, const char *name, int channels) {
	p->song->layers.push_back({ name, uint16_t(channels) });
}

EMSCRIPTEN_KEEPALIVE void amidi_set_fx(Playback *p, double delay_beats, float feedback, double pump_beats, double pump_release) {
	p->song->fx = { delay_beats, feedback, pump_beats, pump_release };
}

// Starts the song at section `section`; false without a bank or sections.
EMSCRIPTEN_KEEPALIVE int amidi_play(Playback *p, int section) {
	if (!bank || p->song->sections.empty() || p->engine) return 0;
	p->engine = std::make_unique<Engine>(bank, p->song);
	p->engine->start(p->song->sections[size_t(section)].name.c_str());
	return 1;
}

EMSCRIPTEN_KEEPALIVE void amidi_layer_gain(Playback *p, int layer, float db, float seconds) {
	if (p->engine) p->engine->set_layer_gain(layer, db, seconds);
}

EMSCRIPTEN_KEEPALIVE void amidi_tempo(Playback *p, float scale, float seconds) {
	if (p->engine) p->engine->set_tempo_scale(scale, seconds);
}

// Writes `frames` interleaved stereo frames at 44.1 kHz.
EMSCRIPTEN_KEEPALIVE void amidi_render(Playback *p, float *out, int frames) {
	if (p->engine) p->engine->render(out, frames);
}

EMSCRIPTEN_KEEPALIVE double amidi_beat(Playback *p) { return p->engine ? p->engine->beat() : 0.0; }
EMSCRIPTEN_KEEPALIVE int amidi_section(Playback *p) { return p->engine ? p->engine->section() : 0; }
EMSCRIPTEN_KEEPALIVE void amidi_release(Playback *p) { delete p; }

}
