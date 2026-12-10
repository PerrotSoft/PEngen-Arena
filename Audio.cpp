#include "Audio.h"
#include "core/Log.h"
#include "pengine/FileSystem.h"

#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_FLAC
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

namespace shooter {

struct Audio::Impl {
    struct Sound { std::vector<float> pcm; ma_uint32 channels = 1; ma_uint64 frames = 0; };
    struct Voice { ma_audio_buffer ab; ma_sound s; bool used = false; };
    ma_engine eng; bool engOk = false;
    std::vector<Sound> sounds;
    Voice voices[16];
};

Audio::Audio() : d_(new Impl) {}
Audio::~Audio() { Shutdown(); }

bool Audio::Init() {
    if (ok_) return true;
    ma_engine_config cfg = ma_engine_config_init();
    if (ma_engine_init(&cfg, &d_->eng) != MA_SUCCESS) { LOG_WARN("Звук: устройство вывода не открылось — игра без звука"); return false; }
    d_->engOk = true; ok_ = true; return true;
}

void Audio::Shutdown() {
    if (!d_ || !d_->engOk) return;
    for (auto& v : d_->voices) if (v.used) { ma_sound_uninit(&v.s); ma_audio_buffer_uninit(&v.ab); v.used = false; }
    ma_engine_uninit(&d_->eng); d_->engOk = false; ok_ = false;
}

int Audio::Load(const std::string& name) {
    if (!ok_) return -1;
    pengine::Blob blob;
    if (!pengine::FileSystem::Get().Read(pengine::AssetType::Models, name, blob) || blob.data.empty()) { LOG_WARN("Звук: файл не найден: %s", name.c_str()); return -1; }
    ma_decoder_config dc = ma_decoder_config_init(ma_format_f32, 0, ma_engine_get_sample_rate(&d_->eng));
    ma_decoder dec;
    if (ma_decoder_init_memory(blob.data.data(), blob.data.size(), &dc, &dec) != MA_SUCCESS) { LOG_WARN("Звук: не удалось разобрать %s", name.c_str()); return -1; }
    Impl::Sound s; s.channels = dec.outputChannels;
    ma_uint64 total = 0; if (ma_decoder_get_length_in_pcm_frames(&dec, &total) != MA_SUCCESS || total == 0) total = ma_engine_get_sample_rate(&d_->eng) * 4;
    s.pcm.resize(size_t(total * s.channels));
    ma_uint64 got = 0; ma_decoder_read_pcm_frames(&dec, s.pcm.data(), total, &got);
    s.frames = got; s.pcm.resize(size_t(got * s.channels));
    ma_decoder_uninit(&dec);
    if (got == 0) return -1;
    d_->sounds.push_back(std::move(s)); return int(d_->sounds.size()) - 1;
}

void Audio::Play(int id, float volume, float pitch, float pan) {
    if (!ok_ || id < 0 || id >= int(d_->sounds.size())) return;
    Impl::Voice* v = nullptr;
    for (auto& c : d_->voices) { if (!c.used) { v = &c; break; } }
    if (!v) for (auto& c : d_->voices) { if (ma_sound_at_end(&c.s)) { ma_sound_uninit(&c.s); ma_audio_buffer_uninit(&c.ab); c.used = false; v = &c; break; } }
    if (!v) return;
    auto& snd = d_->sounds[size_t(id)];
    ma_audio_buffer_config bc = ma_audio_buffer_config_init(ma_format_f32, snd.channels, snd.frames, snd.pcm.data(), nullptr);
    if (ma_audio_buffer_init(&bc, &v->ab) != MA_SUCCESS) return;
    if (ma_sound_init_from_data_source(&d_->eng, &v->ab, 0, nullptr, &v->s) != MA_SUCCESS) { ma_audio_buffer_uninit(&v->ab); return; }
    v->used = true;
    ma_sound_set_volume(&v->s, volume < 0 ? 0 : volume); ma_sound_set_pitch(&v->s, pitch); ma_sound_set_pan(&v->s, pan < -1 ? -1 : pan > 1 ? 1 : pan);
    ma_sound_start(&v->s);
}

void Audio::SetMaster(float v) { if (ok_) ma_engine_set_volume(&d_->eng, v < 0 ? 0 : v); }

} // namespace shooter
